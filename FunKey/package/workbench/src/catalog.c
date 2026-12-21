/* The launcher scripts, first-boot archive and OPK selectors use these exact
 * directory and binary names. Keep ambiguous formats (zip, bin, cue) scoped
 * to their system, never infer a platform from the extension alone. */
#include "catalog.h"

#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

enum platform {
    GBA, GB, GBC, NDS, NES, SNES, PS1, GENESIS, SMS, GG, LYNX, NGP, PCE,
    WSWAN, ARCADE, DOS, N64
};
const struct wb_system wb_systems[] = {
    [GBA]     = {"gba", "Game Boy Advance", "/mnt/Game Boy Advance"},
    [GB]      = {"gb", "Game Boy", "/mnt/Game Boy"},
    [GBC]     = {"gbc", "Game Boy Color", "/mnt/Game Boy Color"},
    [NDS]     = {"nds", "Nintendo DS", "/mnt/NDS"},
    [NES]     = {"nes", "NES", "/mnt/NES"},
    [SNES]    = {"snes", "SNES", "/mnt/SNES"},
    [PS1]     = {"ps1", "PlayStation", "/mnt/PS1"},
    [GENESIS] = {"genesis", "Sega Genesis", "/mnt/Sega Genesis"},
    [SMS]     = {"sms", "Sega Master System", "/mnt/Sega Master System"},
    [GG]      = {"gg", "Game Gear", "/mnt/Game Gear"},
    [LYNX]    = {"lynx", "Atari Lynx", "/mnt/Atari lynx"},
    [NGP]     = {"ngp", "Neo Geo Pocket", "/mnt/Neo Geo Pocket"},
    [PCE]     = {"pce", "PC Engine / TurboGrafx", "/mnt/PCE-TurboGrafx"},
    [WSWAN]   = {"ws", "WonderSwan", "/mnt/WonderSwan"},
    [ARCADE]  = {"arcade", "Arcade", "/mnt/Libretro"},
    [DOS]     = {"dos", "DOS", "/mnt/DosBox"},
    [N64]     = {"n64", "Nintendo 64", "/mnt/N64"}
};
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
const int wb_system_count = COUNT(wb_systems);

struct choice {
    int platform;
    const char *extensions;
    struct wb_emulator emu;
    const char *alternate;
};

#define GAMES "/usr/games/"
#define CORE(platform, core, label, extensions) \
    {platform, extensions, {"lr-" core, label " / PicoArch", GAMES "picoarch", \
        "/mnt/FunKey/.sdlretro/cores/" core "_libretro.so", {NULL}, false, 0}, \
        "/mnt/Libretro/cores/" core "_libretro.so"}
#define NATIVE(platform, exe, label, extensions, ...) \
    {platform, extensions, {exe, label, GAMES exe, NULL, {__VA_ARGS__}, false, 0}, NULL}
#define GNUBOY(platform, extensions) \
    {platform, extensions, {"gnuboy", "GnuBoy", GAMES "sdlgnuboy", NULL, {NULL}, false, 0}, GAMES "gnuboy"}

/* First choice follows the existing /usr/games/launchers script when present.
 * Each record is a fixed executable and argv, never a shell command. */
static const struct choice choices[] = {
    CORE(GBA, "gpsp", "gpSP", "gba agb zip"),
    NATIVE(GBA, "gpsp", "gpSP", "gba zip", NULL),
    CORE(GB, "gambatte", "Gambatte", "gb dmg zip"),
    GNUBOY(GB, "gb"),
    CORE(GBC, "gambatte", "Gambatte", "gbc gb zip"),
    GNUBOY(GBC, "gbc gb"),
    {NDS, "nds", {"drastic", "DraStic", GAMES "drastic/launch.sh", NULL, {NULL}, false, 0}, NULL},
    NATIVE(N64, "miyoo64", "Miyoo64", "z64 v64 n64", NULL),
    CORE(NDS, "melonds", "melonDS", "nds"),
    CORE(NDS, "desmume", "DeSmuME", "nds"),
    CORE(NES, "fceumm", "FCEUmm", "nes fds unf unif zip"),
    NATIVE(NES, "fceux", "FCEUX", "nes fds zip", NULL),
    CORE(SNES, "snes9x2005", "Snes9x 2005", "smc sfc fig swc zip"),
    NATIVE(SNES, "psnes", "PocketSNES", "smc sfc zip", NULL),
    CORE(PS1, "pcsx_rearmed", "PCSX ReARMed", "bin cue img mdf pbp toc cbn m3u chd iso"),
    NATIVE(PS1, "pcsx", "PCSX ReARMed", "bin cue img pbp chd iso", "-frameskip", "-cdfile"),
    CORE(GENESIS, "picodrive", "PicoDrive", "zip md smd gen bin 32x cue iso chd m3u"),
    NATIVE(GENESIS, "PicoDrive", "PicoDrive", "zip md smd gen bin 32x cue cso iso", NULL),
    CORE(SMS, "picodrive", "PicoDrive", "zip sms sg"),
    CORE(SMS, "smsplus-gx", "SMS Plus GX", "zip sms sg bin rom"),
    NATIVE(SMS, "PicoDrive", "PicoDrive", "zip sms sg bin", NULL),
    CORE(GG, "picodrive", "PicoDrive", "gg zip"),
    CORE(GG, "smsplus-gx", "SMS Plus GX", "gg zip"),
    NATIVE(GG, "mednafen", "Mednafen", "gg zip", NULL),
    CORE(LYNX, "mednafen_lynx", "Beetle Lynx", "lnx zip"),
    NATIVE(LYNX, "mednafen", "Mednafen", "lnx zip", NULL),
    CORE(NGP, "mednafen_ngp", "Beetle NeoPop", "ngp ngc ngpc npc zip"),
    NATIVE(NGP, "mednafen", "Mednafen", "ngp ngc ngpc zip", NULL),
    CORE(PCE, "beetle-pce-fast", "Beetle PCE Fast", "pce cue ccd chd toc m3u zip"),
    NATIVE(PCE, "mednafen", "Mednafen", "pce sgx cue ccd m3u zip", NULL),
    NATIVE(WSWAN, "mednafen", "Mednafen", "ws wsc zip", "-fs", "1", "-wswan.stretch", "full"),
    CORE(ARCADE, "fbalpha2012", "FB Alpha 2012", "zip 7z"),
    CORE(ARCADE, "mame2003_plus", "MAME 2003 Plus", "zip"),
    CORE(DOS, "dosbox_pure", "DOSBox Pure", "zip dosz exe com bat iso cue img ima vhd m3u"),
    CORE(DOS, "dosbox-pure", "DOSBox Pure (alt)", "zip dosz chd exe com bat iso cue img ima vhd m3u")
};

static bool extension(const char *filename, const char *list)
{
    const char *dot = strrchr(filename, '.');
    if (!dot || dot == filename || dot[-1] == '/' || dot[-1] == '\\' || !dot[1]) return false;
    char suffix[10];
    size_t n = strlen(dot + 1);
    if (n >= sizeof(suffix)) return false;
    for (size_t i = 0; i < n; i++) {
        char c = dot[i + 1];
        suffix[i] = (c >= 'A' && c <= 'Z') ? c + 'a' - 'A' : c;
    }
    while (*list) {
        size_t len = strcspn(list, " ");
        if (len == n && !memcmp(list, suffix, n)) return true;
        list += len;
        if (*list) list++;
    }
    return false;
}

int wb_rom_platform(int system, const char *file)
{
    /* Older PS1/settings.conf also put DS games under /mnt/PS1. */
    return system == PS1 && file && extension(file, "nds") ? NDS : system;
}

bool wb_rom_matches(int system, const char *filename)
{
    if (!filename || system < 0 || system >= wb_system_count) return false;
    system = wb_rom_platform(system, filename);
    for (int i = 0; i < COUNT(choices); i++)
        if (choices[i].platform == system && extension(filename, choices[i].extensions))
            return true;
    return false;
}

bool wb_core_matches(int system, const char *core, const char *filename)
{
    int platform = wb_rom_platform(system, filename);
    /* PS1 can contain DS titles on older cards, so scan it for both. */
    bool include_ds = !filename && system == PS1;
    for (int i = 0; i < COUNT(choices); ++i) {
        const struct choice *c = &choices[i];
        if (c->platform != platform && !(include_ds && c->platform == NDS)) continue;
        if (c->emu.core && !strcmp(c->emu.id + strlen("lr-"), core) &&
            (!filename || extension(filename, c->extensions))) return true;
    }
    return false;
}

static bool installed(const char *root, const char *file, bool executable)
{
    char path[4096];
    int n = snprintf(path, sizeof(path), "%s%s", root ? root : "", file);
    if (n < 0 || (size_t)n >= sizeof(path)) return false;
#ifdef _WIN32
    (void)executable;
    wchar_t wide[4096];
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, COUNT(wide))) return false;
    DWORD flags = GetFileAttributesW(wide);
    return flags != INVALID_FILE_ATTRIBUTES && !(flags & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    if (stat(path, &st) || !S_ISREG(st.st_mode)) return false;
    if (root && *root) return true; /* test fixtures */
    return st.st_size > 0 && access(path, executable ? X_OK : R_OK) == 0;
#endif
}

int wb_emulators(int system, const char *filename, const char *root,
                 struct wb_emulator *out, int cap)
{
    if (!out || cap <= 0 || system < 0 || system >= wb_system_count) return 0;
    system = wb_rom_platform(system, filename);
    int count = 0;
    for (int i = 0; i < COUNT(choices) && count < cap; i++) {
        const struct choice *choice = &choices[i];
        if (choice->platform != system || (filename && !extension(filename, choice->extensions))) continue;
        struct wb_emulator e = choice->emu;
        e.available = installed(root, e.exe, true);
        if (e.core) {
            if (!installed(root, e.core, false)) {
                if (installed(root, choice->alternate, false)) e.core = choice->alternate;
                else e.available = false;
            }
        } else if (choice->alternate && !e.available && installed(root, choice->alternate, true)) {
            e.exe = choice->alternate;
            e.available = true;
        }
        if (!strcmp(e.id, "drastic"))
            e.available = e.available && installed(root, GAMES "drastic/drastic", true) &&
                          installed(root, GAMES "drastic/hack/lib/ld-linux-armhf.so.3", true);
        if (!strcmp(e.id, "miyoo64"))
            e.available = e.available && installed(root, "/usr/lib/miyoo64/ld-linux-armhf.so.3", true) &&
                          installed(root, "/usr/lib/miyoo64/libSDL-1.2.so.0", false) &&
                          installed(root, GAMES "drastic/hack/lib/libc.so.6", false);
        out[count++] = e;
    }
    return count;
}
