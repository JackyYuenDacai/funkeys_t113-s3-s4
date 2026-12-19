#include <stddef.h>
#undef NDEBUG
#include <assert.h>
#include "gesture.h"

int main(void)
{
    struct trace t = {0};
    struct point a[] = {{2,250,500},{6,750,500},{9,500,450}};
    struct point b[] = {{2,250,300},{6,750,300},{9,500,250}};
    struct point c[] = {{2,400,500},{6,600,500}};
    assert(gesture_frame(&t, a, 1, 0) == NONE);
    assert(gesture_frame(&t, a, 2, 30) == NONE);
    assert(gesture_frame(&t, a, 3, 60) == NONE);
    assert(gesture_frame(&t, b, 3, 400) == NONE);
    assert(gesture_frame(&t, b, 2, 410) == NONE);
    assert(gesture_frame(&t, b, 1, 420) == NONE);
    assert(gesture_frame(&t, NULL, 0, 430) == SWIPE_UP);
    assert(gesture_frame(&t, NULL, 0, 450) == NONE);
    gesture_frame(&t,b,3,0);
    gesture_frame(&t,a,3,200);
    assert(gesture_frame(&t,NULL,0,250) == SWIPE_DOWN);
    gesture_frame(&t,a,2,0);
    gesture_frame(&t,c,2,200);
    assert(gesture_frame(&t,NULL,0,250) == PINCH_IN);
    gesture_frame(&t,c,2,0);
    gesture_frame(&t,a,2,200);
    assert(gesture_frame(&t,NULL,0,250) == PINCH_OUT);
    gesture_frame(&t,a,2,0);
    gesture_frame(&t,b,2,200);
    assert(gesture_frame(&t,NULL,0,250) == TWO_UP);
    for (int n=2;n<=3;n++) {
        struct point right[]={{2,450,500},{6,950,500},{9,700,450}};
        gesture_frame(&t,a,n,0);
        gesture_frame(&t,right,n,200);
        assert(gesture_frame(&t,NULL,0,270)==(n==2?TWO_RIGHT:THREE_RIGHT));
        gesture_frame(&t,right,n,0);
        gesture_frame(&t,a,n,200);
        assert(gesture_frame(&t,NULL,0,270)==(n==2?TWO_LEFT:THREE_LEFT));
        gesture_frame(&t,a,n,0);
        assert(gesture_frame(&t,NULL,0,100)==(n==2?TWO_TAP:THREE_TAP));
        gesture_frame(&t,a,n,0);
        assert(gesture_frame(&t,NULL,0,800)==(n==2?TWO_HOLD:THREE_HOLD));
        gesture_frame(&t,a,n,0);
        assert(gesture_frame(&t,NULL,0,500)==NONE);
    }
    for (int i = 0; i < 5; ++i) {
        gesture_frame(&t,a,3,0);
        gesture_frame(&t,b,3,200);
        if (i == 0) gesture_frame(&t,a,4,230);
        if (i == 1) t.cancelled = true;
        if (i == 2) gesture_frame(&t,a,3,250);
        if (i == 3) { b[1].id++; gesture_frame(&t,b,3,230); b[1].id--; }
        assert(gesture_frame(&t,NULL,0,i == 4 ? 2100 : 300) == NONE);
    }
}
