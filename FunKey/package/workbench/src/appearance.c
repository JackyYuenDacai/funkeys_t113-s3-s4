#include "appearance.h"
#include "theme_pack.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PROFILE "appearance-v1"
#define NAME_BYTES 256
static struct appearance {
    uint8_t theme;
    char file[NAME_BYTES], package[NAME_BYTES];
} saved;
enum { MAX_CUSTOM=48 };
static struct theme active, options[THEME_COUNT+MAX_CUSTOM];
static char paths[THEME_COUNT+MAX_CUSTOM][NAME_BYTES];
static int total=THEME_COUNT, offset, selected;
static struct artwork art;
static uint16_t *wall;
static char message[WB_COLS];
static int choice, count;
static bool preview_ok;
static uint8_t still;

bool appearance_motion(void)
{
    return !still && active.animation.count && art.icons[PARTICLES].rgba;
}

#ifndef WB_PC
#include <glib.h>
#include "theme_cache.h"
#include <errno.h>
#include <png.h>
#include <turbojpeg.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#ifndef WB_MOUNT
#define WB_MOUNT "/mnt"
#endif
#define FOLDER WB_MOUNT "/Wallpapers"
static GPtrArray *files;

static bool local_sd(void)
{
    struct stat root, sd;
    return !stat("/", &root) && !stat(WB_MOUNT, &sd) && root.st_dev != sd.st_dev;
}

static int compare(const void *a, const void *b)
{
    return g_ascii_strcasecmp(*(const char *const *)a, *(const char *const *)b);
}

/* Accept a single regular file in Wallpapers. Never follow a path from a
 * saved profile into another directory or keep the SD open across USB sharing. */
static uint16_t *load_wall(const char *name)
{
    if (!wallpaper_name(name) || !local_sd()) return NULL;
    int dir = open(FOLDER, O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if (dir < 0) return NULL;
    int fd = openat(dir,name,O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
    close(dir);
    if (fd < 0) return NULL;
    struct stat st;
    bool ok = !fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_size > 0 &&
              st.st_size <= 16*1024*1024;
    g_autoptr(GMappedFile) file = ok ? g_mapped_file_new_from_fd(fd,FALSE,NULL) : NULL;
    close(fd);
    if (!file) return NULL;
    unsigned char *data = (unsigned char *)g_mapped_file_get_contents(file);
    size_t len = g_mapped_file_get_length(file);
    return decode_wall(data,len);
}

uint16_t *decode_wall(unsigned char *data,size_t len)
{
    return decode_picture(data,len,NULL,NULL);
}

/* Wallpapers fill the display. Gallery fits the whole picture into its preview. */
uint16_t *decode_picture(unsigned char *data,size_t len,int *width,int *height)
{
    g_autofree unsigned char *rgb = NULL;
    bool ok;
    int w=0,h=0;
    if (len >= 8 && !png_sig_cmp(data,0,8)) {
        png_image img = {.version=PNG_IMAGE_VERSION};
        ok = png_image_begin_read_from_memory(&img,data,len) && img.width && img.height &&
             img.width<=8192 && img.height<=8192 && img.width*img.height<=12582912;
        if (ok) {
            w=img.width; h=img.height;
            img.format=PNG_FORMAT_RGB;
            png_color background={0,0,0};
            rgb=g_try_malloc(PNG_IMAGE_SIZE(img));
            ok=rgb && png_image_finish_read(&img,&background,rgb,0,NULL);
        }
        png_image_free(&img);
    } else {
        tjhandle decoder = tjInitDecompress();
        int sub,space;
        if (!decoder) return NULL;
        ok = !tjDecompressHeader3(decoder,data,len,&w,&h,&sub,&space) &&
             w>0 && h>0 && w<=8192 && h<=8192 && w*h<=25165824;
        if (ok) {
            while ((w>=WALL_W*2 && h>=WALL_H*2) || w*h>12582912) {
                w=(w+1)/2; h=(h+1)/2;
            }
            rgb=g_try_malloc((size_t)w*h*3);
            ok=rgb && !tjDecompress2(decoder,data,len,rgb,w,0,h,TJPF_RGB,TJFLAG_FASTDCT);
        }
        tjDestroy(decoder);
    }
    if (!ok) return NULL;
    int dw=WALL_W, dh=WALL_H;
    int cw=MAX(1,MIN(w,h*dw/dh)), ch=MAX(1,MIN(h,w*dh/dw));
    if (width && height) {
        cw=w; ch=h;
        *width=dw=MAX(1,MIN(1000,800*w/h));
        *height=dh=MAX(1,MIN(800,1000*h/w));
    }
    uint16_t *out=malloc(dw*dh*sizeof(*out));
    if (!out) return NULL;
    for (int y=0; y<dh; ++y) {
        int row=((h-ch)/2+y*ch/dh)*w;
        for (int x=0; x<dw; ++x) {
            const unsigned char *p=rgb+3*(row+(w-cw)/2+x*cw/dw);
            out[y*dw+x]=(p[0]>>3)<<11 | (p[1]>>2)<<5 | (p[2]>>3);
        }
    }
    return out;
}
#define THEMES WB_MOUNT "/Theme"
#ifndef WB_BUILTINS
#define WB_BUILTINS "/usr/share/t113boy/builtin"
#endif

/* Keep the original three profile IDs and swatches. Their small packs live
 * on rootfs so they also work while the PC owns the SD card. */
static void load_builtin(int index,struct theme *style,struct artwork *assets)
{
    theme_builtin(style,index);
    int dir=open(WB_BUILTINS,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if(dir<0) return;
    char name[64];
    snprintf(name,sizeof name,"%s.t113theme",style->name);
    struct theme candidate;
    if(pack_read(dir,name,&candidate,assets)) *style=candidate;
    close(dir);
}

static int skipped;
static bool pack_name(const char *name)
{
    const char *ext=strrchr(name,'.');
    return name[0]!='.' && ext && !g_ascii_strcasecmp(ext,".t113theme") &&
        strlen(name)<NAME_BYTES && !strpbrk(name,"/\\\r\n") && g_utf8_validate(name,-1,NULL);
}

static void scan_themes(void)
{
    skipped=0;
    total=THEME_COUNT;
    if(!local_sd()) return;
    mkdir(THEMES,0755);
    int fd=open(THEMES,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if(fd<0) return;
    g_autoptr(GPtrArray) names=g_ptr_array_new_with_free_func(g_free);
    GDir *dir=g_dir_open(THEMES,0,NULL);
    if(dir) {
        const char *s;
        while(names->len<MAX_CUSTOM && (s=g_dir_read_name(dir)))
            if(pack_name(s)) g_ptr_array_add(names,g_strdup(s));
        g_dir_close(dir);
        g_ptr_array_sort(names,compare);
    }
    for(unsigned i=0;i<names->len;i++) {
        const char *name=names->pdata[i];
        if(!pack_read(fd,name,&options[total],NULL)) { skipped++; continue; }
        strcpy(paths[total],name);
        total++;
    }
    close(fd);
}

static void export_theme(void)
{
    if(!local_sd()) { strcpy(message,"SD storage unavailable"); return; }
    int dir=open(THEMES,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if(dir<0) { strcpy(message,"Cannot open /mnt/Theme"); return; }
    char name[32];
    int fd=-1;
    for(int i=1;i<=MAX_CUSTOM;i++) {
        snprintf(name,sizeof name,"Custom-%02d.t113theme",i);
        fd=openat(dir,name,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0644);
        if(fd>=0 || errno!=EEXIST) break;
    }
    struct theme copy=active;
    snprintf(copy.name,sizeof copy.name,"Custom %.2s",name+7);
    const uint16_t *background=appearance_wallpaper();
    g_autofree uint16_t *generated=background ? NULL : skin_snapshot(copy.backdrop);
    if(!background) background=generated;
    bool ok=fd>=0 && background && pack_write(fd,&copy,&art,background) && !fsync(fd);
    if(fd>=0) {
        if(close(fd)) ok=false;
        if(!ok) unlinkat(dir,name,0);
        fsync(dir);
    }
    close(dir);
    if(ok) snprintf(message,sizeof message,"Saved /mnt/Theme/%s",name);
    else strcpy(message,"Unable to export theme");
}

static bool load_package(const char *name,struct theme *style,struct artwork *assets,
                         bool reload)
{
    struct theme_source key;
    if(!local_sd() || !pack_name(name) || !theme_source_stat(&key,THEMES,name)) return false;
    if(!reload && theme_cache_load(&key,style,assets)) return true;
    int dir=open(THEMES,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if(dir<0) return false;
    bool ok=pack_read(dir,name,style,assets);
    close(dir);
    if(ok) theme_cache_save(&key,style,assets);
    return ok;
}
#endif

static const char *filename(void)
{
#ifndef WB_PC
    if(choice) return files->pdata[choice-1];
#endif
    return "";
}

static void preview(const char *name,bool reload,bool save_cache)
{
    free(wall);
    wall=NULL;
#ifndef WB_PC
    struct theme_source key;
    if(*name && local_sd() && theme_source_stat(&key,FOLDER,name)) {
        struct artwork tmp={0};
        if(!reload && theme_cache_load(&key,NULL,&tmp)) wall=tmp.wall;
        else {
            wall=load_wall(name);
            if(wall && save_cache) theme_cache_save(&key,NULL,&(struct artwork){.wall=wall});
        }
    }
#else
    (void)reload; (void)save_cache;
#endif
    preview_ok=!*name || wall;
}

static void restore(bool reload)
{
    struct theme candidate;
#ifndef WB_PC
    struct artwork assets={0};
    if(!*saved.package) load_builtin(saved.theme,&candidate,&assets);
    else if(!load_package(saved.package,&candidate,&assets,reload)) {
        if(reload) {
            strcpy(message,"Invalid package. Kept current theme.");
            return;
        }
        load_builtin(WAVE,&candidate,&assets);
        strcpy(message,"Theme unavailable. Using Wave.");
    }
    artwork_free(&art);
    art=assets;
#else
    theme_builtin(&candidate,saved.theme);
#endif
    active=candidate;
    preview(saved.file,reload,true);
}

void appearance_reload(void)
{
    if(*saved.package || *saved.file) restore(true);
}

void appearance_init(void)
{
    for(int i=0;i<THEME_COUNT;i++) theme_builtin(&options[i],i);
#ifndef WB_PC
    struct appearance config={0};
    if(wb_settings_read(PROFILE,&config,sizeof config) || config.theme>=THEME_COUNT ||
       config.file[NAME_BYTES-1] || config.package[NAME_BYTES-1] ||
       (*config.file && !wallpaper_name(config.file)) ||
       (*config.package && !pack_name(config.package))) config=(struct appearance){0};
    saved=config;
    if(wb_settings_read("motion-v1",&still,1) || still>1)
        still=0;
#endif
    restore(false);
}

static void locate(void)
{
    selected=saved.theme;
    for(int i=THEME_COUNT;i<total;i++) if(!strcmp(paths[i],saved.package)) selected=i;
    offset=selected/3*3;
    choice=0;
#ifndef WB_PC
    for(int i=0;i<count;i++) if(!strcmp(saved.file,files->pdata[i])) choice=i+1;
#endif
}

void appearance_open(void)
{
    message[0]=0;
#ifndef WB_PC
    scan_themes();
    if(skipped) snprintf(message,sizeof message,"Skipped %d invalid package(s)",skipped);
    files=g_ptr_array_new_with_free_func(g_free);
    if(local_sd()) {
        mkdir(FOLDER,0755);
        struct stat st;
        GDir *dir=!lstat(FOLDER,&st) && S_ISDIR(st.st_mode) ? g_dir_open(FOLDER,0,NULL) : NULL;
        if(dir) {
            const char *entry;
            while(files->len<512 && (entry=g_dir_read_name(dir)))
                if(wallpaper_name(entry)) g_ptr_array_add(files,g_strdup(entry));
            g_dir_close(dir);
            g_ptr_array_sort(files,compare);
        }
    }
    count=files->len;
#endif
    locate();
    if(*saved.file && (!choice || !wall)) preview(filename(),false,false);
}

void appearance_leave(void)
{
    if(strcmp(filename(),saved.file)) preview(saved.file,false,false);
#ifndef WB_PC
    g_clear_pointer(&files,g_ptr_array_unref);
#endif
}

void appearance_free(void)
{
    free(wall);
    wall=NULL;
#ifndef WB_PC
    artwork_free(&art);
#endif
}

int appearance_theme(void) { return selected-offset; }
const struct theme *appearance_active(void) { return &active; }
const struct theme *appearance_option(int row)
{
    return row>=0 && row<3 && offset+row<total ? &options[offset+row] : NULL;
}
const struct icon_image *appearance_icon(enum icon id) { return &art.icons[id]; }
const uint16_t *appearance_wallpaper(void) { return wall ? wall : art.wall; }

int appearance_move(int row,int direction)
{
    int i=(offset+row+direction+total)%total;
    offset=i/3*3;
    return i-offset;
}

void appearance_change(int row,int direction)
{
    message[0]=0;
    struct appearance next=saved;
    if(row==MOTION_ROW) {
        uint8_t option=!still;
#ifndef WB_PC
        if(wb_settings_write("motion-v1",&option,1)) {
            strcpy(message,"Cannot save. Check SD storage.");
            return;
        }
#endif
        still=option;
        strcpy(message,"Wallpaper motion saved");
        return;
    }
    if(row==RELOAD_ROW) {
        appearance_leave();
        appearance_open();
        restore(true);
        if(!*message) strcpy(message,"Reloaded themes and wallpapers");
        return;
    }
    if(row==EXPORT_ROW) {
#ifndef WB_PC
        export_theme();
        scan_themes();
        locate();
        if(*saved.file || wall) preview(saved.file,false,false);
#else
        strcpy(message,"Export is available on the handheld");
#endif
        return;
    }
    if(row==WALLPAPER_ROW) {
        if(direction) {
            choice=(choice+direction+count+1)%(count+1);
            preview(filename(),false,false);
            if(!preview_ok) strcpy(message,"Cannot decode this image");
            return;
        }
        if(!preview_ok) { strcpy(message,"Choose a valid image"); return; }
        memset(next.file,0,sizeof next.file);
        strcpy(next.file,filename());
    } else if(appearance_option(row)) {
        int index=offset+row;
        next.theme=index<THEME_COUNT ? index : 0;
        strcpy(next.package,paths[index]);
        if(index>=THEME_COUNT) next.file[0]=0;
    } else return;
#ifndef WB_PC
    struct theme candidate;
    struct artwork assets={0};
    if(row!=WALLPAPER_ROW) {
        if(!*next.package) load_builtin(next.theme,&candidate,&assets);
        else if(!load_package(next.package,&candidate,&assets,false)) {
            strcpy(message,"Package unavailable or invalid");
            return;
        }
    }
    if(wb_settings_write(PROFILE,&next,sizeof next)) {
        artwork_free(&assets);
        strcpy(message,"Cannot save. Check SD storage.");
        return;
    }
    if(row==WALLPAPER_ROW) {
        struct theme_source key;
        if(wall && theme_source_stat(&key,FOLDER,next.file))
            theme_cache_save(&key,NULL,&(struct artwork){.wall=wall});
    } else {
        artwork_free(&art);
        art=assets;
        active=candidate;
    }
#else
    theme_builtin(&active,next.theme);
#endif
    if(row!=WALLPAPER_ROW && strcmp(filename(),next.file)) preview(next.file,false,false);
    saved=next;
    locate();
    strcpy(message,row==WALLPAPER_ROW ? "Wallpaper saved" : "Theme saved");
}

void appearance_view(struct view *v)
{
    for(int i=0;i<3;i++) if(appearance_option(i)) strcpy(v->lines[i],options[offset+i].name);
    snprintf(v->subtitle,sizeof v->subtitle,"Themes   %d / %d",offset/3+1,(total+2)/3);
    snprintf(v->lines[3],WB_COLS,"%s",choice ? filename() : "Theme background");
#ifndef WB_PC
    const char *end=NULL;
    if(!g_utf8_validate(v->lines[3],-1,&end)) v->lines[3][end-v->lines[3]]=0;
#endif
    snprintf(v->lines[4],WB_COLS,"%d / %d",choice+1,count+1);
    strcpy(v->lines[5],message[0] ? message : !count ? "Add JPG or PNG files to /mnt/Wallpapers" :
           strcmp(filename(),saved.file) ? "Preview only. Select Apply to save." : "Current wallpaper");
    strcpy(v->lines[6],still ? "Off" : "On");
    strcpy(v->hint,"Left / right Browse     A Apply     B Back");
}
