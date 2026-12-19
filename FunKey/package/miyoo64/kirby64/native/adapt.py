"""Adapt a private copy of Miyoo64's handheld runtime."""
from pathlib import Path
import re

hh = Path("hh")
def edit(name, old, new):
    path = hh / name
    s = path.read_text()
    if old not in s:
        raise ValueError(f"unexpected {name}: {old}")
    path.write_text(s.replace(old, new))

edit("hh_boot.c", "#ifdef TARGET_HANDHELD", "#if 0")
edit("hh_boot.c", "hh_romscreen_finish();", "")
edit("hh_boot.c", "    hh_install_crash_handler();", """    hh_install_crash_handler();
    extern void kirby_init(void);
    kirby_init();""")
edit("hh_boot.c", "SESSION drm", "SESSION Kirby")
edit("hh_boot.c", "MAP_SHARED | MAP_FIXED", "MAP_SHARED")
edit("hh_boot.c", "    hh_load_rom(rom ? rom : HH_DEFAULT_ROM);",
     """    hh_load_rom(rom ? rom : HH_DEFAULT_ROM);
    if (hh_rom_size != 32*1024*1024) exit(1);""")
edit("hh_boot.c", "#if defined(TARGET_MIYOO)", "#if 0")
edit("hh_hw.c", "#define HH_EEP_BLOCKS 64", "#define HH_EEP_BLOCKS 256")
edit("hh_hw.c", "    if (mb != 0) {", """    extern void kirby_dma(u32,u32,u32);
    kirby_dma(off, dram, size);
    if (mb != 0) {""")
edit("hh_plat.c","hh_aspclassic_run", "hh_aspmain_run")
edit("hh_os.c", "#define HH_MAX_THREADS 16", "#define HH_MAX_THREADS 160")
edit("hh_os.c", "    f->pri = pri;\n    hh_preempt_check();", """    f->pri = pri;
    if (f == g_cur && pri == OS_PRIORITY_IDLE) { osStopThread(t); return; }
    hh_preempt_check();""")
edit("include/hh_game.h", '"drm"', '"kirby64"')
edit("include/hh_game.h", "0x44524D53u", "0x4B363453u")
edit("hh_input.c", "ROTATE, OK", "JUMP, OK")
edit("hh_input.c", "ROTATE BACK, CANCEL", "INHALE, CANCEL")
edit("hh_input.c", "LANDING GUIDE", "C BUTTON")
edit("hh_input.c", "PASSWORD (Z+L+R+LEFT)", "LIFT")
edit("hh_input.c", "MARATHON: RAISE VIRUSES", "LIFT")
edit("hh_input.c", "MOVE CAPSULE, MENUS", "MOVE, MENUS")
path = hh / "hh_recomp.c"
s = path.read_text()
s = s[:s.index("struct hh_func_ent")] + s[s.index("void hh_recomp_stub"):]
s = s.replace('hh_fatal("pause_self");','hhSpinWait();')
s = s.replace("hh_drm_recv(q, m ? hh_rd32(m) : 0);", "(void)q;")
s = s.replace("hle_osEepromProbe(uint8_t *rdram, recomp_context *ctx) { RET(1);", "hle_osEepromProbe(uint8_t *rdram, recomp_context *ctx) { RET(2);")
s = s[:s.index("/* Dr. Mario 64's own pad read")] + s[s.index("/* DRM_TRACE_FROM"):]
path.write_text(re.sub(r'void hle_(\w+)\(',r'void \1_recomp(',s))
(hh/'drm_layout.h').write_text('#define DRM_ENTRY 0x80000400u\n#define HH_DEFAULT_ROM "NK4E.z64"\n')
(hh/'drm_hle.h').write_text('')
edit("hh_boot.c", '"DR.MARIO 64", 11', '"Kirby64", 7')
edit("hh_boot.c", 'Dr. Mario 64 (USA)', 'Kirby 64 (USA)')
# Reserve the MIPS argument save area at each thread entry. Kirby recycles its
# thread storage between scenes, so reuse the host stacks of destroyed threads.
edit("hh_recomp.c", "(int32_t)sp;", "(int32_t)(sp-16);")
edit("hh_os.c","if (f->state == HH_T_FREE)\n            continue;\n        if (f->t->priority", "if (f->state == HH_T_FREE || f->dead)\n            continue;\n        if (f->t->priority")
edit("hh_os.c","    if (f == NULL) {\n        for (i = 0; i < HH_MAX_THREADS &&", """    if (!f) {
        for (i=0;i<HH_MAX_THREADS;i++)
            if (g_thr[i].dead && &g_thr[i]!=g_cur) {f=&g_thr[i]; break;}
    }
    if (f == NULL) {
        for (i = 0; i < HH_MAX_THREADS &&""")
edit("gfx/gfx_pc.c","    img = seg_addr((uintptr_t) bg->imagePtr);","""    HhObjBg decoded = *bg;
    uint16_t *h = (uint16_t *)&decoded;
    for (int k=0;k<8;k++) h[k] = hh_rd16((uintptr_t)ptr + k*2);
    decoded.imageFmt = hh_rd8((uintptr_t)ptr+22);
    decoded.imageSiz = hh_rd8((uintptr_t)ptr+23);
    decoded.scaleW = hh_rd16((uintptr_t)ptr+28);
    decoded.scaleH = hh_rd16((uintptr_t)ptr+30);
    bg = &decoded;
    img = seg_addr((uintptr_t) bg->imagePtr);""")
edit("hh_os.c","#define HH_STACK_POOL (4u << 20)","#define HH_STACK_POOL (18u << 20)")
edit("hh_os.c","(192u << 10)", "(96u << 10)")
# S2DEX2 overloads the F3DEX2 triangle opcode with the palette load command.
edit("gfx/gfx_pc.c","        gfx_cur_cmd = cmd;", """        static bool objects;
        if (opcode==0xdd) objects=cmd->words.w1==0x3c3b0;
        if (objects && opcode==5 && cmd->words.w0==0x05000017) {
            uintptr_t obj=(uintptr_t)seg_addr(cmd->words.w1);
            if(obj>=HH_RDRAM && obj<HH_RDRAM+HH_RDRAM_SIZE-24 && hh_rd32(obj)==0x30) {
                rdp.palette=rdp.tlut_base=seg_addr(hh_rd32(obj+4));
                rdp.tlut_tmem=hh_rd16(obj+8);
            }
            cmd++;
            continue;
        }
        gfx_cur_cmd = cmd;""")
for file in ['gfx/gfx_pc.c','gfx/gfx_soft.c']:
    edit(file,'int img_w, int img_h, int fmt, const uint8_t *tlut', 'int img_w, int img_h, int fmt, int siz, int tint, const uint8_t *prim, const uint8_t *tlut')
edit("gfx/gfx_pc.c","bg->imageFmt == G_IM_FMT_CI ? 1 : 0, rdp.palette,","bg->imageFmt, bg->imageSiz, !copy, (uint8_t *)&rdp.prim_color, rdp.palette,")
path=hh/'gfx/gfx_soft.c'
s=path.read_text()
i=s.index("void gfx_soft_draw_bg(")
j=s.index("            uint16_t p;",i)
k=s.index("        }\n    }\n    sNatDirty",j)
s=s[:j]+Path(__file__).with_name('bg.inc').read_text()+s[k:]
s=s.replace("if (fmt == 1 && !tlut) return;", """if (fmt==2 && !tlut) return;
    if (img_w>1024 || img_h>1024 || siz>2) return;
    if (x0<sScX0) u0+=(sScX0-x0)*dudx;
    if (y0<sScY0) v0+=(sScY0-y0)*dvdy;""")
path.write_text(s)
# ADPCM bitstreams arrive as bytes, while the predictor book and loop
# history contain halfwords. Internal mixer state stays in host order.
edit('audio/hh_mixer.c','memcpy(BUF_U8(dest_addr), source_addr, ROUND_UP_8(nbytes));', '''for (int i=0;i<ROUND_UP_8(nbytes);i++)
        BUF_U8(dest_addr)[i]=((const uint8_t*)source_addr)[i^3];''')
edit('audio/hh_mixer.c','memcpy(rspa.adpcm_table, book_source_addr, num_entries_times_16);', '''if (num_entries_times_16>sizeof(rspa.adpcm_table))return;
    for(int i=0;i<num_entries_times_16/2;i++)
        ((int16_t*)rspa.adpcm_table)[i]=book_source_addr[i^1];''')
edit('audio/hh_mixer.c','memcpy(out, rspa.adpcm_loop_state, 16 * sizeof(int16_t));','for(int i=0;i<16;i++)out[i]=(*rspa.adpcm_loop_state)[i^1];')
edit('audio/hh_mixer.c','memcpy(dest_addr, BUF_S16(source_addr), ROUND_UP_8(nbytes));','''for(int i=0;i<ROUND_UP_8(nbytes)/2;i++)
        dest_addr[i^1]=BUF_S16(source_addr)[i];''')
edit("kit/platform/miyoo_menu.c", "DR. MARIO 64", "KIRBY 64")
# Kirby uses F3DEX2 BranchLessZ to select level-of-detail meshes.
edit('gfx/gfx_pc.c','            case (uint8_t)G_RDPHALF_1:', '''            case G_BRANCH_Z: {
                unsigned v=(cmd->words.w0&0xfff)/2;
                if (objects || v>=MAX_VERTICES) break;
                const struct LoadedVertex *p=&rsp.loaded_vertices[v];
                float depth=p->_w>0 ? (1.0f+p->_z/p->_w)*511.0f*65536.0f : 0;
                if (depth<=(float)cmd->words.w1 || depth>1023.0f*65536.0f) {
                    uintptr_t target=(uintptr_t)seg_addr(gfx_rdp_raw_hi);
                    if (target>=HH_RDRAM && target<HH_RDRAM+HH_RDRAM_SIZE && !(target&7))
                        cmd=(Gfx *)(target-sizeof(Gfx));
                }
                break;
            }
            case (uint8_t)G_RDPHALF_1:''')
# The same DMA command also reloads the signed 16-bit delay line. Keep it
# in PCM order when mixing. Only compressed loads need byte-by-byte order.
edit("audio/hh_aspmain.c","case 4: aLoadBufferImpl(n64ptr(w1), (uint16_t) (w0 & 0xFFF), (uint16_t) ((w0 >> 12) & 0xFFF)); break;", """case 4: {
            int j=k+1;
            while(j<count && (cmd[2*(j-k)]>>24)==15) j++;
            int compressed=j<count && (cmd[2*(j-k)]>>24)==1;
            unsigned bytes=(w0>>12)&4095;
            void *source=n64ptr(w1);
            if (compressed) aLoadBufferImpl(source,w0&4095,bytes);
            else {
                extern void load_pcm(const int16_t *, unsigned, unsigned);
                load_pcm(source,w0&4095,bytes);
            }
            break;
        }""")
edit("audio/hh_mixer.c","void aLoadBufferImpl(", """void load_pcm(const int16_t *src, unsigned off, unsigned bytes) {
    for(unsigned i=0;i<ROUND_UP_8(bytes)/2;i++) BUF_S16(off)[i]=src[i^1];
}
void aLoadBufferImpl(""")
# Let the existing T113 display engine scale a native frame once. The port's
# internal menu still lays out at 640x480 and is reduced only for display.
edit("gfx/gfx_sdl12.c","SDL_SetVideoMode(SCREEN_W, SCREEN_H, 32,","SDL_SetVideoMode(BASE_W, BASE_H, 32,")
edit("gfx/gfx_sdl12.c","if (sw <= 0 || sh <= 0) return;", """if (sw <= 0 || sh <= 0) return;
    if(sScreen->w==BASE_W && sScreen->h==BASE_H && sScreen->format->BitsPerPixel==32) {
        for(int y=0;y<BASE_H;y++) {
            uint32_t *dst=(uint32_t*)((uint8_t*)sScreen->pixels+y*sScreen->pitch);
            const uint32_t *src=stage+sw*(y*sh/BASE_H);
            if(sw==BASE_W) memcpy(dst,src,BASE_W*4);
            else for(int x=0;x<BASE_W;x++) dst[x]=src[x*sw/BASE_W];
        }
        miyoo_menu_overlay(sScreen);
        return;
    }""")
edit("gfx/gfx_sdl12.c", "(sScreen->w == SCREEN_W && sScreen->h == SCREEN_H))\n        return 0;", "(sScreen->w <= SCREEN_W && sScreen->h <= SCREEN_H))\n        return 0;")
edit("gfx/gfx_sdl12.c","sScreen->w != SCREEN_W || sScreen->h != SCREEN_H; /* a larger","sScreen->w > SCREEN_W || sScreen->h > SCREEN_H; /* a larger")
edit("kit/platform/miyoo_menu.c","SDL_BlitSurface(sDraw, NULL, screen, NULL);","""if(screen->w<sDraw->w) SDL_SoftStretch(sDraw,NULL,screen,NULL);
        else SDL_BlitSurface(sDraw, NULL, screen, NULL);""")
edit("hh_gfx.c",'"Dr. Mario 64"', '"Kirby 64"')
# Convert eight RGBA5551 pixels per iteration. vrev32 handles the
# halfword ordering of the emulated framebuffer.
edit("gfx/gfx_soft.c", "            for (; x + 1 < w; x += 2) {\n                const uint32_t v = wp[x >> 1];", """            for (;x+8<=w;x+=8) {
                uint16x8_t v=vrev32q_u16(vld1q_u16((const uint16_t*)wp+x));
                uint8x8x4_t rgba;
                rgba.val[0]=vshrn_n_u16(vshlq_n_u16(v,10),8);
                rgba.val[1]=vshrn_n_u16(vshlq_n_u16(v,5),8);
                rgba.val[2]=vshrn_n_u16(v,8);
                rgba.val[3]=vdup_n_u8(255);
                for(int k=0;k<3;k++) rgba.val[k]=vsri_n_u8(rgba.val[k],rgba.val[k],5);
                vst4_u8((uint8_t*)(d+x),rgba);
            }
            for (; x + 1 < w; x += 2) {
                const uint32_t v = wp[x >> 1];""")
edit("gfx/gfx_soft.c","        for (int x = 0; x < w; x++) {\n            const uint32_t c = sp[x];","""        int x=0;
        if (!(row&3)) for(;x+8<=w;x+=8) {
            uint8x8x4_t c=vld4_u8((const uint8_t*)(sp+x));
            uint16x8_t v=vshll_n_u8(c.val[2],8);
            v=vsriq_n_u16(v,vshll_n_u8(c.val[1],8),5);
            v=vsriq_n_u16(v,vshll_n_u8(c.val[0],8),10);
            v=vorrq_u16(v,vdupq_n_u16(1));
            vst1q_u16((uint16_t*)hh_xa(row)+x,vrev32q_u16(v));
        }
        for (; x < w; x++) {
            const uint32_t c = sp[x];""")
# Defer the graphics completion interrupt in headless runs too, so the
# scheduler can attach the display callback before the DP reports done.
edit("hh_os.c","g_rsp_yield = ms > 0 && g_paced;", "g_rsp_yield = ms > 0;")
# S2DEX backgrounds bypass the triangle renderer. Commit the pending
# scissor before drawing the status strip below the 3D viewport.
edit("gfx/gfx_pc.c", "    x0 = (int) (bg->frameX", """    if (gfx_raw_sc_valid) {
        gfx_rapi->set_scissor(rdp.scissor.x,rdp.scissor.y,rdp.scissor.width,rdp.scissor.height);
        rendering_state.scissor=rdp.scissor;
    }
    x0 = (int) (bg->frameX""")
# F3DEX2 InsertMatrix writes pairs of signed 16.16 coefficients into the
# combined transform. Keep the translation when a sprite overrides its axes.
edit("gfx/gfx_pc.c","        case G_MW_NUMLIGHT:", """        case G_MW_MATRIX: {
            if ((offset & 3) || offset >= 64) break;
            unsigned row=(offset & 31)/8, col=(offset & 4)/2;
            for(unsigned i=0;i<2;i++) {
                float *v=&rsp.MP_matrix[row][col+i];
                uint16_t bits=(uint16_t)(i ? data : data>>16);
                float whole=floorf(*v);
                *v=offset<32 ? (int16_t)bits+(*v-whole) : whole+bits*(1.0f/65536.0f);
            }
            break;
        }
        case G_MW_NUMLIGHT:""")
