#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include "recomp_overlays.inl"
#include "hh_xram.h"

extern void hh_fatal(const char *,...) __attribute__((noreturn));
extern void hhSpinWait(void);
extern int hh_eeprom_rw(int,uint32_t,uint32_t,int);
const uint32_t port_build_stamp = 0x9b643301;
const char port_build_version[] = "T113Boy", port_build_release[] = "Kirby 64";
int hh_dbg_env(const char *s) {return getenv(s) != NULL;}
static int active[ARRLEN(section_table)] = {1};

void kirby_init(void) {
    /* Emulate scratch memory for the N64 signal processor. */
    void *sp = (void *)0xa4000000u;
    if (mmap(sp,8192,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0)!=sp)
        hh_fatal("signal processor mapping");
    hh_wr32(0xa4000000u,0xffffffffu);
    hh_wr32(0xa4001000u,0x17d7u);
}
void kirby_dma(uint32_t off,uint32_t dst,uint32_t len) {
    dst = (dst & 0x1fffffff) | HH_RDRAM;
    for(unsigned i=1;i<num_sections;i++){
        SectionTableEntry *s=&section_table[i];
        if(off==s->rom_addr && dst==s->ram_addr) {
            for(unsigned j=1;j<num_sections;j++){
                SectionTableEntry *o=&section_table[j];
                if(dst<o->ram_addr+o->size && o->ram_addr<dst+s->size) active[j]=0;
            }
            active[i]=1;

            if(getenv("KIRBY_TRACE")) fprintf(stderr,"overlay %d loaded %x -> %x (%x)\n",i,off,dst,len);
        }
    }
}
recomp_func_t *get_function(int32_t pc) {
    for(unsigned i=0;i<num_sections;i++) {
        SectionTableEntry *s=&section_table[i];
        uint32_t off=(uint32_t)pc-s->ram_addr;
        if(!active[i] || off>=s->size)continue;
        for(unsigned j=0;j<s->num_funcs;j++)
            if(s->funcs[j].offset==off)return s->funcs[j].func;
    }

    hh_fatal("unmapped call %08x",pc);
}
#define SERVICE(name) void name##_recomp(uint8_t *rdram,recomp_context *ctx)
#define PAIR(h,l) (((uint64_t)(uint32_t)ctx->h<<32)|(uint32_t)ctx->l)
#define A PAIR(r4,r5)
#define B PAIR(r6,r7)
static void ret64(recomp_context *c,uint64_t n) {c->r2=(int32_t)(n>>32);c->r3=(int32_t)n;}
SERVICE(__ll_mul){ret64(ctx,A*B);}
SERVICE(__ll_div){ret64(ctx,(int64_t)A/(int64_t)B);}
SERVICE(__ull_div){ret64(ctx,A/B);}
SERVICE(__ull_rem){ret64(ctx,A%B);}
SERVICE(osEepromRead){ctx->r2=hh_eeprom_rw(0,ctx->r5 & 255,ctx->r6,8);}
SERVICE(osEepromWrite){ctx->r2=hh_eeprom_rw(1,ctx->r5 & 255,ctx->r6,8);}
SERVICE(osMotorInit){ctx->r2=1;}
SERVICE(__osMotorAccess){ctx->r2=1;}
SERVICE(osPfsInitPak){ctx->r2=1;}
SERVICE(__osSpSetPc){ctx->r2=0;}
SERVICE(__osSetFpcCsr){ctx->r2=0;}
int32_t hh_bk_map(void) {return 0;}
void hh_heap_check(void) {}
extern int osDpSetNextBuffer(void *, uint64_t);
SERVICE(osDpSetNextBuffer){ctx->r2=osDpSetNextBuffer((void*)(uintptr_t)ctx->r4,ctx->r5);}
SERVICE(osEPiRawStartDma){hh_fatal("unsupported raw DMA");}
SERVICE(osPfsAllocateFile){ctx->r2=1;}
SERVICE(osPfsDeleteFile){ctx->r2=1;}
SERVICE(osPfsFindFile){ctx->r2=1;}
SERVICE(osPfsFreeBlocks){ctx->r2=1;}
SERVICE(osPfsReadWriteFile){ctx->r2=1;}
char _ftext[1], _fbss[1], __assets_start[1], __assets_end[1];
__attribute__((weak)) void handheld_menu_notify(const char *s) {}
__attribute__((weak)) void handheld_menu_notify_wait(const char *s) {}
__attribute__((weak)) int handheld_menu_resume_prompt(void) {return 0;}

/* This overlay generates a short MIPS routine in RAM after DMA. Execute
 * the guest instructions, including delay slots and calls back to the
 * translated game. Never execute the RAM as native code. */
static void run_ram(uint8_t *ram, recomp_context *c) {
    uint32_t pc=0x80300170, next=pc+4, call=0;
    int returning=0;
    gpr r[32];
    memcpy(r,c,sizeof(r));
    for(int n=0;n<256;n++){
        if(pc<0x80300170 || pc>=0x80300230 || pc%4) hh_fatal("RAM PC %x",pc);
        uint32_t w=hh_rd32(pc), s=w>>21&31, t=w>>16&31, d=w>>11&31;
        uint32_t addr=(uint32_t)r[s]+(int16_t)w, old=pc, invoke=call;
        int done=returning;
        pc=next; next+=4; r[0]=0; call=0;
        switch(w>>26){
        case 0:
            if(!w)break;
            if((w&63)==8 && s==31) returning=1;
            else if((w&63)==37) r[d]=r[s]|r[t];
            else hh_fatal("RAM special %x",w);
            break;
        case 3: r[31]=(int32_t)(old+8);call=(old&0xf0000000)|(w&0x3ffffff)*4;break;
        case 4: if(r[s]==r[t]) next=old+4+(int16_t)w*4;break;
        case 9: r[t]=(int32_t)addr;break;
        case 13:r[t]=r[s]|(uint16_t)w;break;
        case 15:r[t]=(int32_t)(w<<16);break;
        case 35: case 43:
            if(addr-HH_RDRAM>=HH_RDRAM_SIZE || addr%4)hh_fatal("RAM access %x",addr);
            if(w>>26==35)r[t]=(int32_t)hh_rd32(addr);
            else hh_wr32(addr,r[t]);
            break;
        default:hh_fatal("RAM op %x",w);
        }
        if(done || invoke) {
            memcpy(c,r,sizeof(r));
            if(done)return;
            get_function(invoke)(ram,c);
            memcpy(r,c,sizeof(r));
        }
    }
    hh_fatal("RAM instruction limit");
}
recomp_func_t *hh_lookup(uint32_t pc,recomp_context *ctx) {
    if(pc==0x80300170 && active[20])return run_ram;
    return get_function(pc);
}
