#include "utilities.h"
#include "save_manager.h"
#include "catalog.h"
#include "rom_scan.h"
#include <stdio.h>
#include <string.h>

const char *const utility_names[] = {
    "Save manager", "Files", "ROM scan", "Storage", "Gallery", "Play timer", "Music", "Web browser"
};
#define SET(dst, ...) snprintf(dst, sizeof(dst), __VA_ARGS__)
static enum utility tool;
static uint32_t last_game, total;
void utility_played(uint32_t seconds) { last_game = seconds; total += seconds; }

#ifndef WB_PC
#include <gio/gio.h>
#include "appearance.h"
#include "controls.h"
#include "music.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef SD_ROOT
#define SD_ROOT "/mnt"
#endif

static GThread *task;
static gint done;
static GPtrArray *items;
static int pos, failed;
static char folder[1024], status[72], detail[64];
static uint16_t *preview;
static int width, height;
static int track;
static enum playback playback;
static bool local(void)
{
    struct stat root, sd;
    return !stat("/", &root) && !stat(SD_ROOT, &sd) && root.st_dev != sd.st_dev;
}

static bool suffix(const char *name, const char *ext)
{
    size_t len = strlen(name), n = strlen(ext);
    return len > n && !g_ascii_strcasecmp(name+len-n, ext);
}

static bool picture(const char *name)
{
    return suffix(name,".png") || suffix(name,".jpg") || suffix(name,".jpeg");
}

static void walk(const char *rel, int depth)
{
    g_autofree char *path = g_build_filename(SD_ROOT, rel, NULL);
    GDir *dir = g_dir_open(path, 0, NULL);
    if (!dir) { failed++; return; }
    const char *name;
    while ((name=g_dir_read_name(dir))) {
        if ((tool != FILES && name[0] == '.') || g_str_has_prefix(name, "._") || !g_utf8_validate(name,-1,NULL)) continue;
        if (!depth && (!strcmp(name, "Save backups") || !strcmp(name, "System Volume Information"))) continue;
        g_autofree char *sub = *rel ? g_build_filename(rel, name, NULL) : g_strdup(name);
        g_autofree char *file = g_build_filename(SD_ROOT, sub, NULL);
        struct stat st;
        if (lstat(file, &st) || strlen(file) >= sizeof(folder)) { failed++; continue; }
        if (S_ISDIR(st.st_mode)) {
            if (tool == FILES) g_ptr_array_add(items, g_strconcat(sub, "/", NULL));
            else if (depth < 16) walk(sub, depth+1);
            else failed++;
        } else if (S_ISREG(st.st_mode)) {
            if (tool == FILES || (tool == GALLERY && picture(name)) ||
                (tool == MUSIC && (suffix(name,".mp3") || suffix(name,".wav"))))
                g_ptr_array_add(items, g_strdup(sub));
        }
        if (items->len >= 4096) { failed++; break; }
    }
    g_dir_close(dir);
}

static int compare_paths(gconstpointer a, gconstpointer b)
{
    return g_ascii_strcasecmp(*(char *const *)a, *(char *const *)b);
}

static gpointer read_sd(gpointer unused)
{
    (void)unused;
    failed = 0;
    if (!local()) SET(status, "SD data unavailable");
    else if (tool == ROM_SCAN) {
        size_t count = 0;
        for (int i=0; i<wb_system_count; i++) {
            struct rom_list list = {0};
            int rc = rom_scan(&list, wb_systems[i].dir, i, wb_rom_matches);
            count += list.count;
            g_ptr_array_add(items, g_strdup_printf("%-23s  %zu%s", wb_systems[i].name,
                list.count, list.truncated ? "+" : rc ? " (missing)" : ""));
            rom_free(&list);
        }
        SET(status, "%zu matching files across %d systems", count, wb_system_count);
    } else {
        walk(tool == GALLERY ? "Gallery" : tool == MUSIC ? "Music" : folder,0);
        g_ptr_array_sort(items, compare_paths);
        SET(status, "%u %s%s", items->len, tool == GALLERY ? "images in Gallery/" : tool == MUSIC ? "tracks in Music/" : "items",
            failed ? "   Partial list" : "");
        if (!items->len && (tool == GALLERY || tool == MUSIC))
            SET(status, "%s", tool == MUSIC ? "Add MP3 or WAV files to Music/" : "Add JPG or PNG files to Gallery/");
    }
    g_atomic_int_set(&done,1);
    return NULL;
}

static void load(void)
{
    pos = 0;
    detail[0] = 0;
    g_ptr_array_set_size(items,0);
    g_atomic_int_set(&done,0);
    task = g_thread_new("sd", read_sd, NULL);
}

static void open_picture(const char *path)
{
    SET(detail,"Cannot open image");
    int fd = open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if (fd < 0) return;
    struct stat st;
    bool ok = !fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= 16*1024*1024;
    g_autoptr(GMappedFile) file = ok ? g_mapped_file_new_from_fd(fd,FALSE,NULL) : NULL;
    close(fd);
    if (!file) return;
    preview = decode_picture((unsigned char *)g_mapped_file_get_contents(file),
                             g_mapped_file_get_length(file), &width, &height);
    if (preview) detail[0] = 0;
}

static void play_track(int index)
{
    g_autofree char *path = g_build_filename(SD_ROOT, items->pdata[index], NULL);
    sound_stop();
    detail[0] = 0;
    pos = index;
    if (music_start(path)) {
        track = pos;
        playback = PLAYING;
    } else {
        track = -1;
        playback = STOPPED;
        SET(detail,"Cannot start audio player");
    }
}

static void toggle_track(void)
{
    if (track < 0) play_track(pos);
    else {
        music_toggle();
        playback = playback == PAUSED ? PLAYING : PAUSED;
    }
}

void utility_open(enum utility item)
{
    tool = item;
    track = -1;
    playback = STOPPED;
    if (tool == SAVE_BACKUP) { save_manager_open(); return; }
    folder[0] = detail[0] = status[0] = 0;
    pos = 0;
    items = g_ptr_array_new_with_free_func(g_free);
    if (item != PLAY_TIMER) load();
}

void utility_close(void)
{
    if (tool == SAVE_BACKUP) { save_manager_close(); return; }
    if (tool == MUSIC) music_stop();
    if (task) { g_thread_join(task); task = NULL; }
    g_clear_pointer(&preview,g_free);
    g_clear_pointer(&items,g_ptr_array_unref);
}

bool utility_busy(void)
{
    return task || tool==SAVE_BACKUP || (tool==MUSIC && playback==PLAYING);
}

bool utility_tick(void)
{
    if (tool == SAVE_BACKUP) return save_manager_tick();
    if (tool == MUSIC && track >= 0) {
        playback = music_poll();
        if (playback == PLAYING || playback == PAUSED) return false;
        if (playback == FINISHED && track+1 < (int)items->len) play_track(track+1);
        else {
            if (playback == PLAY_FAILED) SET(detail,"Cannot play track. Check audio or file.");
            track = -1;
        }
        return true;
    }
    if (!task || !g_atomic_int_get(&done)) return false;
    g_thread_join(task);
    task = NULL;
    return true;
}

bool utility_key(enum key k)
{
    if (tool == SAVE_BACKUP) return save_manager_key(k);
    if (task) return false;
    if (preview) {
        if (k == WB_B || k == WB_A) g_clear_pointer(&preview,g_free);
        return false;
    }
    if (k == WB_B) {
        if (!*folder) return true;
        char *slash = strrchr(folder,'/');
        if (slash) *slash=0; else folder[0]=0;
        load();
        return false;
    }
    int n = items->len;
    if (tool == MUSIC && n && (k == WB_LEFT || k == WB_RIGHT)) {
        int start = track < 0 ? pos : track;
        play_track((start + (k == WB_RIGHT ? 1 : n-1)) % n);
    } else if (tool == MUSIC && n && k == WB_A) {
        if (pos == track) toggle_track();
        else play_track(pos);
    } else if (k == WB_A && tool == ROM_SCAN) load();
    else if (k == WB_A && n) {
        const char *name = items->pdata[pos];
        if (g_str_has_suffix(name,"/")) {
            g_strlcpy(folder,name,sizeof(folder));
            folder[strlen(folder)-1]=0;
            load();
        } else {
            g_autofree char *path = g_build_filename(SD_ROOT,name,NULL);
            if (picture(path)) open_picture(path);
            else {
                struct stat st;
                if (!stat(path,&st)) SET(detail,"%lld bytes    Read only",(long long)st.st_size);
            }
        }
    } else if (n) {
        int step = k == WB_UP ? -1 : k == WB_DOWN ? 1 : k == WB_LEFT ? -WB_ROWS : k == WB_RIGHT ? WB_ROWS : 0;
        pos = CLAMP(pos + step,0,n-1);
        detail[0]=0;
    }
    return false;
}

void utility_tap(int row)
{
    if (tool == SAVE_BACKUP) { save_manager_tap(row); return; }
    if (task || preview || row < 0) return;
    if (tool == MUSIC && row < MUSIC_FIRST) {
        if (!items->len) return;
        if (row == 1) toggle_track();
        else utility_key(row == 0 ? WB_LEFT : WB_RIGHT);
        return;
    }
    int first = tool == MUSIC ? MUSIC_FIRST : 0, rows = WB_ROWS-first;
    int index = pos/rows*rows + row-first;
    if (index >= (int)items->len) return;
    pos = index;
    utility_key(WB_A);
}

void utility_view(struct view *v)
{
    if (tool == SAVE_BACKUP) { save_manager_view(v); return; }
    SET(v->title, "%s", utility_names[tool]);
    if (task) { SET(v->subtitle, "Working on SD data..."); return; }
    SET(v->subtitle, "%s", status);
    if (tool == PLAY_TIMER) {
        SET(v->subtitle, "Games played since launcher startup");
        SET(v->lines[0], "Last game   %uh %02um %02us", last_game/3600,last_game/60%60,last_game%60);
        SET(v->lines[1], "Total       %uh %02um %02us", total/3600,total/60%60,total%60);
    } else if (preview) {
        v->image = preview;
        v->width = width; v->height = height;
        SET(v->hint, "B Back to list");
    } else {
        if (*folder) SET(v->subtitle, "/%.64s",folder);
        int first = tool == MUSIC ? MUSIC_FIRST : 0, rows = WB_ROWS-first;
        int base = pos/rows*rows;
        if (tool == MUSIC) {
            v->music = true;
            v->playing = playback == PLAYING;
            v->track = track >= base && track < base+rows ? first + track-base : -1;
            const char *name = track >= 0 ? items->pdata[track] : NULL;
            if (name) {
                SET(v->subtitle, "%s   %d / %u", v->playing ? "Playing" : "Paused", track+1, items->len);
                g_strlcpy(v->lines[0], strrchr(name,'/')+1, WB_COLS);
                while (!g_utf8_validate(v->lines[0],-1,NULL)) v->lines[0][strlen(v->lines[0])-1]=0;
            } else SET(v->lines[0], "%s", items->len ? "Choose a track" : "Music/");
        }
        for (int i=first; i<WB_ROWS; i++) {
            int k = base+i-first;
            if (k >= (int)items->len) break;
            const char *s = items->pdata[k];
            if (*folder) s += strlen(folder)+1;
            if (tool == GALLERY) s += strlen("Gallery/");
            if (tool == MUSIC) s += strlen("Music/");
            SET(v->lines[i],"%.60s",s);
            while (*v->lines[i] && !g_utf8_validate(v->lines[i],-1,NULL))
                v->lines[i][strlen(v->lines[i])-1]=0;
        }
        if (items->len) v->selected = first + pos % rows;
        SET(v->hint, "%s", *detail ? detail : tool == MUSIC ? "A Play / pause     Left / right Skip     B Stop and back" : "Left / right pages     B Back");
    }
}
#else
void utility_open(enum utility item) { tool = item; if (tool == SAVE_BACKUP) save_manager_open(); }
void utility_close(void) { if (tool == SAVE_BACKUP) save_manager_close(); }
bool utility_busy(void) { return tool==MUSIC || tool==SAVE_BACKUP; }
bool utility_tick(void) { return tool == SAVE_BACKUP && save_manager_tick(); }
bool utility_key(enum key key) { return tool == SAVE_BACKUP ? save_manager_key(key) : key == WB_B; }
void utility_tap(int row) { if (tool == SAVE_BACKUP) save_manager_tap(row); }
void utility_view(struct view *v)
{
    if (tool == SAVE_BACKUP) { save_manager_view(v); return; }
    SET(v->title,"%s",utility_names[tool]);
    if (tool == MUSIC) {
        v->music = true;
        v->track = v->selected = MUSIC_FIRST;
        v->playing = true;
        SET(v->subtitle, "Playing   1 / 2");
        SET(v->lines[0], "Night Drive.mp3");
        SET(v->lines[MUSIC_FIRST], "Night Drive.mp3");
        SET(v->lines[MUSIC_FIRST+1], "Seaside.wav");
    } else SET(v->subtitle,"SD utilities run on the handheld");
}
#endif
