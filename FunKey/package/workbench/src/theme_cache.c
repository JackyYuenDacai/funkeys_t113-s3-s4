/* Two replaceable files for the active package and optional user wallpaper.
 * Do not hold a mapping or an open file when the PC takes ownership of /mnt. */
#include "theme_cache.h"
#include "appearance.h"
#include "games.h"
#include <fcntl.h>
#include <glib.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

struct header {
    char magic[8];
    struct theme_source source;
    uint32_t manifest, wall, icons[ICON_COUNT], crc, wall_crc;
};

bool theme_source_stat(struct theme_source *key,const char *dir,const char *name)
{
    if(!*name || strlen(name)>=sizeof key->name || strpbrk(name,"/\\")) return false;
    int fd=open(dir,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if(fd<0) return false;
    struct stat s;
    bool ok=!fstatat(fd,name,&s,AT_SYMLINK_NOFOLLOW) && S_ISREG(s.st_mode);
    close(fd);
    if(!ok) return false;
    *key=(struct theme_source){.bytes=s.st_size,.modified=s.st_mtim.tv_sec,.nsec=s.st_mtim.tv_nsec};
    strcpy(key->name,name);
    return true;
}

static const char *cache_name(bool package)
{
    return package ? "theme-cache-v1" : "wall-cache-v1";
}

static size_t payload_size(const struct header *h)
{
    if(h->manifest>8192 || h->wall>1) return 0;
    size_t n=sizeof(*h)+h->manifest;
    for(int i=0;i<ICON_COUNT;i++) {
        unsigned s=h->icons[i];
        if(s && (i==FONT_SHEET ? s!=480 : s<16 || s>256)) return 0;
        n+=s*s*4;
    }
    return n;
}

bool theme_cache_save(const struct theme_source *key,const struct theme *style,
                      const struct artwork *art)
{
    g_autofree char *config=style ? theme_encode(style) : NULL;
    struct header h={.magic="T113UI3",.source=*key,.manifest=config ? strlen(config):0,
                     .wall=art->wall!=NULL};
    for(int i=0;i<ICON_COUNT;i++) h.icons[i]=art->icons[i].size;
    size_t end=payload_size(&h),wall=h.wall*WALL_W*WALL_H*2;
    if(!end) return false;
    g_autofree unsigned char *buf=g_try_malloc(end+wall);
    if(!buf) return false;
    unsigned char *p=buf+sizeof h;
    if(config) {
        memcpy(p,config,h.manifest);
        p+=h.manifest;
    }
    for(int i=0;i<ICON_COUNT;i++) if(h.icons[i]) {
        size_t n=h.icons[i]*h.icons[i]*4;
        memcpy(p,art->icons[i].rgba,n);
        p+=n;
    }
    if(wall) memcpy(p,art->wall,wall);
    h.crc=crc32(0,buf+sizeof h,end-sizeof h);
    h.wall_crc=crc32(0,p,wall);
    memcpy(buf,&h,sizeof h);
    return wb_settings_write(cache_name(style!=NULL),buf,end+wall)==0;
}

static bool read_exact(int fd,void *buf,size_t size)
{
    size_t pos=0;
    while(pos<size) {
        ssize_t n=read(fd,(char *)buf+pos,size-pos);
        if(n<=0) return false;
        pos+=n;
    }
    return true;
}

bool theme_cache_load(const struct theme_source *key,struct theme *style,
                      struct artwork *art)
{
    const char *dir=wb_library_directory();
    if(!dir) return false;
    g_autofree char *path=g_build_filename(dir,cache_name(style!=NULL),NULL);
    int fd=open(path,O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
    if(fd<0) return false;
    struct header h;
    struct stat st;
    bool ok=!fstat(fd,&st) && S_ISREG(st.st_mode) && read_exact(fd,&h,sizeof h) &&
        !memcmp(h.magic,"T113UI3",8) && !memcmp(h.source.name,key->name,sizeof key->name) &&
        h.source.bytes==key->bytes && h.source.modified==key->modified && h.source.nsec==key->nsec;
    size_t end=ok ? payload_size(&h) : 0;
    size_t wall=end ? h.wall*WALL_W*WALL_H*2 : 0;
    ok=end && st.st_size==(off_t)(end+wall) && (style ? h.manifest!=0 : (!h.manifest && wall && end==sizeof h));
    uint32_t crc=0;
    if(ok && style) {
        char data[8192];
        ok=read_exact(fd,data,h.manifest) && theme_parse(style,data,h.manifest) &&
           !!*style->wallpaper==!!h.wall;
        if(ok && style->atlas) ok=h.icons[FONT_SHEET]==480;
        if(ok && style->animation.count)
            ok=h.icons[PARTICLES] && h.icons[PARTICLES]%style->animation.grid==0;
        if(ok) crc=crc32(crc,(const unsigned char *)data,h.manifest);
    }
    for(int i=0;ok && i<ICON_COUNT;i++) if(h.icons[i]) {
        size_t n=h.icons[i]*h.icons[i]*4;
        struct icon_image *img=&art->icons[i];
        img->size=h.icons[i];
        img->rgba=malloc(n);
        ok=img->rgba && read_exact(fd,img->rgba,n);
        if(ok) crc=crc32(crc,img->rgba,n);
    }
    if(ok) ok=crc==h.crc;
    if(ok && wall) {
        art->wall=malloc(wall);
        ok=art->wall && read_exact(fd,art->wall,wall) &&
           crc32(0,(const unsigned char *)art->wall,wall)==h.wall_crc;
    }
    close(fd);
    if(!ok) artwork_free(art);
    return ok;
}
