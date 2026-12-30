#include "preferences.h"
#include "appearance.h"
#include "wb.h"
#include "games.h"
#include "render.h"
#include "utilities.h"
#include "connections.h"
#include "lvgl.h"
#include "wb_can.h"
#include "wb_serial.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Exercise the real controller, debug setup and LVGL renderer. Only device
 * services are stubbed. No window, filesystem or hardware needed. */
static unsigned pixels, passes, scans, reads, frame;
static enum page inspected;
static int restarts, shutdowns;
static bool accept_power;
const char *wb_request_power(bool restart)
{
    if (restart) ++restarts;
    else ++shutdowns;
    return accept_power ? NULL : "USB storage shared";
}
static lv_color_t strip[1080 * 32];

static void check_chart_pixels(const lv_area_t *a, const lv_color_t *p);

#ifdef __linux__
#include <linux/fb.h>
#include <sys/ioctl.h>
static unsigned scanout, pan_count, fail_count;
static bool ignore_pan;

static int test_ioctl(int fd, unsigned long req, struct fb_var_screeninfo *v)
{
    assert(fd == 42);
    if (req == FBIOGET_VSCREENINFO) {
        *v = (struct fb_var_screeninfo){.yoffset=scanout};
        return 0;
    }
    assert(req == FBIOPAN_DISPLAY && !v->xoffset && !v->yoffset);
    if (++pan_count <= fail_count) return -1;
    if (!ignore_pan) scanout = v->yoffset;
    return 0;
}
#define ioctl test_ioctl
#include "present.h"
#undef ioctl
static struct presentation pages;
static lv_color_t canvas[1240][1080], panel[2][1240][1084];
static int front;

static void page_flush(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *p)
{
    assert(p == canvas[0] && lv_area_get_size(area) == 1080 * 1240);
    const lv_area_t *clip = drv->draw_ctx->clip_area;
    assert(clip && clip->x1 >= 0 && clip->y1 >= 0 && clip->x2 < 1080 && clip->y2 < 1240);
    pixels += lv_area_get_size(clip);
    damage_add(&pages.dirty, clip);
    if (lv_disp_flush_is_last(drv)) {
        check_chart_pixels(area, p);
        struct damage copy;
        present_damage(&pages, &copy);
        front ^= 1;
        damage_copy((uint8_t *)panel[front], sizeof panel[0][0], p, &copy);
        for (int i = 0; i < 1240; ++i) {
            assert(!memcmp(panel[front][i], canvas[i], sizeof canvas[i]));
            assert(panel[front][i][1080].full == 0xaaaa);
        }
        passes++;
    }
    lv_disp_flush_ready(drv);
}

static void test_pages(void)
{
    struct fb_var_screeninfo v = {.xres=1080, .xres_virtual=1080, .yres=1240,
                                   .yres_virtual=2480, .yoffset=1240};
    struct fb_fix_screeninfo f = {.line_length=2168, .smem_len=sizeof panel, .ypanstep=1};
    assert(two_pages(&v, &f));
    /* Rendering has already fallen back to the visible second page. */
    present_begin(&pages, false);
    memset(panel, 0xaa, sizeof panel);
    scanout = v.yoffset;
    fail_count = 1;
    assert(present_handoff(42, &v, &f, (uint8_t *)panel, canvas[0]));
    assert(!scanout && pan_count == 2 && !pages.flip);
    for (int y = 0; y < 1240; ++y) {
        assert(!memcmp(panel[0][y], canvas[y], sizeof canvas[y]));
        assert(panel[0][y][1080].full == 0xaaaa && panel[1][y][0].full == 0xaaaa);
    }
    scanout = v.yoffset;
    pan_count = 0;
    fail_count = 2;
    assert(!present_handoff(42, &v, &f, (uint8_t *)panel, canvas[0]));
    assert(pan_count == 2 && scanout == v.yoffset);
    /* A driver reporting success without changing pages is also unsafe. */
    ignore_pan = true;
    assert(!present_handoff(42, &v, &f, (uint8_t *)panel, canvas[0]));
    ignore_pan = false;
    v.yoffset = 0;
    assert(present_handoff(42, &v, &f, (uint8_t *)panel, canvas[0]));
    assert(!scanout && pan_count == 5);
    assert(present_handoff(42, &v, &f, (uint8_t *)panel, canvas[0]) && pan_count == 5);
    v.yoffset = 1240;
    f.smem_len--;
    assert(!two_pages(&v, &f));
    assert(present_handoff(42, &v, &f, (uint8_t *)panel, canvas[0]) && pan_count == 5);
    f.smem_len++;
    v.yoffset=1;
    assert(!two_pages(&v, &f));
    v.yoffset=0;
    v.yres_virtual=1240;
    assert(!two_pages(&v, &f));
    memset(panel, 0xaa, sizeof panel);
    present_begin(&pages, true);
}
#endif

/* Compare incremental graph updates with a fresh full-screen draw. */
static lv_color_t chart_pixels[660][968];
static bool track_chart, compare_chart;

static void check_chart_pixels(const lv_area_t *a, const lv_color_t *p)
{
    if (track_chart) {
        /* Exclude the rounded corners over the animated wallpaper. */
        lv_area_t panel = {56, 274, 1023, 933}, area;
        if (_lv_area_intersect(&area, a, &panel)) {
            size_t bytes = lv_area_get_width(&area) * sizeof(*p);
            for (int y = area.y1; y <= area.y2; ++y) {
                const lv_color_t *src = p + (y - a->y1) * lv_area_get_width(a) + area.x1 - a->x1;
                lv_color_t *dst = &chart_pixels[y-panel.y1][area.x1-panel.x1];
                if (!compare_chart) memcpy(dst, src, bytes);
                else if (memcmp(dst, src, bytes)) {
                    int x = 0;
                    while (src[x].full == dst[x].full) ++x;
                    fprintf(stderr, "Chart mismatch at %d,%d  incremental %04x full %04x\n",
                            area.x1+x, y, dst[x].full, src[x].full);
                    assert(0);
                }
            }
        }
    }
}

static void flush(lv_disp_drv_t *drv, const lv_area_t *a, lv_color_t *p)
{
    assert(a->x1 >= 0 && a->x2 < 1080 && a->y1 >= 0 && a->y2 < 1240);
    int count = lv_area_get_size(a);
    assert(count > 0 && count <= 1080 * 32);
    pixels += count;
    passes++;
    check_chart_pixels(a, p);
    for (int i = 0; i < count; i++) {
        if (wb_sleeping()) assert(!p[i].full);
        frame = frame * 33u + p[i].full;
    }
    lv_disp_flush_ready(drv);
}

static void check_chart(void)
{
    struct view v = {.title = "Signals", .selected = -1,
                     .chart = {.visible = true, .name = "Temperature", .unit = "C",
                               .gauge_min = -40, .gauge_max = 125}};
    track_chart = true;
    for (int gauge = 0; gauge <= 1; ++gauge) {
        enum page page = gauge ? PAGE_DASHBOARD : PAGE_PLOTTER;
        v.chart.is_gauge = gauge;
        v.chart.count = 0;
        v.chart.paused = false;
        render_view(page, &v, 50);
        lv_refr_now(NULL);
        for (int step = 0; step < 4; ++step) {
            v.chart.count = step ? CHART_SAMPLES : 1;
            for (unsigned i = 0; i < v.chart.count; ++i)
                v.chart.samples[i] = (int)((i * 13 + step * 5) % 150) - 30;
            v.chart.paused = step == 3;
            pixels = 0;
            render_view(page, &v, 50);
            lv_refr_now(NULL);
            assert(pixels && pixels < 1080 * 680);
            compare_chart = true;
            lv_obj_invalidate(lv_scr_act());
            lv_refr_now(NULL);
            compare_chart = false;
        }
    }
    track_chart = false;
}

int wb_can_list(struct wb_can_link *links, size_t cap)
{
    (void)links; (void)cap;
    scans++;
    return 0;
}
int wb_serial_list(struct wb_serial_port *p, size_t cap)
{
    assert(cap >= 1);
    *p = (struct wb_serial_port){"ttyS0", "Console", false};
    scans++;
    return 1;
}
int wb_can_start(const struct wb_can_link *link, unsigned b) { (void)link; (void)b; assert(0); return -1; }
int wb_can_open(const struct wb_can_link *link) { (void)link; assert(0); return -1; }
int wb_can_filter(int fd, int id) { (void)fd; (void)id; assert(0); return -1; }
int wb_can_read(int fd, struct wb_can_frame *f) { (void)fd; (void)f; assert(0); return -1; }
int wb_serial_open(const char *name, unsigned b) { (void)name; (void)b; assert(0); return -1; }
int wb_serial_open_config(const char *name, unsigned b, char parity, unsigned stop_bits)
{
    (void)parity; (void)stop_bits;
    return wb_serial_open(name, b);
}
int wb_serial_read(void *p, size_t n) { (void)p; (void)n; assert(0); return -1; }
int wb_serial_write(const void *p, size_t n) { (void)p; (void)n; assert(0); return -1; }
void wb_serial_close(void) { assert(0); }
const char *wb_serial_error(void) { return "Unavailable"; }
static int mock_controller = -1;
int controller_battery(void) { return mock_controller; }
const char *wb_library_directory(void) { return NULL; }
int wb_play(const struct wb_emulator *emu, const char *rom, char *err, size_t n)
{
    (void)emu; (void)rom; (void)err; (void)n;
    assert(0);
    return -1;
}
int wb_save_log(const char *prefix, const char *p, size_t n)
{
    (void)prefix; (void)p; (void)n;
    assert(0);
    return -1;
}
int wb_logs(char lines[][WB_COLS], int cap)
{
    assert(cap > 0);
    strcpy(lines[0], "capture.txt");
    return 1;
}
int wb_read_log(const char *name, char lines[][WB_COLS], int cap)
{
    assert(!strcmp(name, "capture.txt") && cap > 0);
    strcpy(lines[0], "CAN capture");
    reads++;
    return 1;
}
int wb_inspect(enum page page, char lines[][WB_COLS], int cap)
{
    inspected = page;
    for (int i = 0; i < cap; i++) snprintf(lines[i], WB_COLS, "Test line %d", i);
    return cap;
}

static void press(enum key key)
{
    wb_key(key);
    lv_tick_inc(30);
    wb_tick();
    lv_refr_now(NULL);
}

static void bluetooth_keypad(void)
{
    wb_tap(150, 500); /* Settings -> Bluetooth */
    wb_tick();
    wb_tap(220, 320+2*121); /* Scan */
    wb_tick();
    wb_tap(220, 320+4*121); /* Legacy PIN speaker */
    wb_tap(220, 320);       /* Pair and connect */
    wb_tick();
    lv_refr_now(NULL);
    assert(connection_prompt().kind == PAIR_PIN);
    wb_tap(365, 365); /* gap between the first two buttons */
    wb_tap(190, 365+4*148); /* ABC */
    struct view letters = {0};
    connections_view(&letters);
    assert(letters.keyboard && !letters.number_pad);
    wb_tap(730, 365+4*148); /* 123 on the eight-column keyboard */
    wb_tap(530, 365+3*148); /* 0 */
    wb_tap(530, 365+3*148); /* 0 */
    wb_tap(190, 365+148);   /* 4 */
    wb_tap(530, 365);       /* 2 */
    wb_tap(870, 365+3*148); /* Pair */
    wb_tick();
    lv_refr_now(NULL);
    struct view list = {0};
    connections_view(&list);
    assert(!list.keyboard && !strcmp(list.cards[4].tag, "Connected"));
    press(WB_B);
}

static bool simulated_power(enum service service, enum operation op, bool enable)
{
    struct connections status;
    connection_start(&(struct request){.service=service, .op=op, .enable=enable});
    assert(connection_poll(&status));
    return status.powered;
}

static void power_menu(void)
{
    wb_init();
    assert(simulated_power(WIFI, POWER, true));
    assert(!simulated_power(BLUETOOTH, POWER, false));
    wb_tap(380, 1182); /* Home footer */
    wb_tap(200, 490);
    pixels = 0;
    lv_refr_now(NULL);
    assert(wb_sleeping() && pixels == 1080 * 1240);
    assert(!simulated_power(WIFI, STATUS, false));
    assert(!simulated_power(BLUETOOTH, STATUS, false));
    pixels = 0;
    lv_tick_inc(6000);
    wb_tick();
    lv_refr_now(NULL);
    assert(!pixels);
    wb_tap(200, 490); /* Wake only, no click-through */
    assert(simulated_power(WIFI, STATUS, false));
    assert(!simulated_power(BLUETOOTH, STATUS, false));
    assert(!wb_sleeping());
    press(WB_A);
    assert(wb_sleeping());
    press(WB_A);
    assert(!wb_sleeping());
    press(WB_A);
    assert(wb_sleeping());
    wb_shortcut('I'); /* Onboard power wakes without confirming a power action. */
    assert(!wb_sleeping() && !restarts && !shutdowns);
    for (int i = 1; i <= 2; ++i) {
        wb_tap(192+i*348, 490);
        wb_tap(192+i*348, 490);
        press(WB_A); /* Cancel by default */
        assert(!restarts && !shutdowns);
    }
    press(WB_B);
    wb_system_menu();
    press(WB_UP); press(WB_A); /* System Menu -> Power */
    press(WB_DOWN); press(WB_A);
    press(WB_DOWN); press(WB_B); /* Cancel despite selection */
    assert(!restarts && !shutdowns);
    press(WB_A); press(WB_DOWN); press(WB_A);
    assert(restarts == 1 && !shutdowns && !wb_done());
    press(WB_B);
    wb_tap(820, 740); /* Settings */
    wb_tap(770, 1010);
    wb_tap(890, 490);
    accept_power = true;
    wb_tap(820, 925);
    wb_system_menu();
    press(WB_A);
    wb_tap(820, 925);
    assert(restarts == 1 && shutdowns == 1 && !wb_done());
    wb_shutdown();
}

static void test_game_menu(void)
{
    /* A classic front end gets only Resume and the two system controls. */
    wb_init();
    wb_game_menu(false, false, false, -1);
    assert(render_row_at(200,901)<0 && render_row_at(820,901)<0);
    wb_tap(200,901); /* Former native-menu shortcut. */
    wb_shortcut('H');
    assert(!wb_done() && render_row_at(840,612)<0);
    int initial = picture_level();
    press(WB_UP); press(WB_A); /* Last available button is brightness +. */
    assert(picture_level()>initial && !wb_done());
    press(WB_LEFT); press(WB_A);
    assert(picture_level()==initial);
    press(WB_DOWN); press(WB_A); /* Wrap to Resume. */
    assert(wb_done() && !wb_return_requested() && !wb_game_action());
    wb_shutdown();

    /* A standalone game may exit without Startup or a state/reset backend. */
    wb_init();
    wb_game_menu(false, true, false, -1);
    assert(render_row_at(320,445)<0 && render_row_at(540,620)<0);
    assert(render_row_at(200,901)==GAME_EXIT && render_row_at(840,901)==GAME_EXIT);
    press(WB_UP); press(WB_LEFT); press(WB_A);
    press(WB_A); /* Defaults to Cancel. */
    assert(!wb_done() && !wb_return_requested());
    press(WB_A); press(WB_RIGHT); press(WB_A);
    assert(wb_done() && wb_return_requested() && !wb_game_action());
    wb_shutdown();

    /* Save states, reset and exit are independent capabilities. */
    wb_init();
    wb_game_menu(true, false, false, 1);
    assert(render_row_at(820,445)==GAME_LOAD && render_row_at(200,1010)==GAME_EXIT);
    wb_tap(200,1010); wb_tap(200,1010);
    assert(!wb_done() && !wb_return_requested());
    wb_tap(840,612);
    assert(wb_done() && wb_return_requested() && !wb_game_action());
    wb_shutdown();
    wb_init();
    wb_game_menu(false, false, true, -1);
    assert(render_row_at(840,901)==GAME_RESTART);
    wb_shortcut('H'); /* Exit is unavailable, including via the gesture. */
    press(WB_UP); press(WB_RIGHT); press(WB_A);
    press(WB_RIGHT); press(WB_A);
    assert(wb_done() && wb_game_action()==30 && !wb_return_requested() && !restarts);
    wb_shutdown();

    wb_init();
    wb_game_menu(true, true, true, 0);
    assert(render_row_at(820,445)<0); /* Cannot load an empty slot. */
    wb_tap(820,445);
    assert(!wb_done() && !wb_game_action());
    int before = picture_level();
    wb_tap(950,750); wb_tap(100,750); /* Volume */
    wb_tap(950,870);
    assert(picture_level()>before);
    wb_tap(100,870);
    assert(picture_level()==before);
    press(WB_B);
    assert(wb_done() && !wb_game_action() && !wb_return_requested());
    wb_shutdown();

    for (int i=0; i<9; ++i) {
        wb_init();
        wb_game_menu(true, true, true, 0);
        wb_tap(80+i*115,620);
        assert(!wb_done() && !wb_game_action());
        wb_tap(220,445); /* Empty slot can be saved immediately. */
        assert(wb_done() && wb_game_action()==10+i);
        wb_shutdown();
    }

    wb_init();
    wb_game_menu(true, true, true, 1);
    press(WB_DOWN); press(WB_A); /* Overwrite */
    press(WB_A); /* Defaults to Cancel. */
    assert(!wb_done() && !wb_game_action());
    press(WB_A); press(WB_RIGHT); press(WB_A);
    assert(wb_done() && wb_game_action()==10);
    wb_shutdown();

    wb_init();
    wb_game_menu(true, true, true, 1 << 8);
    press(WB_DOWN); press(WB_DOWN); press(WB_LEFT); /* Wrap to slot 9. */
    press(WB_A);
    assert(render_row_at(820,445)==GAME_LOAD);
    wb_tap(820,445); wb_tap(820,445); /* No click-through to confirm. */
    assert(!wb_done() && !wb_game_action());
    press(WB_RIGHT); press(WB_B);
    assert(!wb_done() && !wb_game_action());
    press(WB_A); press(WB_RIGHT); press(WB_A);
    assert(wb_done() && wb_game_action()==28 && !wb_return_requested());
    wb_shutdown();

    wb_init();
    wb_game_menu(true, true, true, -1);
    assert(render_row_at(320,445)<0 && render_row_at(540,620)<0);
    press(WB_UP); press(WB_LEFT); press(WB_A); /* Restart */
    press(WB_A);
    assert(!wb_done() && !wb_game_action());
    press(WB_A); press(WB_RIGHT); press(WB_A);
    assert(wb_done() && wb_game_action()==30 && !wb_return_requested() && !restarts);
    wb_shutdown();

    for (int home=0; home<=1; ++home) {
        wb_init();
        wb_game_menu(home, true, true, 1);
        wb_shortcut('H');
        press(WB_A);
        assert(!wb_done() && !wb_return_requested());
        wb_tap(840,1010); wb_tap(840,1010);
        assert(!wb_done() && !wb_return_requested());
        wb_tap(840,612);
        assert(wb_done() && wb_return_requested() && !wb_game_action());
        wb_shutdown();
    }
}

int main(int argc, char **argv)
{
    lv_disp_drv_t drv;
    lv_disp_draw_buf_t buffer;
    lv_init();
    lv_disp_draw_buf_init(&buffer, strip, NULL, 1080 * 32);
    lv_disp_drv_init(&drv);
    drv.draw_buf = &buffer;
    drv.hor_res = 1080;
    drv.ver_res = 1240;
    drv.flush_cb = flush;
#ifdef __linux__
    if (argc == 2 && !strcmp(argv[1], "--pages")) {
        test_pages();
        lv_disp_draw_buf_init(&buffer, canvas, NULL, 1080 * 1240);
        drv.direct_mode = 1;
        drv.flush_cb = page_flush;
    }
#endif
    assert(lv_disp_drv_register(&drv));
    wb_enable_touch();
    wb_init();
    lv_refr_now(NULL);
    assert(pixels == 1080 * 1240 && (drv.direct_mode ? passes == 1 : passes >= 39 && frame));
    pixels = 0;
    wb_tick();
    lv_refr_now(NULL);
    assert(!pixels);
    /* A controller battery change only redraws the header. */
    for (int i = 0; i < 3; ++i) {
        mock_controller = (int[]){100, 10, -1}[i];
        lv_tick_inc(5000);
        wb_tick();
        lv_refr_now(NULL);
        assert(pixels && pixels < 1080 * 110);
        pixels = 0;
    }
    press(WB_RIGHT);
    assert(pixels > 0 && pixels < 1080 * 1240 / 2);
    assert(render_tile_at(820,420)==HOME_UTILITIES && render_tile_at(530,420)<0);
    press(WB_A);
    assert(render_tile_at(540,266)==WEB_BROWSER);
    assert(render_tile_at(900,404)==WEB_BROWSER);
    assert(render_tile_at(135,1010)==MUSIC);
    assert(render_tile_at(900,1010)==MUSIC);
    pixels = 0;
    wb_tap(540,266);
    assert(wb_play_pending());
    lv_refr_now(NULL);
    assert(pixels == 1080 * 1240);
    wb_play_selected();
    assert(!wb_play_pending());
    press(WB_DOWN); press(WB_UP); press(WB_RIGHT); press(WB_A);
    assert(wb_play_pending());
    wb_play_selected();
    wb_tap(800,1010);
    struct view page = {0};
    utility_view(&page);
    assert(page.music && render_row_at(540,405)==1 && render_row_at(540,303)<0);
    press(WB_B); press(WB_B);
    wb_tap(540,1010);
    games_view(&page);
    assert(!strcmp(page.title,"Recently played"));
    press(WB_B);
    assert(render_tile_at(160,740)==HOME_TOOLS);
    wb_tap(160,740);
    for (int col = 0; col < 3; ++col)
        for (int row = 0; row < 5; ++row)
            assert(render_row_at(192 + col * 348, 339 + row * 170) == col * 5 + row);
    assert(render_row_at(720, 340) < 0 && render_row_at(540, 420) < 0);
    press(WB_DOWN); press(WB_A); press(WB_A); /* reserved UART */
    assert(scans == 1);
    press(WB_B);
    wb_tap(366, 340); /* gutter */
    assert(scans == 1 && !wb_done());
    wb_tap(134, 330);
    assert(scans == 2);
    wb_tap(966, 1191); /* on-screen B */
    press(WB_DOWN); press(WB_DOWN); press(WB_A);
    assert(inspected == PAGE_I2C);
    press(WB_B); press(WB_DOWN); press(WB_A);
    assert(inspected == PAGE_GPIO);
    press(WB_B); press(WB_DOWN); press(WB_A); press(WB_A);
    assert(reads == 1);
    press(WB_B); press(WB_B); press(WB_B);
    press(WB_START);
    press(WB_RIGHT); /* Logs to Signal plotter. */
    press(WB_A);
    assert(scans == 3);
    press(WB_A); /* The only UART is reserved. */
    press(WB_B);
    press(WB_LEFT);
    press(WB_LEFT); /* Logs to Settings in the diagnostics column. */
    press(WB_DOWN);
    press(WB_A);
    assert(inspected == PAGE_DISPLAY);
    press(WB_B); press(WB_DOWN); press(WB_A);
    assert(inspected == PAGE_SYSTEM);
    press(WB_B); press(WB_DOWN); press(WB_A); press(WB_B);
    press(WB_DOWN); press(WB_A); press(WB_UP); press(WB_B);
    press(WB_B); press(WB_RIGHT); press(WB_A);
    press(WB_DOWN); press(WB_A); /* Bluetooth, formerly the boot selector */
    struct view connection = {0};
    connections_view(&connection);
    assert(!strcmp(connection.title,"Bluetooth") && !wb_done());
    press(WB_B);
    wb_system_menu();
    press(WB_B); /* Resume the same Settings row */
    wb_tap(770, 320);
    press(WB_A);
    assert(!preferences.enabled);
    press(WB_A); press(WB_DOWN); press(WB_RIGHT);
    assert(preferences.enabled && preferences.binding[SWIPE_UP] == LOUDER);
    wb_tap(840,975);
    wb_tap(410,320);
    assert(preferences.binding[TWO_UP] == SYSTEM_MENU);
    wb_tap(840,975);
    wb_tap(410,850);
    assert(preferences.binding[THREE_HOLD] == SYSTEM_MENU);
    wb_tap(150,975);
    wb_tap(150,975);
    press(WB_B); press(WB_DOWN); press(WB_A);
    press(WB_LEFT);
    assert(preferences.move == SILENT);
    wb_tap(150, 452);
    assert(preferences.open == SILENT);
    press(WB_DOWN); press(WB_LEFT);
    assert(preferences.level == 2);
    press(WB_DOWN); press(WB_A); press(WB_DOWN); press(WB_A);
    press(WB_B);
    bluetooth_keypad();
    press(WB_B); press(WB_LEFT); press(WB_UP); press(WB_A);
    assert(!wb_done());
    press(WB_DOWN); press(WB_A); /* Empty recently played */
    wb_tap(220, 308); /* Back to library */
    press(WB_UP);
    page=(struct view){0};
    games_view(&page);
    assert(!page.lines[4][0] && !strcmp(page.lines[3],"Emulators"));
    wb_tap(220, 320+4*121); /* Old launcher tile is inert. */
    assert(!wb_done() && !wb_resume_requested());
    press(WB_UP); press(WB_A); /* Wrap to Emulators */
    page=(struct view){0};
    games_view(&page);
    assert(!wb_done() && !wb_resume_requested() && !strcmp(page.title,"Emulators"));
    wb_shutdown();
    wb_init();
    wb_game_menu(true, false, false, -1);
    press(WB_UP); press(WB_A);
    wb_system_menu();
    assert(wb_done() && !wb_return_requested());
    wb_shutdown();
    wb_init();
    wb_tap(820,740);
    wb_tap(350,1030);
    wb_tap(550,358);
    assert(appearance_active()->style==ARCADE);
    press(WB_RIGHT); press(WB_A);
    assert(appearance_active()->style==POCKET);
    wb_tap(230,358);
    assert(appearance_active()->style==WAVE);
    wb_tap(800,544);
    wb_tap(956,972);
    press(WB_B); press(WB_B);
    int value=picture_level();
    wb_system_menu();
    wb_tap(950,678);
    assert(picture_level()>value);
    wb_tap(101,678);
    assert(picture_level()==value);
    press(WB_B);
    wb_shutdown();
    wb_init();
    wb_shortcut('P');
    assert(simulated_power(BLUETOOTH, POWER, true));
    assert(simulated_power(WIFI, POWER, true));
    wb_tap(420,1010); /* Enable 30-second idle sleep. */
    lv_tick_inc(29999); wb_tick();
    assert(!wb_sleeping());
    press(WB_B);
    lv_tick_inc(25000); wb_tick();
    assert(!wb_sleeping());
    lv_tick_inc(5001); wb_tick(); lv_refr_now(NULL);
    assert(wb_sleeping());
    assert(!simulated_power(BLUETOOTH, STATUS, false));
    assert(!simulated_power(WIFI, STATUS, false));
    wb_tap(800,420); /* Wake without opening Utilities. */
    assert(simulated_power(BLUETOOTH, STATUS, false));
    assert(simulated_power(WIFI, STATUS, false));
    assert(!wb_sleeping() && render_tile_at(820,420)==HOME_UTILITIES);
    lv_tick_inc(31000); wb_tick();
    assert(wb_sleeping());
    wb_shortcut('I');
    assert(!wb_sleeping() && render_tile_at(820,420)==HOME_UTILITIES);
    wb_shortcut('S');
    wb_tap(200,838);
    wb_tick();
    struct view ssh={0};
    connections_view(&ssh);
    assert(!strcmp(ssh.title,"SSH remote"));
    lv_tick_inc(31000); wb_tick();
    assert(!wb_sleeping());
    check_chart();
    wb_shutdown();
    wb_init();
    wb_game_menu(true, false, false, -1);
    wb_shortcut('H');
    press(WB_A);
    assert(!wb_done() && !wb_return_requested());
    wb_shortcut('H');
    press(WB_RIGHT); press(WB_A);
    assert(wb_done() && wb_return_requested());
    wb_shutdown();
    test_game_menu();
    power_menu();
    lv_mem_monitor_t mem;
    lv_mem_monitor(&mem);
    printf("Passed. Draw strip %zu bytes, LVGL pool %u bytes, measured peak %u bytes.\n",
           sizeof(strip), (unsigned)mem.total_size, (unsigned)mem.max_used);
    return 0;
}
