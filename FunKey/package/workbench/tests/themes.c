/* Standalone Linux package, wallpaper and cache integration test. */
#undef NDEBUG
#include "appearance.h"
#include "motion.h"
#include "damage.h"
#include "formula.h"
#include "theme_cache.h"
#include <assert.h>
#include <fcntl.h>
#include <glib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void test_package(int dir)
{
    struct theme theme={0};
    const char bad[]="[theme]\nname=Bad\nstyle=wave\nwallpaper=../x.png\n";
    assert(!theme_parse(&theme,bad,strlen(bad)));
    assert(!wallpaper_name("../x.png"));
    theme_builtin(&theme,ARCADE);
    strcpy(theme.name,"Cartridge");
    theme.colors.focus=0x123456;
    struct artwork art={0};
    art.icons[SHUTDOWN]=(struct icon_image){calloc(32*32,4),32};
    memset(art.icons[SHUTDOWN].rgba,152,32*32*4);
    art.wall=malloc(WALL_W*WALL_H*2);
    for(int i=0;i<WALL_W*WALL_H;i++) art.wall[i]=i&65535;
    int fd=openat(dir,"sample.t113theme",O_WRONLY|O_CREAT|O_EXCL,0600);
    assert(fd>=0 && pack_write(fd,&theme,&art,art.wall));
    close(fd);
    struct theme output={0};
    struct artwork loaded={0};
    gint64 start=g_get_monotonic_time();
    assert(pack_read(dir,"sample.t113theme",&output,&loaded));
    gint64 decoded=g_get_monotonic_time()-start;
    assert(output.colors.focus==0x123456 && output.style==ARCADE);
    assert(!memcmp(loaded.icons[SHUTDOWN].rgba,art.icons[SHUTDOWN].rgba,32*32*4));
    assert(!memcmp(loaded.wall,art.wall,WALL_W*WALL_H*2));
    struct theme_source key;
    assert(theme_source_stat(&key,"Theme","sample.t113theme"));
    assert(theme_cache_save(&key,&output,&loaded));
    artwork_free(&loaded);
    start=g_get_monotonic_time();
    assert(theme_cache_load(&key,&output,&loaded));
    printf("Full package %lld us, cached %lld us\n",(long long)decoded,
           (long long)(g_get_monotonic_time()-start));
    assert(!memcmp(loaded.wall,art.wall,WALL_W*WALL_H*2));
    artwork_free(&loaded);
    key.modified++;
    assert(!theme_cache_load(&key,&output,&loaded));
    key.modified--;
    fd=open("FunKey/workbench/theme-cache-v1",O_WRONLY);
    assert(fd>=0 && lseek(fd,-1,SEEK_END)>0 && write(fd,"X",1)==1);
    close(fd);
    assert(!theme_cache_load(&key,&output,&loaded));
    assert(!loaded.wall && !loaded.icons[SHUTDOWN].rgba);
    artwork_free(&art);
    assert(!pack_read(dir,"../sample.t113theme",&output,NULL));
}

static void compare_animation(uint32_t now)
{
    lv_area_t full={0,0,WALL_W-1,WALL_H-1}, dirty;
    size_t bytes=WALL_W*WALL_H*sizeof(lv_color_t);
    g_autofree lv_color_t *scene=g_malloc(bytes), *canvas=g_malloc(bytes), *expected=g_malloc(bytes);
    g_autofree uint8_t *mask=g_malloc(WALL_W*WALL_H);
    for(int j=0;j<WALL_W*WALL_H;j++) {
        scene[j].full=(uint16_t)j;
        mask[j]=j%101;
    }
    memcpy(canvas,scene,bytes);
    lv_draw_ctx_t ctx={.buf=expected,.buf_area=&full,.clip_area=&full};
    struct damage changed;
    for(int i=0;i<30;i++) {
        if(i==7) motion_input();
        assert(motion_step(now+34*i,70,i>=12,PAGE_HOME,&dirty));
        memcpy(expected,scene,bytes);
        motion_draw(&ctx,mask);
        motion_compose(canvas,scene,mask,&changed);
        assert(!memcmp(expected,canvas,bytes));
    }
}

static void test_wallpapers(int dir)
{
    static const char *const names[]={"Wave","Arcade","Pocket","Aurora"};
    lv_area_t full={0,0,WALL_W-1,WALL_H-1}, dirty;
    size_t bytes=WALL_W*WALL_H*sizeof(lv_color_t);
    g_autofree lv_color_t *first=g_malloc(bytes), *second=g_malloc(bytes);
    lv_draw_ctx_t ctx={.buf_area=&full,.clip_area=&full};

    appearance_init();
    for(int i=0;i<4;i++) {
        appearance_open();
        appearance_change(i==3 ? appearance_move(2,1) : i,0);
        assert(!strcmp(appearance_active()->name,names[i]));
        assert(appearance_motion() && appearance_icon(PARTICLES)->rgba);
        assert(appearance_active()->animation.fps==30);
        assert(!!appearance_wallpaper()==(i==3));
        motion_pause();
        assert(motion_step(0,90,false,PAGE_HOME,&dirty));
        assert(!dirty.x1 && !dirty.y1 && dirty.x2==full.x2 && dirty.y2==full.y2);
        ctx.buf=memset(first,0,bytes);
        motion_draw(&ctx,NULL);
        assert(motion_step(34,90,false,PAGE_SETTINGS,&dirty));
        ctx.buf=memset(second,0,bytes);
        motion_draw(&ctx,NULL);
        assert(memcmp(first,second,bytes));
        compare_animation(68);
        appearance_change(MOTION_ROW,0);
        assert(!motion_step(68,90,false,PAGE_HOME,&dirty));
        appearance_change(MOTION_ROW,0);
        appearance_change(EXPORT_ROW,0);
        struct theme copy;
        struct artwork assets={0};
        assert(pack_read(dir,"Custom-01.t113theme",&copy,&assets));
        assert(assets.icons[PARTICLES].rgba && assets.wall);
        assert(!strcmp(copy.animation.dx,appearance_active()->animation.dx));
        artwork_free(&assets);
        assert(!unlinkat(dir,"Custom-01.t113theme",0));
        appearance_leave();
        appearance_free();
        appearance_init();
        assert(appearance_motion() && !strcmp(appearance_active()->name,names[i]));
        printf("%s animation and restore passed\n",names[i]);
    }
    appearance_free();
    assert(!unlinkat(dir,"Aurora.t113theme",0));
    assert(!unlink("FunKey/workbench/appearance-v1"));
    assert(!unlink("FunKey/workbench/motion-v1"));
}

static void test_matrix(int dir)
{
    int n;
    assert(!formula("1 +",&(struct signals){0},&n));
    assert(!formula("file",&(struct signals){0},&n));
    assert(formula("10 0 /",&(struct signals){0},&n) && !n);
    const char bad[]="[theme]\nname=invalid\nstyle=wave\n[animation]\ndy=2 +\n";
    assert(!theme_parse(&(struct theme){0},bad,strlen(bad)));
    appearance_init();
    appearance_open();
    appearance_change(appearance_move(2,1),0);
    const struct animation *a=&appearance_active()->animation;
    assert(appearance_motion() && a->grid==6 && a->width==1080 && a->height==1240);
    assert(appearance_active()->atlas && appearance_icon(FONT_SHEET)->size==480);
    for (int i=0;i<ICON_COUNT;i++) assert(appearance_icon(i)->rgba);
    struct signals env={.hour=12,.battery=90};
    assert(formula(a->dy,&env,&n) && n==2);
    env.input=100;
    env.music=1;
    assert(formula(a->dy,&env,&n) && n>5);
    assert(formula(a->opacity,&env,&n) && n==95);
    env.hour=1;
    env.battery=10;
    assert(formula(a->opacity,&env,&n) && n==40);
    lv_area_t dirty;
    assert(motion_step(1000,80,false,PAGE_HOME,&dirty));
    assert(!motion_step(1001,80,false,PAGE_HOME,&dirty));
    assert(motion_wait(1000,50)==33);
    assert(motion_step(1033,80,false,PAGE_HOME,&dirty));
    assert(motion_step(1066,80,false,PAGE_HOME,&dirty));
    assert(motion_wait(1066,50)==34);
    assert(!motion_step(1099,80,false,PAGE_HOME,&dirty));
    assert(dirty.x1==a->x && dirty.y2==a->y+a->height-1);
    lv_color_t pixels[1080*32]={0};
    lv_area_t strip={0,128,1079,159};
    lv_draw_ctx_t ctx={.buf=pixels,.buf_area=&strip,.clip_area=&strip};
    motion_draw(&ctx,NULL);
    lv_color_t before[1080*32];
    memcpy(before,pixels,sizeof before);
    memset(pixels,0,sizeof pixels);
    motion_input();
    assert(motion_step(1120,10,true,PAGE_UTILITY,&dirty));
    motion_draw(&ctx,NULL);
    assert(memcmp(before,pixels,sizeof pixels));
    assert(motion_step(11120,10,true,PAGE_UTILITY,&dirty));
    assert(motion_wait(11120,500)==200);
    assert(!motion_step(11200,10,true,PAGE_UTILITY,&dirty));
    motion_input();
    assert(motion_step(11201,10,true,PAGE_UTILITY,&dirty));
    assert(motion_wait(11201,500)==33);
    compare_animation(11235);
    appearance_change(MOTION_ROW,0);
    assert(!appearance_motion());
    appearance_change(MOTION_ROW,0);
    appearance_change(EXPORT_ROW,0);
    appearance_leave();
    appearance_free();
    appearance_init();
    assert(appearance_motion() && appearance_wallpaper());
    assert(!unlinkat(dir,"Matrix.t113theme",0));
    appearance_reload();
    assert(appearance_motion()); /* Missing or bad replacement keeps the active theme. */
    struct theme t;
    struct artwork assets={0};
    assert(pack_read(dir,"Custom-01.t113theme",&t,&assets));
    assert(!strcmp(a->dy,t.animation.dy) && assets.icons[PARTICLES].rgba);
    assert(!unlinkat(dir,"Custom-01.t113theme",0));
    strcpy(t.animation.dy,"-3");
    int fd=openat(dir,"Matrix.t113theme",O_WRONLY|O_CREAT|O_EXCL,0600);
    assert(fd>=0 && pack_write(fd,&t,&assets,assets.wall));
    close(fd);
    artwork_free(&assets);
    appearance_reload();
    assert(!strcmp(a->dy,"-3"));
    appearance_free();
    assert(!unlinkat(dir,"Matrix.t113theme",0));
    assert(!unlink("FunKey/workbench/motion-v1"));
}

int main(int argc,char **argv)
{
    g_autofree char *matrix=NULL;
    size_t length=0;
    if(argc>=2) assert(g_file_get_contents(argv[1],&matrix,&length,NULL));
    g_autofree char *aurora=NULL;
    size_t size=0;
    if(argc>=3) assert(g_file_get_contents(argv[2],&aurora,&size,NULL));
    char root[]="/tmp/t113-themes-XXXXXX";
    if(access("/dev/shm",W_OK)==0) {
        char shm[]="/dev/shm/t113-themes-XXXXXX";
        assert(mkdtemp(shm) && !chdir(shm));
    } else assert(mkdtemp(root) && !chdir(root));
    char cwd[256];
    assert(getcwd(cwd,sizeof cwd));
    assert(!mkdir("Theme",0700));
    int dir=open("Theme",O_RDONLY|O_DIRECTORY);
    assert(dir>=0);
    if(aurora) {
        assert(g_file_set_contents("Theme/Aurora.t113theme",aurora,size,NULL));
        test_wallpapers(dir);
    }
    test_package(dir);
    appearance_init();
    appearance_open();
    int row=appearance_move(2,1);
    assert(row==0 && !strcmp(appearance_option(row)->name,"Cartridge"));
    appearance_change(row,0);
    assert(appearance_wallpaper() && appearance_icon(SHUTDOWN)->size==32);
    appearance_change(EXPORT_ROW,0);
    appearance_leave();
    appearance_free();
    assert(!unlinkat(dir,"sample.t113theme",0));
    appearance_init();
    appearance_open();
    row=appearance_move(2,1);
    appearance_change(row,0);
    assert(appearance_active()->colors.focus==0x123456 && appearance_wallpaper());
    assert(appearance_icon(SHUTDOWN)->rgba[0]==152);
    appearance_change(RELOAD_ROW,0);
    assert(appearance_wallpaper() && appearance_active()->style==ARCADE);
    appearance_leave();
    appearance_free();
    appearance_init();
    assert(appearance_wallpaper() && appearance_icon(SHUTDOWN)->size==32);
    appearance_free();
    close(dir);
    assert(!unlink("Theme/Custom-01.t113theme"));
    if(matrix) {
        assert(g_file_set_contents("Theme/Matrix.t113theme",matrix,length,NULL));
        int folder=open("Theme",O_RDONLY|O_DIRECTORY);
        assert(folder>=0);
        test_matrix(folder);
        close(folder);
    }
    assert(!unlink("FunKey/workbench/appearance-v1"));
    assert(!unlink("FunKey/workbench/theme-cache-v1"));
    assert(!rmdir("FunKey/workbench") && !rmdir("FunKey"));
    assert(!rmdir("Theme") && !rmdir("Wallpapers"));
    assert(!chdir("/") && !rmdir(cwd));
    puts("Package round trip, cache invalidation, wallpaper and restore passed");
}
