/* cc -std=c11 -Wall -Werror tests/geometry.c -o /tmp/de-geometry && /tmp/de-geometry */
#include <assert.h>
#include <math.h>
#define SCREEN_WIDTH 1080
#define SCREEN_HEIGHT 1240
#include "../t113_geometry.h"

static void check(unsigned w, unsigned h, unsigned ax, unsigned ay)
{
    struct t113_view v;
    assert(t113_viewport(w,h,ax,ay,&v));
    assert(v.w <= SCREEN_WIDTH && v.h <= SCREEN_HEIGHT);
    assert(v.w >= w && v.h >= h && !(v.w % 2) && !(v.h % 2));
    assert(v.w - w - 2*v.x <= 1 && v.h - h - 2*v.y <= 1);
    double ratio = (double)SCREEN_WIDTH * w * v.h / (SCREEN_HEIGHT * h * v.w);
    assert(fabs(ratio * ay / ax - 1.0) < 0.006);
}
int main(void)
{
    struct t113_view v;
    check(304,224,304,224);
    check(256,240,256,240);
    check(240,160,240,160);
    check(160,144,160,144);
    check(384,224,10,7);
    check(512,240,4,3);
    check(256,224,8,7);
    check(224,320,224,320);
    assert(!t113_viewport(0,240,4,3,&v));
    assert(!t113_viewport(4096,2160,16,9,&v));
    assert(!t113_viewport(320,240,4,0,&v));
    assert(!t113_viewport(1024,1200,16,9,&v));
}
