#undef NDEBUG
#include "utilities.h"
#include "music.h"
#include "save_manager.h"
#include "controls.h"
#include <assert.h>
#include <glib.h>
#include <png.h>
#include <turbojpeg.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void sound_stop(void) {}
void save_manager_open(void) { assert(0); }
void save_manager_close(void) { assert(0); }
bool save_manager_tick(void) { return false; }
bool save_manager_key(enum key k) { return k == WB_B; }
void save_manager_tap(int row) { (void)row; }
void save_manager_view(struct view *v) { (void)v; }

static struct view page(void)
{
    struct view v = {.selected=-1};
    utility_view(&v);
    return v;
}

static void wait_for_change(void)
{
    for (int i=0; i<2000; i++) {
        if (utility_tick()) return;
        usleep(1000);
    }
    assert(0);
}

int main(int argc, char **argv)
{
    /* Both decoder paths point back here. Check the exact argv, including
     * spaces and shell characters. Keep the WAV process alive until stopped. */
    if (!strcmp(argv[0],"mpg123"))
        return argc!=7 || !strstr(argv[6],"/Music/Album/A $(test).MP3");
    if (!strcmp(argv[0],"aplay")) {
        if (argc!=5 || !strstr(argv[4],"/Music/B.wav")) return 1;
        sleep(5);
        return 0;
    }
    char root[]="/dev/shm/t113-media-XXXXXX";
    if (access("/dev/shm",W_OK)) return 77;
    assert(mkdtemp(root) && !chdir(root));
    assert(!mkdir("Music",0700) && !mkdir("Music/Album",0700) && !mkdir("Gallery",0700));
    const char *files[]={"Music/Album/A $(test).MP3","Music/B.wav","Music/C.mp3",
                         "Music/.hidden.wav","Gallery/ignore.mp3","Outside.wav","Outside.png"};
    for (size_t i=0;i<G_N_ELEMENTS(files);i++) assert(g_file_set_contents(files[i],"x",1,NULL));
    utility_open(MUSIC);
    wait_for_change();
    assert(page().music && !strcmp(page().lines[MUSIC_FIRST],"Album/A $(test).MP3"));
    assert(!*page().lines[MUSIC_FIRST+3]);
    utility_tap(1);
    wait_for_change();
    assert(page().playing && page().track==MUSIC_FIRST+1);
    utility_tap(1);
    assert(!page().playing && music_poll()==PAUSED);
    utility_key(WB_A);
    assert(page().playing && music_poll()==PLAYING);
    utility_tap(2);
    wait_for_change();
    assert(!page().playing && strstr(page().hint,"Cannot play"));
    utility_key(WB_LEFT);
    assert(page().playing && page().track==MUSIC_FIRST+1);
    utility_key(WB_A);
    assert(utility_key(WB_B));
    utility_close();
    assert(music_poll()==STOPPED);

    png_image png={.version=PNG_IMAGE_VERSION,.width=2,.height=1,.format=PNG_FORMAT_RGB};
    unsigned char rgb[6]={255,0,0,0,255,0};
    assert(png_image_write_to_file(&png,"Gallery/A.png",0,rgb,0,NULL));
    tjhandle encoder=tjInitCompress();
    unsigned char *jpeg=NULL;
    unsigned long len=0;
    assert(encoder && !tjCompress2(encoder,rgb,1,0,2,TJPF_RGB,&jpeg,&len,TJSAMP_444,90,0));
    assert(g_file_set_contents("Gallery/B.JPEG",(char *)jpeg,len,NULL));
    tjFree(jpeg);
    tjDestroy(encoder);
    utility_open(GALLERY);
    wait_for_change();
    assert(!strcmp(page().lines[0],"A.png") && !*page().lines[2]);
    utility_tap(0);
    assert(page().image && page().width==1000 && page().height==500);
    assert(!utility_key(WB_B));
    utility_tap(1);
    assert(page().image && page().width==400 && page().height==800);
    assert(!utility_key(WB_B) && utility_key(WB_B));
    utility_close();
    for (size_t i=0;i<G_N_ELEMENTS(files);i++) assert(!unlink(files[i]));
    assert(!unlink("Gallery/A.png") && !unlink("Gallery/B.JPEG"));
    assert(!rmdir("Music/Album") && !rmdir("Music") && !rmdir("Gallery"));
    assert(!chdir("/") && !rmdir(root));
    return 0;
}
