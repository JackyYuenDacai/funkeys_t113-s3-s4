#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#undef NDEBUG
#include "dbc.h"
#include <assert.h>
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

#define FOLDER "mock-sd/mnt/FunKey/workbench/dbc"
#define FILE_A FOLDER "/Alpha.DBC"
#define MESSAGE "BO_ 288 Motor: 8 ECU\n"
#define SIGNAL " SG_ RPM : 0|16@1+ (0.25,0) [0|8000] \"rpm\" ECU\n"

static void put(const char *path, const char *text)
{
    FILE *fp = fopen(path, "wb");
    assert(fp && fputs(text, fp) >= 0 && !fclose(fp));
}

static void rejected(const char *text, const char *reason)
{
    put(FILE_A, text);
    assert(dbc_load("Alpha.DBC") < 0 && strstr(dbc_error(), reason));
    assert(!dbc_count() && !dbc_get(0));
}

static void decoding(void)
{
    put(FILE_A, "\xef\xbb\xbfVERSION \"test\"\r\nNS_ :\n SIG_VALTYPE_\r\n SG_MUL_VAL_\n"
        MESSAGE SIGNAL
        " SG_ Intel : 5|11@1+ (1,-10) [0|0] \"\" ECU\n"
        " SG_ Signed : 11|12@0- (5e-1,10) [-1000|1000] \"C\" ECU\n"
        "BO_ 2147483936 Extended: 8 ECU\n"
        " SG_ RPM : 7|16@0+ (1,0) [0|0] \"rpm\" ECU\n"
        " SG_ Wide : 0|64@1- (1,0) [0|0] \"\" ECU\n"
        " SG_ WideBE : 7|64@0- (1,0) [0|0] \"\" ECU\n"
        "SIG_VALTYPE_ 288 RPM : 0;");
    assert(dbc_load("Alpha.DBC") == 6 && !*dbc_error() && dbc_count() == 6);
    const struct dbc_signal *s = dbc_get(0);
    assert(!dbc_get(-1) && !dbc_get(6));
    assert(s && !strcmp(s->name, "RPM") && !strcmp(s->unit, "rpm"));
    assert(s->id == 288 && !s->extended && s->min == 0 && s->max == 8000);
    struct wb_can_frame f = {.id=288, .len=8, .data={0x60, 0x12}};
    double v;
    assert(dbc_decode(s, &f, &v) && v == 1176);
    assert(dbc_decode(dbc_get(1), &f, &v) && v == 137);
    f.data[1] = 0x0f;
    f.data[2] = 0x9c;
    assert(dbc_decode(dbc_get(2), &f, &v) && v == -40);
    assert(!dbc_decode(dbc_get(3), &f, &v));
    f.extended = true;
    assert(!dbc_decode(s, &f, &v));
    assert(dbc_decode(dbc_get(3), &f, &v) && v == 0x600f);
    memset(f.data, 0xff, sizeof f.data);
    assert(dbc_decode(dbc_get(4), &f, &v) && v == -1);
    memset(f.data, 0, sizeof f.data);
    f.data[0] = 0x80;
    assert(dbc_decode(dbc_get(5), &f, &v) && v == -0x1p63);
    f.extended = false;
    f.rtr = true;
    assert(!dbc_decode(s, &f, &v));
    f.rtr = false;
    f.len = 1;
    assert(!dbc_decode(s, &f, &v));
    f.len = 8;
    f.id++;
    assert(!dbc_decode(s, &f, &v));
    assert(dbc_load("../Alpha.DBC") < 0 && !dbc_get(0));
    assert(dbc_load("..\\Alpha.DBC") < 0 && dbc_load("test.txt") < 0);
}

static void bounds(void)
{
    rejected("VERSION \"empty\"\n", "No DBC signals");
    rejected(SIGNAL, "without message");
    rejected("BO_ 2048 Motor: 8 Test\n" SIGNAL, "CAN ID");
    rejected("BO_ 4294967296 Motor: 8 Test\n" SIGNAL, "message");
    rejected("BO_ 288 Motor: 12 Test\n" SIGNAL, "Classic CAN");
    rejected(MESSAGE SIGNAL SIGNAL, "Duplicate");
    rejected(MESSAGE "SG_ A : 56|9@1+ (1,0) [0|0] \"\" T\n", "exceeds");
    rejected(MESSAGE "SG_ A : 56|2@0+ (1,0) [0|0] \"\" T\n", "exceeds");
    rejected(MESSAGE "SG_ A : 0|0@1+ (1,0) [0|0] \"\" T\n", "bits");
    rejected(MESSAGE "SG_ A : 0|8@1+ (nan,0) [0|0] \"\" T\n", "scale");
    rejected(MESSAGE "SG_ A M : 0|8@1+ (1,0) [0|0] \"\" T\n", "Multiplex");
    rejected(MESSAGE SIGNAL "SG_MUL_VAL_ 288 RPM Speed 1-2;", "Multiplex");
    rejected(MESSAGE SIGNAL "SIG_VALTYPE_ 288 RPM : 1;", "Integer");
    FILE *fp = fopen(FILE_A, "wb");
    assert(fp && fputs(MESSAGE, fp) >= 0);
    for (int i = 0; i <= DBC_SIGNALS; ++i)
        assert(fprintf(fp, " SG_ S%d : 0|1@1+ (1,0) [0|1] \"\" ECU\n", i) > 0);
    assert(!fclose(fp) && dbc_load("Alpha.DBC") < 0 && strstr(dbc_error(), "Too many"));
    fp = fopen(FILE_A, "wb");
    assert(fp && fputs(MESSAGE SIGNAL, fp) >= 0);
    for (int i = 0; i < 4096; ++i) assert(fputc(' ', fp) == ' ');
    assert(!fclose(fp) && dbc_load("Alpha.DBC") < 0 && strstr(dbc_error(), "too long"));
    fp = fopen(FILE_A, "wb");
    assert(fp && fputs(MESSAGE SIGNAL, fp) >= 0);
    for (int i = 0; i < 1024; ++i) assert(fprintf(fp, "%1023s\n", " ") == 1024);
    assert(!fclose(fp) && dbc_load("Alpha.DBC") < 0 && strstr(dbc_error(), "1 MiB"));
}

int main(void)
{
    char tmp[64], files[DBC_FILES][DBC_NAME];
    snprintf(tmp, sizeof tmp, "wb-dbc-%ld", (long)pid());
    assert(!make_dir(tmp) && !chdir(tmp));
    assert(!dbc_list(files, DBC_FILES));
    const char *dirs[] = {"mock-sd", "mock-sd/mnt", "mock-sd/mnt/FunKey",
                          "mock-sd/mnt/FunKey/workbench", FOLDER, FOLDER "/dir.dbc"};
    size_t n = sizeof dirs / sizeof *dirs;
    for (size_t i = 0; i < n; ++i) assert(!make_dir(dirs[i]));
    put(FOLDER "/beta.dbc", MESSAGE SIGNAL);
    put(FOLDER "/test.txt", MESSAGE SIGNAL);
    put(FILE_A, MESSAGE SIGNAL);
#ifndef _WIN32
    assert(!symlink("beta.dbc", FOLDER "/link.dbc"));
    assert(dbc_load("link.dbc") < 0);
#endif
    assert(dbc_list(files, 1) == 1);
    assert(dbc_list(files, DBC_FILES) == 2 && !strcmp(files[0], "Alpha.DBC"));
    assert(!strcmp(files[1], "beta.dbc"));
    decoding();
    bounds();
    assert(dbc_load("beta.dbc") == 1 && !*dbc_error());
    assert(!unlink(FOLDER "/beta.dbc") && !unlink(FILE_A) && !unlink(FOLDER "/test.txt"));
#ifndef _WIN32
    assert(!unlink(FOLDER "/link.dbc"));
#endif
    while (n) assert(!rmdir(dirs[--n]));
    assert(!chdir("..") && !rmdir(tmp));
    puts("DBC import and classic CAN decoding passed");
    return 0;
}
