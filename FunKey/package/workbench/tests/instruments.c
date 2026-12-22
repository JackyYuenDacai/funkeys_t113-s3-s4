/* End-to-end instrument input and UI tests. Use a private card and scripted
 * nonblocking adapters so tests never open host interfaces. */
#undef NDEBUG
#include "instruments.h"
#include "wb_can.h"
#include "wb_serial.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define make_dir(path) _mkdir(path)
#define pid() _getpid()
#else
#define make_dir(path) mkdir(path, 0700)
#define pid() getpid()
#endif

#define DB "mock-sd/mnt/FunKey/workbench/dbc"
static struct view view;
static int can_id, frames, sequence;
static bool serial_open, unplug, up;
static const char *input;
static size_t bytes;

int wb_can_list(struct wb_can_link *links, size_t cap)
{
    assert(cap >= 1);
    links[0] = (struct wb_can_link){ "can0", 1, 500000, up, true, true };
    return 1;
}

int wb_can_open(const struct wb_can_link *link)
{
    assert(link->up && link->index == 1);
    return dup(1);
}

int wb_can_filter(int fd, int id)
{
    assert(fd >= 0);
    can_id = id;
    return 0;
}

int wb_can_read(int fd, struct wb_can_frame *out)
{
    assert(fd >= 0);
    if (unplug) return -ENODEV;
    if (!frames) return 0;
    --frames;
    *out = (struct wb_can_frame){.id = (unsigned)can_id, .len = 8,
        .data = { (unsigned char)sequence, (unsigned char)(sequence >> 8), 77 }};
    ++sequence;
    return 1;
}

int wb_serial_list(struct wb_serial_port *ports, size_t cap)
{
    assert(cap >= 2);
    ports[0] = (struct wb_serial_port){ "ttyS0", "Boot console", false };
    ports[1] = (struct wb_serial_port){ "ttyACM1", "Available", true };
    return 2;
}

int wb_serial_open(const char *name, unsigned baud)
{
    assert(!serial_open && !strcmp(name, "ttyACM1") && baud == 57600);
    serial_open = true;
    return 0;
}

int wb_serial_read(void *data, size_t size)
{
    assert(serial_open);
    if (unplug) return -ENODEV;
    if (!bytes) return 0;
    if (size > bytes) size = bytes;
    memcpy(data, input, size);
    input += size;
    bytes -= size;
    return (int)size;
}

void wb_serial_close(void) { assert(serial_open); serial_open = false; }
const char *wb_serial_error(void) { return "Unplugged"; }

static void show(void)
{
    view = (struct view){0};
    instruments_view(&view);
}

static void key(enum key k) { assert(!instruments_key(k)); show(); }
static void tap(int row) { assert(!instruments_tap(row)); show(); }

static void write_file(const char *path, const char *data)
{
    FILE *fp = fopen(path, "wb");
    assert(fp && fputs(data, fp) >= 0 && !fclose(fp));
}

static void dashboard(void)
{
    instruments_enter(false);
    key(WB_A);
    assert(!instruments_busy() && strstr(view.lines[9], "DBC"));
    write_file(DB "/Bad.dbc", "Invalid");
    write_file(DB "/Motor.dbc",
        "BO_ 288 Motor: 8 ECU\n"
        " SG_ Speed : 0|16@1+ (2,5) [0|3000] \"rpm\" ECU\n"
        "BO_ 289 Battery: 8 ECU\n"
        " SG_ Temperature : 16|8@1+ (1,-40) [-40|200] \"C\" ECU\n");
    tap(5); /* Rescan finds an invalid first entry and exposes the import error. */
    assert(*view.lines[9] && !instruments_busy());
    tap(3);
    assert(!strcmp(view.lines[1], "Motor.dbc"));
    tap(1);
    assert(strstr(view.lines[4], "Speed"));
    tap(0);
    assert(!instruments_busy() && strstr(view.lines[9], "CAN Debug"));
    up = true;
    tap(5); tap(3); tap(1); tap(0);
    assert(instruments_busy() && can_id == 288 && view.chart.visible && view.chart.is_gauge);
    assert(view.chart.gauge_max == 3000 && !strcmp(view.chart.unit, "rpm"));

    frames = 257;
    assert(instruments_tick(1000) && frames == 1);
    assert(instruments_tick(1000) && !frames); /* Same ms, full ring, new sample. */
    show();
    assert(view.chart.count == CHART_SAMPLES);
    assert(view.chart.samples[0] == (257 - CHART_SAMPLES)*2 + 5);
    assert(view.chart.samples[CHART_SAMPLES-1] == 517);
    key(WB_RIGHT);
    assert(!view.chart.count && can_id == 289);
    frames = 1;
    assert(instruments_tick(1050));
    show();
    assert(view.chart.count == 1 && view.chart.samples[0] == 37);
    assert(!instruments_tick(4049) && instruments_tick(4050));
    show();
    assert(strstr(view.lines[9], "No data"));
    tap(8);
    assert(!view.chart.count && can_id == 288);
    unplug = true;
    assert(instruments_tick(4100) && !instruments_busy());
    show();
    assert(!view.chart.visible && strstr(view.lines[9], "RX:"));
    unplug = false;
    assert(instruments_key(WB_B));
    instruments_leave();
    assert(!unlink(DB "/Bad.dbc"));
}

static void feed(const char *text, size_t size)
{
    static uint32_t now;
    input = text;
    bytes = size;
    instruments_tick(++now);
    assert(!bytes);
    show();
}

#define FEED(text) feed(text, sizeof(text)-1)

static void plotter(void)
{
    instruments_enter(true);
    tap(2); tap(0);
    assert(!serial_open && strstr(view.lines[9], "Boot console"));
    tap(2); tap(3); key(WB_LEFT); key(WB_LEFT); /* 57600 */
    tap(0);
    assert(instruments_busy() && serial_open && view.chart.visible && !view.chart.is_gauge);
    FEED("1.5\r\n -3e-");
    assert(view.chart.count == 1 && view.chart.samples[0] == 1.5f);
    FEED("2\t\r\n100\n");
    assert(view.chart.count == 3 && view.chart.samples[1] == -0.03f);
    tap(8);
    assert(!view.chart.count && !strcmp(view.chart.name, "Column 2"));
    FEED("header,field\n99\n0,NaN\n0,1e99\n1,0x1f\n1,3.4x\n1,1\0hazard\n");
    assert(!view.chart.count && strstr(view.lines[9], "Invalid"));
    char long_row[620];
    memset(long_row, '1', sizeof long_row);
    feed(long_row, sizeof long_row);
    FEED(",1000\r\n0, -1.2e+2 ,100\r");
    assert(view.chart.count == 1 && view.chart.samples[0] == -120);
    FEED("1,45");
    key(WB_A);
    assert(!instruments_busy() && view.chart.paused);
    FEED("6\n1,4\npa");
    tap(9);
    FEED("used,19\n3,20\n");
    assert(view.chart.count == 2 && view.chart.samples[1] == 20);
    key(WB_START);
    assert(!view.chart.count);
    unplug = true;
    assert(instruments_tick(1200) && !serial_open);
    unplug = false;

    tap(4); key(WB_RIGHT); tap(0); /* Page through the 32-column picker. */
    assert(strstr(view.lines[4], "Column 11"));
    tap(1); /* Switch the same plotter to a decoded CAN signal. */
    tap(4); tap(1); tap(0);
    assert(!view.chart.is_gauge && view.chart.visible && can_id == 289);
    frames = 1;
    assert(instruments_tick(1300));
    show();
    assert(view.chart.count == 1 && view.chart.samples[0] == 37);
    key(WB_B);
    assert(!instruments_busy() && !view.chart.visible);
    assert(instruments_key(WB_B));
    instruments_leave();
}

int main(void)
{
    char tmp[64];
    snprintf(tmp, sizeof(tmp), "wb-instruments-%ld", (long)pid());
    assert(!make_dir(tmp) && !chdir(tmp));
    const char *dirs[] = {"mock-sd", "mock-sd/mnt", "mock-sd/mnt/FunKey",
                          "mock-sd/mnt/FunKey/workbench", DB};
    size_t count = sizeof dirs / sizeof *dirs;
    for (size_t i = 0; i < count; ++i) assert(!make_dir(dirs[i]));
    dashboard();
    plotter();
    assert(!unlink(DB "/Motor.dbc"));
    while (count) assert(!rmdir(dirs[--count]));
    assert(!chdir("..") && !rmdir(tmp));
    puts("Instrument tests passed");
}
