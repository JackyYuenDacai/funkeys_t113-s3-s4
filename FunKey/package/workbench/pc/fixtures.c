/* First-run sample SD card for the PC simulator. No executable or ROM data. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdbool.h>
#include <wchar.h>

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* Upgrade existing sample cards without replacing user-supplied definitions.
 * Only create a file below ordinary directories on the mock card. */
static void seed_dbc(void)
{
    static const wchar_t *const folders[] = {
        L"mock-sd\\mnt", L"mock-sd\\mnt\\FunKey",
        L"mock-sd\\mnt\\FunKey\\workbench", L"mock-sd\\mnt\\FunKey\\workbench\\dbc"
    };
    for (size_t i = 0; i < COUNT(folders); ++i) {
        if (!CreateDirectoryW(folders[i], NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return;
        DWORD a = GetFileAttributesW(folders[i]);
        if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY) ||
            (a & FILE_ATTRIBUTE_REPARSE_POINT)) return;
    }
    static const char definition[] =
        "BO_ 288 Motor: 8 ECU\n"
        " SG_ RPM : 0|16@1+ (1,0) [0|8000] \"rpm\" Vector__XXX\n"
        " SG_ MotorTemp : 16|8@1+ (1,-40) [-40|215] \"C\" Vector__XXX\n"
        " SG_ Voltage : 24|16@1+ (0.1,0) [0|60] \"V\" Vector__XXX\n";
    const wchar_t *path = L"mock-sd\\mnt\\FunKey\\workbench\\dbc\\Demo.dbc";
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD written;
    bool ok = WriteFile(f, definition, sizeof definition - 1, &written, NULL) &&
              written == sizeof definition - 1;
    if (!CloseHandle(f) || !ok) DeleteFileW(path);
}

static bool populate(void)
{
    static const wchar_t *const folders[] = {
        L"mnt", L"mnt\\FunKey", L"mnt\\FunKey\\workbench",
        L"mnt\\FunKey\\.sdlretro", L"mnt\\FunKey\\.sdlretro\\cores",
        L"mnt\\Game Boy Advance", L"mnt\\Game Boy Advance\\Racing",
        L"mnt\\Game Boy", L"mnt\\Game Boy Color", L"mnt\\NES", L"mnt\\SNES",
        L"mnt\\PS1", L"mnt\\Sega Genesis", L"mnt\\Sega Master System", L"mnt\\NDS",
        L"usr", L"usr\\games"
    };
    static const wchar_t *const files[] = {
        L"mnt\\Game Boy Advance\\Alpine Run.gba",
        L"mnt\\Game Boy Advance\\Bramble Beacon.gba",
        L"mnt\\Game Boy Advance\\Copper Reef.gba",
        L"mnt\\Game Boy Advance\\Daybreak Postal.gba",
        L"mnt\\Game Boy Advance\\Echo Orchard.gba",
        L"mnt\\Game Boy Advance\\Frostline Station.gba",
        L"mnt\\Game Boy Advance\\Glowcap Woods.gba",
        L"mnt\\Game Boy Advance\\Highland Lanterns.gba",
        L"mnt\\Game Boy Advance\\Island Overture.gba",
        L"mnt\\Game Boy Advance\\Juniper's Kite.gba",
        L"mnt\\Game Boy Advance\\Lemon Sky Courier.gba",
        L"mnt\\Game Boy Advance\\Mosslight Manor.gba",
        L"mnt\\Game Boy Advance\\Northern Switchback.gba",
        L"mnt\\Game Boy Advance\\Racing\\Orchard Rally.gba",
        L"mnt\\Game Boy Advance\\Racing\\Valley Slalom.GBA",
        L"mnt\\Game Boy\\Paper Observatory.gb",
        L"mnt\\Game Boy\\Ribbon Tunnels.gb",
        L"mnt\\Game Boy Color\\Citrus Skyline.gbc",
        L"mnt\\Game Boy Color\\Midnight Atlas.gbc",
        L"mnt\\NES\\Bluebell Crossing.nes",
        L"mnt\\NES\\Marble Harbor.nes",
        L"mnt\\SNES\\Star Ferry.sfc",
        L"mnt\\SNES\\Wildflower Depot.smc",
        L"mnt\\PS1\\Amber Circuit.pbp",
        L"mnt\\PS1\\Silver Tram.iso",
        L"mnt\\Sega Genesis\\Sunset Relay.md",
        L"mnt\\Sega Genesis\\Windmill Point.md",
        L"mnt\\Sega Master System\\Neon Bay.sms",
        /* Intentionally omit the NDS core to demonstrate a missing emulator. */
        L"mnt\\NDS\\Double Horizon.nds",
        L"usr\\games\\picoarch", L"usr\\games\\gpsp", L"usr\\games\\fceux",
        L"usr\\games\\sdlgnuboy", L"usr\\games\\psnes", L"usr\\games\\pcsx",
        L"usr\\games\\PicoDrive",
        L"mnt\\FunKey\\.sdlretro\\cores\\gpsp_libretro.so",
        L"mnt\\FunKey\\.sdlretro\\cores\\fceumm_libretro.so",
        L"mnt\\FunKey\\.sdlretro\\cores\\gambatte_libretro.so",
        L"mnt\\FunKey\\.sdlretro\\cores\\snes9x2005_libretro.so",
        L"mnt\\FunKey\\.sdlretro\\cores\\pcsx_rearmed_libretro.so",
        L"mnt\\FunKey\\.sdlretro\\cores\\picodrive_libretro.so",
        L"mnt\\FunKey\\.sdlretro\\cores\\smsplus-gx_libretro.so"
    };

    for (size_t i = 0; i < COUNT(folders); i++)
        if (!CreateDirectoryW(folders[i], NULL)) return false;
    for (size_t i = 0; i < COUNT(files); i++) {
        HANDLE f = CreateFileW(files[i], GENERIC_WRITE, 0, NULL, CREATE_NEW,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (f == INVALID_HANDLE_VALUE || !CloseHandle(f)) return false;
    }
    return true;
}

bool pc_prepare(void)
{
    /* Don't depend on the shell's current directory or local code page. */
    wchar_t path[32768];
    DWORD length = GetModuleFileNameW(NULL, path, COUNT(path));
    if (!length || length >= COUNT(path)) return false;
    wchar_t *name = wcsrchr(path, L'\\');
    if (!name) return false;
    name[1] = 0;
    if (!SetCurrentDirectoryW(path)) return false;

    DWORD attr = GetFileAttributesW(L"mock-sd");
    if (attr != INVALID_FILE_ATTRIBUTES) {
        if (!(attr & FILE_ATTRIBUTE_DIRECTORY) || (attr & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
        seed_dbc();
        return true;
    }
    if (GetLastError() != ERROR_FILE_NOT_FOUND) return false;

    /* Publish only a complete card. MoveFile cannot replace an existing tree. */
    wchar_t stage[48];
    if (swprintf(stage, COUNT(stage), L".workbench-seed-%08lx-%08lx",
                 GetCurrentProcessId(), GetTickCount()) < 0) return false;
    if (!CreateDirectoryW(stage, NULL) || !SetCurrentDirectoryW(stage)) return false;
    bool ok = populate();
    if (!SetCurrentDirectoryW(path) || !ok || !MoveFileW(stage, L"mock-sd")) return false;
    seed_dbc();
    return true;
}
