#include "theme_pack.h"
#include "appearance.h"
#include <archive.h>
#include <archive_entry.h>
#include <fcntl.h>
#include <glib.h>
#include <png.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *const icon_names[ICON_COUNT]={
    "sleep","restart","power","brightness","play","minus","plus","home","settings","menu",
    "chip","gamepad","grid","document","pins","scope","console","screen","info","colors",
    "folder","save","search","card","gallery","clock","pulse","usb","wifi","bluetooth","battery",
    "sound","gesture","ok","cancel","back","star","layers","warning","up","down","in","out",
    "toolbox","music","pause","previous","next","particles","font"
};

void artwork_free(struct artwork *art)
{
    for(int i=0;i<ICON_COUNT;i++) free(art->icons[i].rgba);
    free(art->wall);
    *art=(struct artwork){0};
}

static bool read_icon(struct icon_image *dst,const void *data,size_t n,bool font)
{
    png_image img={.version=PNG_IMAGE_VERSION};
    bool ok=png_image_begin_read_from_memory(&img,data,n) && img.width==img.height &&
            (font ? img.width==480 : img.width>=16 && img.width<=256);
    if(ok) {
        img.format=PNG_FORMAT_RGBA;
        dst->size=img.width;
        dst->rgba=malloc(PNG_IMAGE_SIZE(img));
        ok=dst->rgba && png_image_finish_read(&img,NULL,dst->rgba,0,NULL);
    }
    png_image_free(&img);
    return ok;
}

/* Never extract entries. Bound both the ZIP and its decoded assets, reject
 * links, duplicate entries and any paths outside the fixed package layout. */
bool pack_read(int dir,const char *name,struct theme *out,struct artwork *art)
{
    if(dir<0 || !name[0] || name[0]=='.' || strpbrk(name,"/\\")) return false;
    int fd=openat(dir,name,O_RDONLY|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
    if(fd<0) return false;
    struct stat st;
    struct archive *zip=archive_read_new();
    bool ok=zip && !fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_size>0 &&
            st.st_size<=24*1024*1024 && archive_read_support_format_zip(zip)==ARCHIVE_OK &&
            archive_read_open_fd(zip,fd,16384)==ARCHIVE_OK;
    bool manifest=false, seen[ICON_COUNT]={0};
    char wall[32]={0};
    size_t total=0;
    int ret=ARCHIVE_FATAL, entries=0;
    struct archive_entry *e;
    while(ok && (ret=archive_read_next_header(zip,&e))==ARCHIVE_OK) {
        const char *path=archive_entry_pathname(e);
        if(++entries>ICON_COUNT+3 || !path || archive_entry_hardlink(e) || archive_entry_symlink(e))
            break;
        if(archive_entry_filetype(e)==AE_IFDIR && !strcmp(path,"icons/")) continue;
        if(archive_entry_filetype(e)!=AE_IFREG || archive_entry_is_encrypted(e)) break;
        bool ini=!strcmp(path,"theme.ini");
        bool image=!strcmp(path,"wallpaper.png") || !strcmp(path,"wallpaper.jpg");
        int id=-1;
        if(!ini && !image) {
            for(int i=0;i<ICON_COUNT;i++) {
                char target[48];
                snprintf(target,sizeof target,"icons/%s.png",icon_names[i]);
                if(!strcmp(path,target)) { id=i; break; }
            }
            if(id<0 || seen[id]) break;
            seen[id]=true;
        }
        if((ini && manifest) || (image && *wall)) break;
        if(image) strcpy(wall,path);
        int64_t n=archive_entry_size(e);
        if(n<=0 || n>(ini ? 8192 : image ? 16*1024*1024 : 512*1024) ||
           (total+=n)>24*1024*1024) break;
        if(!ini && !art) continue;
        g_autofree unsigned char *bytes=g_try_malloc(n);
        unsigned char extra;
        if(!bytes || archive_read_data(zip,bytes,n)!=n || archive_read_data(zip,&extra,1)!=0) break;
        if(ini) ok=manifest=theme_parse(out,(char *)bytes,n);
        else if(image) ok=(art->wall=decode_wall(bytes,n))!=NULL;
        else ok=read_icon(&art->icons[id],bytes,n,id==FONT_SHEET);
    }
    ok=ok && ret==ARCHIVE_EOF && manifest && !strcmp(wall,out->wallpaper);
    if(ok && out->atlas) ok=seen[FONT_SHEET];
    if(ok && out->animation.count)
        ok=seen[PARTICLES] && (!art || art->icons[PARTICLES].size%out->animation.grid==0);
    archive_read_free(zip);
    close(fd);
    if(!ok && art) artwork_free(art);
    return ok;
}

static bool put(struct archive *a,const char *path,const void *data,size_t n)
{
    struct archive_entry *e=archive_entry_new();
    if(!e) return false;
    archive_entry_set_pathname(e,path);
    archive_entry_set_filetype(e,AE_IFREG);
    archive_entry_set_perm(e,0644);
    archive_entry_set_size(e,n);
    bool ok=archive_write_header(a,e)==ARCHIVE_OK && archive_write_data(a,data,n)==(ssize_t)n;
    archive_entry_free(e);
    return ok;
}

static bool put_png(struct archive *a,const char *path,unsigned w,unsigned h,
                    int format,const void *data)
{
    png_image img={.version=PNG_IMAGE_VERSION,.width=w,.height=h,.format=format};
    png_alloc_size_t n=0;
    if(!png_image_write_to_memory(&img,NULL,&n,0,data,0,NULL)) return false;
    g_autofree void *buf=g_try_malloc(n);
    return buf && png_image_write_to_memory(&img,buf,&n,0,data,0,NULL) && put(a,path,buf,n);
}

bool pack_write(int fd,const struct theme *theme,const struct artwork *art,const uint16_t *wall)
{
    struct theme copy=*theme;
    strcpy(copy.wallpaper,wall ? "wallpaper.png" : "");
    g_autofree char *manifest=theme_encode(&copy);
    struct archive *a=archive_write_new();
    if(!a) return false;
    bool ok=archive_write_set_format_zip(a)==ARCHIVE_OK && archive_write_open_fd(a,fd)==ARCHIVE_OK &&
            put(a,"theme.ini",manifest,strlen(manifest));
    for(int i=0;ok && i<ICON_COUNT;i++) {
        const struct icon_image *img=&art->icons[i];
        if(!img->rgba) continue;
        char path[48];
        snprintf(path,sizeof path,"icons/%s.png",icon_names[i]);
        ok=put_png(a,path,img->size,img->size,PNG_FORMAT_RGBA,img->rgba);
    }
    if(ok && wall) {
        g_autofree unsigned char *rgb=g_try_malloc(WALL_W*WALL_H*3);
        if(!rgb) ok=false;
        else {
            for(int i=0;i<WALL_W*WALL_H;i++) {
                rgb[3*i]=(wall[i]>>11)*255/31;
                rgb[3*i+1]=((wall[i]>>5)&63)*255/63;
                rgb[3*i+2]=(wall[i]&31)*255/31;
            }
            ok=put_png(a,copy.wallpaper,WALL_W,WALL_H,PNG_FORMAT_RGB,rgb);
        }
    }
    if(archive_write_close(a)!=ARCHIVE_OK) ok=false;
    archive_write_free(a);
    return ok;
}
