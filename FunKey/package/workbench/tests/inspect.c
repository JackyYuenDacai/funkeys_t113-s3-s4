/* Linux: cc -std=c11 tests/inspect.c -o inspect-test && ./inspect-test */
#include "../src/inspect.c"
#undef NDEBUG
#include <assert.h>

int main(void)
{
    char lines[6][WB_COLS] = {0};
    struct output o = {lines, 0, 5};
    boot_fb_info(&o, "42a00000,438,4d8,10,870,0,0,438,4d8");
    assert(o.used == 2);
    assert(!strcmp(lines[0], "U-Boot  1080x1240  16 bpp"));
    assert(!strcmp(lines[1], "0x42a00000  stride 2160 B"));

    char log[] = "<6>[0.43] smooth display screen:0 type:1 mode:4\n"
                 "<6>[0.44] unrelated boot message\n"
                 "<6>[0.45] DISP2: copied boot_fb0 from 0x42a00000\n"
                 "<4>[0.75] DISP2: scanout unconfirmed (0), keeping boot_fb0 reserved\n";
    display_messages(&o, log);
    assert(o.used == 5);
    assert(strstr(lines[2], "screen:0"));
    assert(strstr(lines[3], "copied boot_fb0"));
    assert(strstr(lines[4], "scanout unconfirmed") && strlen(lines[4]) == 44);
    row(&o, "overflow");
    assert(o.used == 5 && !lines[5][0]);

    o.used = 0;
    boot_fb_info(&o, "0,438,4d8,10,870");
    boot_fb_info(&o, "42a00000,438,4d8");
    boot_fb_info(&o, "42a00000,438,4d8,10,870junk");
    char empty[] = "";
    display_messages(&o, empty);
    assert(o.used == 4);
    for (int i = 0; i < 3; ++i)
        assert(strstr(lines[i], "malformed"));
    assert(strstr(lines[3], "No DISP2 evidence"));
    puts("DISP2 metadata, kernel log evidence and row bounds passed");
    return 0;
}
