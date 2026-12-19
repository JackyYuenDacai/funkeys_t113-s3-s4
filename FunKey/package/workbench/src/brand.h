#ifndef T113BOY_BRAND_H
#define T113BOY_BRAND_H

/* A pixel grid shared by the host boot-resource generator and LVGL.
 * Coordinates are relative to the centre, in a 96 by 72 cell canvas. */
typedef void (*brand_rect)(int x, int y, int w, int h, unsigned color);

static void brand_mark(brand_rect draw, int cx, int cy, int scale,
                       unsigned ink, unsigned paper, unsigned accent,
                       unsigned shade, unsigned button)
{
#define R(x,y,w,h,c) draw(cx+(x)*scale,cy+(y)*scale,(w)*scale,(h)*scale,c)
    /* Pocket console, with a two-step bevel and an inset face. */
    R(-12,-30,24,39,shade);
    R(-15,-27,30,33,shade);
    R(-14,-29,28,37,shade);
    R(-12,-32,24,38,accent);
    R(-14,-31,28,36,accent);
    R(-15,-29,30,32,accent);
    R(-12,-32,24,1,paper);
    R(-14,-31,6,1,paper);
    R(-15,-29,1,21,paper);
    R(-12,-29,24,21,ink);
    R(-11,-28,22,19,ink);
    R(-10,-27,18,1,shade);
    R(-10,-26,1,6,shade);
    R(-6,-22,3,6,paper);
    R(3,-22,3,6,paper);
    R(-2,-15,4,1,accent);
    R(-3,-16,1,1,accent);
    R(2,-16,1,1,accent);
    R(-12,-3,9,3,ink);
    R(-9,-6,3,9,ink);
    R(4,-1,4,4,ink);
    R(9,-5,4,4,ink);
    R(4,-2,4,4,button);
    R(9,-6,4,4,button);
    R(5,-2,2,1,paper);
    R(10,-6,2,1,paper);
    R(-2,3,4,1,shade);

    /* Stars and motion lines. */
    for (int side=-1;side<=1;side+=2) {
        int x=side*24, y=side>0 ? -27 : -21;
        R(x-3,y,7,1,paper);
        R(x,y-3,1,7,paper);
        R(x-1,y-1,3,3,paper);
        R(side*33,-16,2,2,accent);
        R(side*27,-4,1,1,button);
        R(side*25-6,-10,12,1,shade);
        R(side*25-3,-13,6,1,shade);
    }
    /* Custom slanted T113Boy wordmark. */
    static const unsigned char letters[7][9] = {
        {31,31,4,4,4,4,4}, {4,12,28,4,4,4,31}, {4,12,28,4,4,4,31},
        {30,3,3,14,3,3,30}, {30,27,27,30,27,27,30},
        {0,0,14,27,27,27,14}, {0,0,27,27,27,15,3,3,30}
    };
    for (int layer=1;layer>=0;--layer)
        for (int i=0;i<7;i++)
            for (int y=0;y<9;y++)
                for (int x=0;x<5;x++)
                    if (letters[i][y] & (16>>x))
                        R(-42+i*12+x*2+(8-y)/3,14+y*2+layer*2,2,2,
                          layer ? shade : i<4 ? paper : accent);
#undef R
}
#endif
