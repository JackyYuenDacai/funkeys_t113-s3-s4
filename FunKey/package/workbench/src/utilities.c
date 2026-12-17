#include "utilities.h"
#include "catalog.h"
#include "rom_scan.h"
#include <stdio.h>
#include <string.h>

const char *const utility_names[] = {
    "Save backup", "Files", "ROM scan", "Storage", "Gallery", "Play timer", "Boot mode", "Diagnostics"
};
#define SET(dst, ...) snprintf(dst, sizeof(dst), __VA_ARGS__)
static enum utility tool;
static uint32_t last_game, total;
void utility_played(uint32_t seconds) { last_game = seconds; total += seconds; }

#ifndef WB_PC
#include <gio/gio.h>
#include <png.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef SD_ROOT
#define SD_ROOT "/mnt"
#endif

static GThread *task;
static gint done;
static GPtrArray *items;
static int pos, copied, failed;
static char folder[1024], status[72], detail[64];
static uint16_t *preview;
static int width, height;
static bool backup_started;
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

static bool is_save(const char *name)
{
    const char *ext = strrchr(name, '.');
    if (!ext) return false;
    static const char *types[] = {".sav",".srm",".mcd",".mcr",".rtc",".dsv",".eep",".fcs",".frz",".sra",".fla",".brm"};
    for (size_t i=0; i<G_N_ELEMENTS(types); i++) if (suffix(name, types[i])) return true;
    if (!g_ascii_strncasecmp(ext, ".state", 6)) ext += 6;
    else if (!g_ascii_strncasecmp(ext, ".st", 3) && g_ascii_isdigit(ext[3])) ext += 3;
    else return false;
    return strspn(ext, "0123456789") == strlen(ext);
}

static void walk(const char *rel, int depth, const char *backup)
{
    g_autofree char *path = g_build_filename(SD_ROOT, rel, NULL);
    GDir *dir = g_dir_open(path, 0, NULL);
    if (!dir) { failed++; return; }
    const char *name;
    while ((name=g_dir_read_name(dir))) {
        if (g_str_has_prefix(name, "._") || !g_utf8_validate(name,-1,NULL)) continue;
        if (!depth && (!strcmp(name, "Save backups") || !strcmp(name, "System Volume Information"))) continue;
        g_autofree char *sub = *rel ? g_build_filename(rel, name, NULL) : g_strdup(name);
        g_autofree char *file = g_build_filename(SD_ROOT, sub, NULL);
        struct stat st;
        if (lstat(file, &st) || strlen(file) >= sizeof(folder)) { failed++; continue; }
        if (S_ISDIR(st.st_mode)) {
            if (tool == FILES) g_ptr_array_add(items, g_strconcat(sub, "/", NULL));
            else if (depth < 16) walk(sub, depth+1, backup);
            else failed++;
        } else if (S_ISREG(st.st_mode)) {
            if (backup && is_save(name)) {
                g_autofree char *dest = g_build_filename(backup, sub, NULL);
                g_autofree char *parent = g_path_get_dirname(dest);
                g_autoptr(GFile) src = g_file_new_for_path(file);
                g_autoptr(GFile) dst = g_file_new_for_path(dest);
                if (g_mkdir_with_parents(parent, 0700) ||
                    !g_file_copy(src,dst,G_FILE_COPY_NONE,NULL,NULL,NULL,NULL)) failed++;
                else copied++;
            } else if (tool == FILES || (tool == GALLERY && suffix(name, ".png")))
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
    copied = failed = 0;
    if (!local()) SET(status, "SD data unavailable");
    else if (tool == SAVE_BACKUP) {
        char dest[] = SD_ROOT "/Save backups/Session-XXXXXX";
        if (g_mkdir_with_parents(SD_ROOT "/Save backups", 0700) || !g_mkdtemp(dest))
            SET(status, "Could not create backup directory");
        else {
            walk("",0,dest);
            sync();
            SET(status, "%d copied, %d skipped    %s", copied, failed, strrchr(dest,'/')+1);
        }
    } else if (tool == ROM_SCAN) {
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
        walk(folder,0,NULL);
        g_ptr_array_sort(items, compare_paths);
        SET(status, "%u %s%s", items->len, tool == GALLERY ? "PNG images" : "items",
            failed ? "   Partial list" : "");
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

/* Decode only bounded PNGs. Keep a single RGB565 preview at display size. */
static void open_png(const char *path)
{
    png_image img = {.version = PNG_IMAGE_VERSION};
    SET(detail,"Cannot open PNG");
    if (!png_image_begin_read_from_file(&img,path)) { png_image_free(&img); return; }
    if (!img.width || !img.height || img.width > 4096 || img.height > 4096 ||
        img.width * img.height > 4194304) { png_image_free(&img); return; }
    img.format = PNG_FORMAT_RGBA;
    g_autofree unsigned char *pixels = g_malloc(PNG_IMAGE_SIZE(img));
    if (png_image_finish_read(&img,NULL,pixels,0,NULL)) {
        double scale = MIN(1000.0/img.width, 800.0/img.height);
        width = MAX(1,(int)(img.width*scale));
        height = MAX(1,(int)(img.height*scale));
        preview = g_new(uint16_t,width*height);
        for (int y=0; y<height; y++) for (int x=0; x<width; x++) {
            unsigned char *p = pixels+4*((y*img.height/height)*img.width + x*img.width/width);
            preview[y*width+x] = p[3]<128 ? 0x0865 : (p[0]>>3)<<11 | (p[1]>>2)<<5 | (p[2]>>3);
        }
        detail[0] = 0;
    }
    png_image_free(&img);
}

void utility_open(enum utility item)
{
    tool = item;
    folder[0] = detail[0] = status[0] = 0;
    backup_started = false;
    pos = 0;
    items = g_ptr_array_new_with_free_func(g_free);
    if (item != SAVE_BACKUP && item != PLAY_TIMER) load();
}

void utility_close(void)
{
    if (task) { g_thread_join(task); task = NULL; }
    g_clear_pointer(&preview,g_free);
    g_clear_pointer(&items,g_ptr_array_unref);
}

bool utility_tick(void)
{
    if (!task || !g_atomic_int_get(&done)) return false;
    g_thread_join(task);
    task = NULL;
    return true;
}

bool utility_key(enum key k)
{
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
    if (k == WB_A && tool == SAVE_BACKUP && !backup_started) { backup_started = true; load(); }
    else if (k == WB_A && tool == ROM_SCAN) load();
    else if (k == WB_A && n) {
        const char *name = items->pdata[pos];
        if (g_str_has_suffix(name,"/")) {
            g_strlcpy(folder,name,sizeof(folder));
            folder[strlen(folder)-1]=0;
            load();
        } else {
            g_autofree char *path = g_build_filename(SD_ROOT,name,NULL);
            if (suffix(path,".png")) open_png(path);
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
    if (task || preview || row < 0) return;
    int index = pos/WB_ROWS*WB_ROWS + row;
    if (index >= (int)items->len && !(row == 0 && tool == SAVE_BACKUP)) return;
    pos = index;
    utility_key(WB_A);
}

void utility_view(struct view *v)
{
    SET(v->title, "%s", utility_names[tool]);
    if (task) { SET(v->subtitle, "Working on SD data..."); return; }
    SET(v->subtitle, "%s", status);
    if (tool == SAVE_BACKUP) {
        if (!backup_started) {
            SET(v->lines[0], "Back up saves and states");
            SET(v->lines[2], "Copies to /mnt/Save backups on this SD.");
            v->selected = 0;
        } else SET(v->lines[0], "B  Return to Utilities");
    } else if (tool == PLAY_TIMER) {
        SET(v->subtitle, "Games played since launcher startup");
        SET(v->lines[0], "Last game   %uh %02um %02us", last_game/3600,last_game/60%60,last_game%60);
        SET(v->lines[1], "Total       %uh %02um %02us", total/3600,total/60%60,total%60);
    } else if (preview) {
        v->image = preview;
        v->width = width; v->height = height;
        SET(v->hint, "B Back to list");
    } else {
        if (*folder) SET(v->subtitle, "/%.64s",folder);
        for (int i=0; i<WB_ROWS; i++) {
            int k = pos/WB_ROWS*WB_ROWS+i;
            if (k >= (int)items->len) break;
            const char *s = items->pdata[k];
            if (*folder) s += strlen(folder)+1;
            if (tool == GALLERY && strrchr(s,'/')) s = strrchr(s,'/')+1;
            SET(v->lines[i],"%.60s",s);
            while (*v->lines[i] && !g_utf8_validate(v->lines[i],-1,NULL))
                v->lines[i][strlen(v->lines[i])-1]=0;
        }
        if (items->len) v->selected = pos % WB_ROWS;
        SET(v->hint, "%s", *detail ? detail : "Left / right pages     B Back");
    }
}
#else
void utility_open(enum utility item) { tool = item; }
void utility_close(void) {}
bool utility_tick(void) { return false; }
bool utility_key(enum key key) { return key == WB_B; }
void utility_tap(int row) { (void)row; }
void utility_view(struct view *v)
{
    SET(v->title,"%s",utility_names[tool]);
    SET(v->subtitle,"SD utilities run on the handheld");
}
#endif
