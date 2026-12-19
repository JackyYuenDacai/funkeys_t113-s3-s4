/* Read the currently scanned RGB565 page, including a native game crop.
 * Never pan the display or touch the emulation process. */
#include "t113_crop.h"
#include <fcntl.h>
#include <png.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static bool save_png(const unsigned char *rgb)
{
    struct stat root,sd;
    if (stat("/",&root) || stat("/mnt",&sd) || root.st_dev==sd.st_dev) return false;
    int dir=open("/mnt/Gallery",O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW|O_RDONLY);
    if (dir<0) return false;
    char stamp[32],name[64];
    time_t now=time(NULL);
    strftime(stamp,sizeof stamp,"%Y%m%d-%H%M%S",localtime(&now));
    int file=-1;
    for(int i=0;i<100 && file<0;i++) {
        snprintf(name,sizeof name,"T113Boy-%s-%02d.png",stamp,i);
        file=openat(dir,name,O_WRONLY|O_CLOEXEC|O_CREAT|O_EXCL|O_NOFOLLOW,0644);
    }
    bool ok=false;
    if(file>=0) {
        FILE *f=fdopen(file,"wb");
        if(f) {
            png_image image={.version=PNG_IMAGE_VERSION,.width=1080,.height=1240,.format=PNG_FORMAT_RGB};
            ok=png_image_write_to_stdio(&image,f,0,rgb,0,NULL);
            if(fclose(f)) ok=false;
        } else close(file);
        if(!ok) unlinkat(dir,name,0);
    }
    close(dir);
    return ok;
}

bool screenshot(void)
{
    int fd=open("/dev/fb0",O_RDONLY|O_CLOEXEC);
    struct fb_fix_screeninfo f;
    struct fb_var_screeninfo v,crop;
    if(fd<0) return false;
    bool ok=!ioctl(fd,FBIOGET_FSCREENINFO,&f) && !ioctl(fd,FBIOGET_VSCREENINFO,&v) &&
            v.xres==1080 && v.yres==1240 && !v.xoffset && v.bits_per_pixel==16 &&
            v.red.offset==11 && v.green.offset==5 && !v.blue.offset &&
            f.line_length==2160 && ((uint64_t)v.yoffset+1240)*2160<=f.smem_len;
    void *base=ok ? mmap(NULL,f.smem_len,PROT_READ,MAP_SHARED,fd,0) : MAP_FAILED;
    close(fd);
    if(base==MAP_FAILED) return false;
    if(!t113_read_crop(&v,&crop)) crop=v;
    const uint16_t *src=(const uint16_t *)base+v.yoffset*1080;
    unsigned char *rgb=malloc(1080*1240*3);
    if(rgb) {
        unsigned char *dst=rgb;
        for(unsigned y=0;y<1240;y++) {
            const uint16_t *line=src+(y*crop.yres/1240)*1080;
            for(unsigned x=0;x<1080;x++) {
                unsigned p=line[x*crop.xres/1080];
                *dst++=(p>>11)*255/31;
                *dst++=((p>>5)&63)*255/63;
                *dst++=(p&31)*255/31;
            }
        }
    }
    munmap(base,f.smem_len);
    ok=rgb && save_png(rgb);
    free(rgb);
    return ok;
}
