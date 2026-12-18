#define _POSIX_C_SOURCE 200809L
#include "wb.h"
#include "battery.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#ifndef WB_GAUGE_ROOT
#define WB_GAUGE_ROOT ""
#endif
#define PMHID WB_GAUGE_ROOT "/dev/pmhid-67-"
#define SUPPLIES WB_GAUGE_ROOT "/sys/class/power_supply"
#define STM32 WB_GAUGE_ROOT "/sys/bus/i2c/devices/0-0067"
#define NA BATTERY_MISSING

int wb_volume(void)
{
    FILE *f = popen("/usr/sbin/fw_printenv -n volume 2>/dev/null", "r");
    if (!f) return -1;
    int v;
    bool valid = fscanf(f,"%d",&v)==1 && v>=0 && v<=100;
    return pclose(f)==0 && valid ? v : -1;
}

static bool attribute(const char *base, const char *field, char value[32])
{
    char path[352];
    if (snprintf(path, sizeof(path), "%s%s", base, field) >= (int)sizeof(path)) return false;
    FILE *f = fopen(path, "r");
    if (!f) return false;
    bool valid = fgets(value, 32, f) != NULL;
    fclose(f);
    if (valid) value[strcspn(value, "\r\n")] = 0;
    return valid;
}

static int number(const char *base, const char *field, int min, int max)
{
    char data[32], *end;
    if (!attribute(base, field, data)) return NA;
    errno = 0;
    long n = strtol(data, &end, 10);
    return !errno && end != data && !*end && n >= min && n <= max ? (int)n : NA;
}

int board_battery(void)
{
    int level = number(PMHID, "soc", 0, 100);
    if (level != NA) return level;
    /* Only read the STM32 when declared by this board and unbound. */
    char name[32];
    if (!attribute(STM32, "/name", name) || strcmp(name, "pmhid") ||
        !access(STM32 "/driver", F_OK) || errno != ENOENT) return -1;
    int fd = open(WB_GAUGE_ROOT "/dev/i2c-0", O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    unsigned char reg = 0x70, soc[2] = {0};
    struct i2c_msg msg[] = {{0x67,0,1,&reg},{0x67,I2C_M_RD,2,soc}};
    struct i2c_rdwr_ioctl_data transfer = {msg,2};
    int rc = ioctl(fd,I2C_RDWR,&transfer);
    close(fd);
    return rc==2 && soc[1]==0 && soc[0]<=100 ? soc[0] : -1;
}

/* power_supply exposes micro-units. Avoid converting an unavailable value
 * into a plausible negative reading or inferring flow from vendor signs. */
static int milli(const char *base, const char *field, bool allow_negative)
{
    int n = number(base, field, allow_negative ? INT_MIN+1 : 0, INT_MAX);
    return n == NA ? NA : n / 1000;
}

static void linux_battery(struct battery_sample *s)
{
    DIR *dir = opendir(SUPPLIES);
    if (!dir) return;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (entry->d_name[0] == '.') continue;
        char base[320], value[32];
        if (snprintf(base, sizeof(base), SUPPLIES "/%s/", entry->d_name) >= (int)sizeof(base)) continue;
        if (!attribute(base, "type", value) || strcmp(value, "Battery")) continue;
        /* A wireless controller can also publish a power_supply. */
        if (attribute(base, "scope", value) && !strcmp(value, "Device")) continue;
        if (number(base, "present", 0, 1) == 0) continue;
        int level = number(base, "capacity", 0, 100);
        if (level == NA) continue;
        s->source = GAUGE_LINUX;
        s->soc = level;
        if (attribute(base, "status", value)) {
            if (!strcmp(value, "Discharging")) s->flow = FLOW_DISCHARGING;
            else if (!strcmp(value, "Charging")) s->flow = FLOW_CHARGING;
            else if (!strcmp(value, "Full")) s->flow = FLOW_FULL;
            else if (!strcmp(value, "Not charging")) s->flow = FLOW_IDLE;
        }
        s->voltage_mv = milli(base, "voltage_now", false);
        s->current_ma = milli(base, "current_now", true);
        s->power_mw = milli(base, "power_now", true);
        s->remaining_mah = milli(base, "charge_now", false);
        s->full_mah = milli(base, "charge_full", false);
        int design = milli(base, "charge_full_design", false);
        if (design > 0 && s->full_mah > 0)
            s->health = s->full_mah >= design ? 100 : s->full_mah * 100 / design;
        break;
    }
    closedir(dir);
}

void board_power_sample(struct battery_sample *s)
{
    *s = (struct battery_sample){board_battery(), NA, NA, NA, NA, NA, NA,
                                 FLOW_UNKNOWN, GAUGE_MISSING};
    if (s->soc < 0 && access(PMHID "soc", F_OK)) {
        linux_battery(s);
        return;
    }
    /* Read only the STM32 gauge's data nodes. Power follows the signed
     * convention used by the PMHID kernel low-charge shutdown check. */
    s->source = GAUGE_PMHID;
    s->voltage_mv = number(PMHID, "voltage", 0, UINT16_MAX);
    s->current_ma = number(PMHID, "current", INT16_MIN, INT16_MAX);
    s->power_mw = number(PMHID, "power", INT16_MIN, INT16_MAX);
    s->health = number(PMHID, "soh", 0, 100);
    s->remaining_mah = number(PMHID, "current_capacity", 0, UINT16_MAX);
    s->full_mah = number(PMHID, "capacity_full", 0, UINT16_MAX);
    if (s->power_mw != NA)
        s->flow = s->power_mw < 0 ? FLOW_DISCHARGING : s->power_mw > 0 ? FLOW_CHARGING : FLOW_IDLE;
}

#include "controls.h"
#include <sys/wait.h>

#define PICTURE "/sys/class/disp/disp/attr/enhance_bright"
int picture_level(void)
{
    FILE *f = fopen(PICTURE, "r");
    if (!f) return -1;
    int level;
    bool ok = fscanf(f, "%d", &level) == 1 && level >= 0 && level <= 100;
    fclose(f);
    return ok ? level : -1;
}

int adjust_control(enum action action)
{
    if (action == BRIGHTER || action == DIMMER) {
        int old = picture_level();
        if (old < 20 || old > 80) return -1;
        int value = old + (action == BRIGHTER ? 5 : -5);
        if (value < 20 || value > 80) return old;
        FILE *f = fopen(PICTURE, "w");
        if (!f) return -1;
        int n = fprintf(f, "%d\n", value);
        return fclose(f) || n < 0 ? -1 : picture_level();
    }
    if (action != LOUDER && action != QUIETER) return -1;
    int old = wb_volume();
    if (old < 0) return -1;
    int value = old + (action == LOUDER ? 15 : -15);
    value = value < 0 ? 0 : value > 100 ? 100 : value;
    if (value == old) return old;
    char arg[8];
    snprintf(arg, sizeof(arg), "%d", value);
    pid_t pid = fork();
    if (!pid) {
        execl("/usr/local/sbin/volume", "volume", "set", arg, (char *)NULL);
        _exit(127);
    }
    int status;
    if (pid < 0 || waitpid(pid, &status, 0) != pid || status) return -1;
    return wb_volume() == value ? value : -1;
}
