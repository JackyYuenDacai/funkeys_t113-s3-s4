/* Per-peer battery fallback shared by the BlueZ view and DS4 diagnostics. */
#ifndef T113_DS4_PAD_H
#define T113_DS4_PAD_H

#include <ctype.h>
#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifndef DS4_SUPPLIES
#define DS4_SUPPLIES "/sys/class/power_supply"
#endif

static inline bool ds4_pad_address(const char *addr)
{
    if (!addr || strlen(addr) != 17) return false;
    for (int i = 0; i < 17; ++i)
        if (i % 3 == 2 ? addr[i] != ':' : !isxdigit((unsigned char)addr[i])) return false;
    return true;
}

/* hid-sony can append a numeric instance. The generic HID driver uses
 * the unique ID (the Bluetooth MAC for HIDP) in its supply name. */
static inline bool ds4_supply_matches(const char *name, const char *addr)
{
    static const char sony[] = "sony_controller_battery_";
    static const char ps[] = "ps-controller-battery-";
    if (!strncmp(name, sony, sizeof sony-1)) {
        const char *mac = name + sizeof sony-1;
        if (strncasecmp(mac, addr, 17)) return false;
        const char *suffix = mac + 17;
        return !*suffix || (*suffix == '_' && suffix[1] &&
               strspn(suffix+1, "0123456789") == strlen(suffix+1));
    }
    if (!strncmp(name, ps, sizeof ps-1)) return !strcasecmp(name + sizeof ps-1, addr);
    return !strncmp(name, "hid-", 4) && !strncasecmp(name+4, addr, 17) &&
           !strcmp(name+21, "-battery");
}

static inline bool ds4_attribute(const char *name, const char *field, char value[32])
{
    char path[384];
    int n = snprintf(path, sizeof path, DS4_SUPPLIES "/%s/%s", name, field);
    if (n < 0 || n >= (int)sizeof path) return false;
    FILE *f = fopen(path, "r");
    if (!f) return false;
    bool ok = fgets(value, 32, f) && !ferror(f);
    fclose(f);
    if (ok) value[strcspn(value, "\r\n")] = 0;
    return ok;
}

/* Missing is distinct from a valid empty (0%) battery. */
static inline int ds4_pad_battery(const char *addr)
{
    if (!ds4_pad_address(addr)) return -1;
    DIR *dir = opendir(DS4_SUPPLIES);
    if (!dir) return -1;
    int result = -1;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        const char *name = entry->d_name;
        char text[32];
        if (!ds4_supply_matches(name, addr) ||
            !ds4_attribute(name, "type", text) || strcmp(text, "Battery") ||
            (ds4_attribute(name, "scope", text) && !strcmp(text, "System")) ||
            (ds4_attribute(name, "present", text) && strcmp(text, "1")) ||
            !ds4_attribute(name, "capacity", text) || !*text || strlen(text) > 3 ||
            strspn(text, "0123456789") != strlen(text)) continue;
        int percent = atoi(text);
        if (percent <= 100) { result = percent; break; }
    }
    closedir(dir);
    return result;
}
#endif
