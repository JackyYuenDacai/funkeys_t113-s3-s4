/* Headless T113Boy ARM test. Execute the translated entry point through
 * the first completed cartridge DMA. Never substitute success for a missing
 * OS service. This probe intentionally stops before the RSP is needed. */
#define _XOPEN_SOURCE 700
#include <stdio.h>
#include <string.h>
#include <ucontext.h>
#include "recomp_overlays.inl"

static _Noreturn void fail(const char *what, uint32_t addr)
{
    fprintf(stderr, "%s (%08x)\n", what, addr);
    exit(1);
}

static uint8_t ram[8 << 20];
static FILE *rom;
static unsigned char active[ARRLEN(section_table)];

static uint32_t address(uint32_t v, uint32_t count)
{
    uint32_t offset = v & 0x1fffffffu;
    if ((v >> 30) != 2 || count > sizeof(ram) || offset > sizeof(ram) - count)
        fail("invalid RAM range", v);
    return offset;
}

static uint32_t word(uint32_t v)
{
    uint32_t w;
    memcpy(&w, ram + address(v, 4), sizeof(w));
    return w;
}

static void store(uint32_t v, uint32_t w)
{
    memcpy(ram + address(v, 4), &w, sizeof(w));
}

/* A VRAM address alone does not identify an overlay. Invalidate previous
 * mappings touched by a transfer, then activate any complete code sections. */
static void map_sections(uint32_t src, uint32_t dst, uint32_t len)
{
    for (size_t i = 0; i < num_sections; ++i) {
        const SectionTableEntry *s = &section_table[i];
        if (dst < s->ram_addr + s->size && s->ram_addr < dst + len)
            active[i] = s->rom_addr >= src && s->rom_addr - src <= len &&
                        s->size <= len - (s->rom_addr - src) &&
                        s->ram_addr == dst + (s->rom_addr - src);
    }
}

static recomp_func_t *lookup(uint32_t pc)
{
    for (size_t i = 0; i < num_sections; ++i) {
        const SectionTableEntry *s = &section_table[i];
        uint32_t off = pc - s->ram_addr;
        if (!active[i] || off >= s->size) continue;
        for (size_t j = 0; j < s->num_funcs; ++j)
            if (s->funcs[j].offset == off) return s->funcs[j].func;
    }
    return NULL;
}

recomp_func_t *hh_lookup(uint32_t pc, recomp_context *ctx)
{
    recomp_func_t *fn = lookup(pc);
    if (!fn) fail("unmapped instruction", pc);
    return fn;
}

static void test_overlays(void)
{
    size_t collisions = 0;
    for (size_t i = 1; i < num_sections; ++i) {
        const SectionTableEntry *s = &section_table[i];
        if (s->num_relocs) fail("unsupported relocation", s->index);
        map_sections(s->rom_addr, s->ram_addr, s->size);
        for (size_t j = 0; j < s->num_funcs; ++j) {
            const FuncEntry *f = &s->funcs[j];
            if (lookup(s->ram_addr + f->offset) != f->func)
                fail("overlay dispatch failed", s->index);
        }
        for (size_t j = 1; j < i; ++j) {
            if (s->ram_addr != section_table[j].ram_addr) continue;
            if (active[j]) fail("stale mapping", j);
            ++collisions;
        }
    }
    if (num_sections != 21 || collisions != 33) fail("unexpected overlay layout", collisions);
    printf("%zu overlays, %zu shared-base pairs checked\n", num_sections-1, collisions);
    memset(active, 0, sizeof(active));
}

static void cartridge_read(uint32_t src, uint32_t dst, uint32_t len)
{
    const uint32_t limit = 32u << 20;
    uint32_t off = address(dst, len);
    if (!len || src >= limit || len > limit - src || fseek(rom, src, SEEK_SET))
        fail("invalid cartridge transfer", src);
    /* N64Recomp stores each RDRAM word in the host byte order. */
    for (uint32_t i = 0; i < len; ++i) {
        int byte = getc(rom);
        if (byte == EOF) fail("short cartridge read", src+i);
        ram[(off+i)^3] = (uint8_t)byte;
    }
    map_sections(src, 0x80000000u + off, len);
}

enum state { UNUSED, CREATED, READY, WAITING };
struct thread {
    uint32_t addr, pc, id, wait;
    int priority;
    enum state state;
    recomp_context regs;
    ucontext_t cpu;
    unsigned char stack[128*1024] __attribute__((aligned(16)));
};
static struct thread threads[8], *current;
static ucontext_t kernel;
static struct queue {
    uint32_t addr, msg;
    int full;
} queues[8];
static unsigned initialized, started, dma_queue, dma_dst, dma_size, dma_src;

static struct queue *queue_at(uint32_t addr)
{
    for (unsigned i=0; i<ARRLEN(queues); ++i)
        if (addr && queues[i].addr == addr) return &queues[i];
    fail("unknown message queue", addr);
}

static void run_thread(void)
{
    hh_lookup(current->pc, &current->regs)(ram, &current->regs);
    fail("unexpected thread return", current->id);
}

static void schedule(void)
{
    struct thread *next = NULL;
    for (unsigned i=0; i<ARRLEN(threads); ++i) {
        struct thread *t = &threads[i];
        if (t->state == READY && (!next || t->priority > next->priority)) next = t;
    }
    if (!next) fail("all threads blocked", 0);
    if (current == next) return;
    struct thread *prev = current;
    current = next;
    if (swapcontext(prev ? &prev->cpu : &kernel, &next->cpu))
        fail("context switch", next->id);
}

#define SERVICE(name) void name##_recomp(uint8_t *rdram, recomp_context *ctx)
SERVICE(osInitialize) { ++initialized; }
SERVICE(osCreateThread)
{
    if (!initialized) fail("thread before OS initialization", ctx->r5);
    for (unsigned i=0; i<ARRLEN(threads); ++i) {
        struct thread *t = &threads[i];
        if (t->state != UNUSED) continue;
        t->addr = ctx->r4;
        t->id = ctx->r5;
        t->pc = ctx->r6;
        t->priority = (int32_t)word(ctx->r29+20);
        t->regs.r4 = ctx->r7;
        t->regs.r29 = (int32_t)(word(ctx->r29+16)-16);
        t->regs.f_odd = &t->regs.f0.u32h;
        t->state = CREATED;
        if (getcontext(&t->cpu)) fail("getcontext", t->id);
        t->cpu.uc_stack.ss_sp = t->stack;
        t->cpu.uc_stack.ss_size = sizeof(t->stack);
        t->cpu.uc_link = NULL;
        makecontext(&t->cpu, run_thread, 0);
        return;
    }
    fail("thread limit", ctx->r5);
}
SERVICE(osStartThread)
{
    for (unsigned i=0; i<ARRLEN(threads); ++i) {
        struct thread *t = &threads[i];
        if (t->addr != (uint32_t)ctx->r4 || t->state != CREATED) continue;
        t->state = READY;
        ++started;
        printf("Starting thread %u, priority %d\n", t->id, t->priority);
        schedule();
        return;
    }
    fail("unknown thread", ctx->r4);
}
SERVICE(osSetThreadPri)
{
    if (ctx->r4 && (uint32_t)ctx->r4 != current->addr)
        fail("non-current priority change", ctx->r4);
    current->priority = (int32_t)ctx->r5;
    schedule();
}
SERVICE(osCreateMesgQueue)
{
    if (ctx->r6 != 1) fail("only single-message queues supported", ctx->r6);
    for (unsigned i=0; i<ARRLEN(queues); ++i) {
        if (queues[i].addr) continue;
        queues[i].addr = ctx->r4;
        return;
    }
    fail("queue limit", ctx->r4);
}
SERVICE(osSetEventMesg)
{
    /* No asynchronous hardware events occur before the first DMA. */
    queue_at(ctx->r5);
}
SERVICE(osRecvMesg)
{
    struct queue *q = queue_at(ctx->r4);
    while (!q->full) {
        if (!ctx->r6) { ctx->r2 = -1; return; }
        current->wait = q->addr;
        current->state = WAITING;
        schedule();
    }
    q->full = 0;
    if (ctx->r5) store(ctx->r5, q->msg);
    ctx->r2 = 0;
    if (dma_queue && q->addr == dma_queue) {
        if (started != 3 || current->id != 5 || dma_size != 256 ||
            fseek(rom, dma_src, SEEK_SET))
            fail("incomplete boot", started);
        uint32_t dst = address(dma_dst, dma_size);
        for (uint32_t i=0; i<dma_size; ++i)
            if (getc(rom) != ram[(dst+i)^3]) fail("DMA readback", i);
        printf("PASS: %u-byte cartridge DMA verified and acknowledged by thread %u\n",
               dma_size, current->id);
        exit(0);
    }
}
SERVICE(osCreateViManager) { /* no retrace required yet */ }
SERVICE(osCreatePiManager) { /* synchronous transfer below */ }
SERVICE(osInvalDCache) { /* coherent host memory */ }
SERVICE(osWritebackDCache) { /* coherent host memory */ }
SERVICE(__osDisableInt) { ctx->r2 = 1; }
SERVICE(__osRestoreInt) { /* interrupts are synchronous in this test */ }
SERVICE(osCartRomInit)
{
    store(0x80000200u + 12, 0xb0000000u);
    ctx->r2 = (int32_t)0x80000200u;
}
SERVICE(osEPiStartDma)
{
    if (ctx->r6 || dma_queue) fail("unexpected DMA operation", ctx->r6);
    uint32_t msg = ctx->r5;
    dma_queue = word(msg+4);
    struct queue *q = queue_at(dma_queue);
    if (q->full) fail("DMA queue full", dma_queue);
    dma_dst = word(msg+8);
    dma_src = word(msg+12) & 0x0fffffff;
    dma_size = word(msg+16);
    cartridge_read(dma_src, dma_dst, dma_size);
    q->msg = msg;
    q->full = 1;
    ctx->r2 = 0;
}

void pause_self(uint8_t *rdram) { fail("unexpected pause", 0); }
void do_break(uint32_t pc) { fail("break", pc); }
void switch_error(const char *func, uint32_t pc, uint32_t table) { fail(func, pc); }


int main(int argc, char **argv)
{
    setbuf(stdout, NULL);
    if (argc != 2 || !(rom = fopen(argv[1], "rb"))) return 2;
    (void)overlay_sections_by_index;
    test_overlays();
    SectionTableEntry *main_code = &section_table[0];
    cartridge_read(main_code->rom_addr, main_code->ram_addr, main_code->size);
    recomp_context boot = {0};
    boot.f_odd = &boot.f0.u32h;
    hh_lookup(main_code->ram_addr, &boot)(ram, &boot);
    fail("entry point returned", 0);
}
