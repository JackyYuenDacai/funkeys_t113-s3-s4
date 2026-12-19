/* Replace only the hardware adapter for ARM smoke tests. */
#include "panel.h"
#include <stdio.h>
#include <stdlib.h>
#include <poll.h>
#include <string.h>
#include <time.h>

bool panel_init(void) { return true; }

static uint16_t frame[HEIGHT][WIDTH];
void panel_show(uint16_t pixels[HEIGHT][WIDTH]) { memcpy(frame, pixels, sizeof(frame)); }

bool panel_next(int timeout, struct action_event *event)
{
    static int64_t next;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    int64_t ms = (int64_t)t.tv_sec * 1000 + t.tv_nsec/1000000;
    if (!next) next = ms+400;
    if (ms < next) {
        if (timeout < 0 || timeout > next-ms) timeout = next-ms;
        poll(NULL, 0, timeout);
        return false;
    }
    next = ms + 100;
    char op[64];
    if (scanf("%63s", op) != 1) exit(1);
    *event = (struct action_event){0};
    if (!strcmp(op,"chinese")) {
        /* Compare the same character in Traditional and Simplified Chinese.
         * Two identical missing-glyph boxes must fail this test. */
        int first = 0, second = 0, different = 0;
        for (int y = BAR; y < BAR + 48; ++y)
            for (int x = 0; x < 40; ++x) {
                first += frame[y][x] != 0xffff;
                second += frame[y+48][x] != 0xffff;
                different += frame[y][x] != frame[y+48][x];
            }
        fprintf(stderr, "Chinese glyph ink %d %d, difference %d\n", first, second, different);
        if (first < 100 || second < 100 || different < 100) exit(4);
        return false;
    }
    if (!strcmp(op,"page")) {
        /* Pale green body CSS and blue NetSurf PNG on the local test page. */
        if (frame[120][400] != 0xdffc || frame[330][100] == frame[120][400]) {
            fprintf(stderr,"Unexpected page colors %04x %04x\n",frame[120][400],frame[330][100]);
            exit(2);
        }
        return false;
    }
    if (!strcmp(op,"edited")) {
        /* Typed text extends beyond the original value in the first field. */
        int ink = 0;
        for (int y = 97; y < 115; ++y)
            for (int x = 85; x < 94; ++x)
                if (frame[y][x] != 0xffff) ++ink;
        if (ink < 5) exit(3);
        return false;
    }
    if (!strcmp(op,"expect")) {
        int want;
        if (scanf("%d",&want) != 1) exit(1);
        bool shown = frame[KEY_TOP+4][4] == 0x2229 && frame[HEIGHT-6][WIDTH-6] == 0x77b7;
        fprintf(stderr,"keyboard %d, expected %d\n", shown, want);
        if (shown != want) exit(2);
        return false;
    }
    if (!strcmp(op,"quit")) { event->action = QUIT_KEY; return true; }
    if (scanf("%d%d",&event->x,&event->y) != 2) exit(1);
    if (!strcmp(op,"tap")) event->action = TAP;
    else if (!strcmp(op,"keyboard")) event->action = KEYBOARD;
    else if (!strcmp(op,"type")) event->action = TYPE;
    else if (!strcmp(op,"scroll")) event->action = SCROLL;
    else exit(1);
    return true;
}
