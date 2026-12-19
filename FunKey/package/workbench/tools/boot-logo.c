/* Generate the 480x320 bottom-up RGB565 pixel payload used by T113 U-Boot.
 * Keep the FAT, BMP headers, padding and magic.bin outside this payload. */
#include <stdint.h>
#include <stdio.h>
#include "../src/brand.h"

static unsigned char pixels[320][480][2];
static void fill(int x, int y, int w, int h, unsigned rgb)
{
    unsigned c = ((rgb>>8)&0xf800) | ((rgb>>5)&0x7e0) | ((rgb>>3)&31);
    for (int j=y;j<y+h;j++)
        for (int i=x;i<x+w;i++) {
            pixels[319-j][i][0] = c & 255;
            pixels[319-j][i][1] = c >> 8;
        }
}

int main(void)
{
    brand_mark(fill,240,160,4,0x08162d,0xf1f9ff,0x52f6ce,0x146d80,0xff7868);
    return fwrite(pixels,1,sizeof(pixels),stdout) == sizeof(pixels) ? 0 : 1;
}
