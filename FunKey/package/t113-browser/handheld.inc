/* T113Boy interface for NetSurf's framebuffer frontend. Included from gui.c
 * to share its window list, redraw scheduler and scroll implementation. */
#include "panel.h"
#include "utils/utf8.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include <ctype.h>
#include <strings.h>
#include <sys/param.h>

#define START_PAGE "file:///usr/share/t113-browser/home.html"
static struct {
    enum { BROWSING, ADDRESS, FIELD } focus;
    bool physical, keyboard, shift, symbols, dirty, pointer;
    int x, y, lift;
    char url[2048], input[2048];
    size_t cursor;
    FT_Library library;
    FT_Face font, fallback;
} ui = {.dirty = true, .x = WIDTH/2, .y = HEIGHT/2};

static void dismiss(void)
{
    ui.focus = BROWSING;
    ui.keyboard = ui.shift = ui.symbols = false;
    ui.lift = 0;
    ui.dirty = true;
}

/* The only entry point for opening the keyboard is a completed click. */
static void focus_entry(bool address, int y)
{
    ui.focus = address ? ADDRESS : FIELD;
    ui.keyboard = !ui.physical;
    if (address) {
        ui.input[0] = 0;
        ui.cursor = 0;
    } else if (ui.keyboard && y > KEY_TOP-40) {
        ui.lift = MIN(HEIGHT-KEY_TOP, y - KEY_TOP + 40);
    }
    ui.dirty = true;
}

static void navigate(const char *target)
{
    nsurl *url;
    if (nsurl_create(target, &url) == NSERROR_OK) {
        browser_window_navigate(window_list->bw, url, NULL, BW_NAVIGATE_HISTORY,
                                NULL, NULL, NULL);
        nsurl_unref(url);
    }
}

static void submit(void)
{
    char target[sizeof(ui.input)*3+80];
    const char *q = ui.input;
    while (*q == ' ') ++q;
    dismiss();
    if (!*q) return;
    if (!strncasecmp(q, "https://", 8) || !strncasecmp(q, "http://", 7)) {
        navigate(q);
    } else if (!strchr(q, ' ') && (strchr(q, '.') || !strcmp(q, "localhost"))) {
        snprintf(target, sizeof(target), "https://%s", q);
        navigate(target);
    } else {
        size_t n = snprintf(target, sizeof(target), "https://html.duckduckgo.com/html/?q=");
        for (; *q; ++q)
            n += snprintf(target+n, sizeof(target)-n, "%%%02X", (unsigned char)*q);
        navigate(target);
    }
}

static void type_key(int key)
{
    ui.dirty = true;
    if (ui.focus == FIELD) {
        browser_window_key_press(window_list->bw, key);
        return;
    }
    if (ui.focus != ADDRESS) return;
    size_t len = strlen(ui.input), pos = ui.cursor;
    if (key == NS_KEY_NL) submit();
    else if (key == NS_KEY_LEFT && pos) --ui.cursor;
    else if (key == NS_KEY_RIGHT && pos < len) ++ui.cursor;
    else if (key == NS_KEY_DELETE_LEFT && pos)
        memmove(ui.input + --ui.cursor, ui.input + pos, len-pos+1);
    else if (key == NS_KEY_DELETE_RIGHT && pos < len)
        memmove(ui.input+pos, ui.input+pos+1, len-pos);
    else if (key >= 32 && key <= 126 && len+1 < sizeof(ui.input)) {
        memmove(ui.input+pos+1, ui.input+pos, len-pos+1);
        ui.input[ui.cursor++] = key;
    }
}

static uint16_t canvas[HEIGHT][WIDTH];
enum { NIGHT = 0x10e5, SLATE = 0x2229, BRIGHT = 0xffff, MINTY = 0x77b7, PALE = 0xb65e };

static void box(int x, int y, int w, int h, uint16_t color)
{
    for (int j = MAX(0, y); j < MIN(HEIGHT, y+h); ++j)
        for (int i = MAX(0, x); i < MIN(WIDTH, x+w); ++i)
            canvas[j][i] = color;
}

static FT_Face label_font(uint32_t ch)
{
    if (ui.fallback && ch > 127 && !FT_Get_Char_Index(ui.font, ch))
        return ui.fallback;
    return ui.font;
}

static void label(int x, int y, int w, const char *text, int size, uint16_t color, bool center)
{
    FT_Set_Pixel_Sizes(ui.font, 0, size);
    if (ui.fallback) FT_Set_Pixel_Sizes(ui.fallback, 0, size);
    int right = x+w;
    size_t len = strlen(text);
    if (center) {
        int length = 0;
        for (size_t i = 0; i < len; i = utf8_next(text, len, i)) {
            uint32_t ch = utf8_to_ucs4(text+i, len-i);
            FT_Face face = label_font(ch);
            if (!FT_Load_Char(face, ch, FT_LOAD_DEFAULT))
                length += face->glyph->advance.x >> 6;
        }
        x += MAX(0, (w-length)/2);
    }
    for (size_t i = 0; i < len && x < right; i = utf8_next(text, len, i)) {
        uint32_t ch = utf8_to_ucs4(text+i, len-i);
        FT_Face face = label_font(ch);
        if (FT_Load_Char(face, ch, FT_LOAD_RENDER)) continue;
        FT_GlyphSlot g = face->glyph;
        for (unsigned j = 0; j < g->bitmap.rows; j++) {
            int py = y + size*3/8 - g->bitmap_top + (int)j;
            if (py < 0 || py >= HEIGHT) continue;
            for (unsigned i = 0; i < g->bitmap.width; i++) {
                int px = x + g->bitmap_left + (int)i;
                if (px < 0 || px >= right || px >= WIDTH) continue;
                unsigned a = g->bitmap.buffer[j*g->bitmap.pitch+i] >> 3;
                uint32_t from = canvas[py][px], to = color;
                from = (from | from << 16) & 0x07e0f81f;
                to = (to | to << 16) & 0x07e0f81f;
                uint32_t c = (from + (((to-from)*a) >> 5)) & 0x07e0f81f;
                canvas[py][px] = c | (c >> 16);
            }
        }
        x += g->advance.x >> 6;
    }
}

enum { SHIFT_KEY = 256, SYMBOL_KEY, HIDE_KEY };
static int keyboard_layout(int tap_x, int tap_y)
{
    static const char *const letters[] = {"1234567890","qwertyuiop","asdfghjkl","zxcvbnm"};
    static const char *const symbols[] = {"!@#$%^&*()","-_=+[]{}<>",";:'\"~`|\\?","/.,:?!@"};
    static const char *const extras[] = {"123", "/", "Space", ".", "Hide", "Enter"};
    static const int codes[] = {SYMBOL_KEY, '/', ' ', '.', HIDE_KEY, NS_KEY_NL};
    for (int r = 0; r < 5; ++r) {
        int columns = r < 3 ? 10 : r == 3 ? 9 : 6;
        for (int i = 0; i < columns; ++i) {
            int x = WIDTH*i/columns, w = WIDTH*(i+1)/columns - x;
            int y = KEY_TOP + r*48;
            char key[2] = {0,0};
            const char *name = key;
            int code;
            if (r == 4) {
                code = codes[i];
                name = i == 0 ? (ui.symbols ? "ABC" : "#+=") : extras[i];
            } else if (r == 3 && i == 0) {
                code = SHIFT_KEY; name = "Shift";
            } else if (r == 3 && i == 8) {
                code = NS_KEY_DELETE_LEFT; name = "Del";
            } else if (r == 2 && i == 9) {
                code = ','; name = ",";
            } else {
                code = (ui.symbols ? symbols : letters)[r][i - (r == 3)];
                key[0] = code = ui.shift ? toupper(code) : code;
            }
            if (tap_x >= 0) {
                if (tap_x >= x && tap_x < x+w && tap_y >= y && tap_y < y+48)
                    return code;
                continue;
            }
            bool accent = (code == SHIFT_KEY && ui.shift) || code == NS_KEY_NL;
            box(x+2,y+2,w-4,44,accent ? MINTY : SLATE);
            label(x,y+23,w,name,strlen(name) > 1 ? 16 : 21,accent ? NIGHT : BRIGHT,true);
        }
    }
    return 0;
}

static void present(void)
{
    const char *const nav[] = {"Back", "Next", "Home", "Reload",
        nsoption_bool(enable_javascript) ? "JS on" : "JS off", "Exit"};
    uint8_t *pixels;
    int stride;
    nsfb_get_buffer(fbtk_get_nsfb(fbtk), &pixels, &stride);
    int end = ui.keyboard ? KEY_TOP : HEIGHT;
    for (int y = BAR; y < end; ++y)
        memcpy(canvas[y], pixels+(y-BAR+ui.lift)*stride, sizeof(canvas[y]));
    box(0,0,WIDTH,BAR,NIGHT);
    for (int i = 0; i < 6; ++i) {
        box(i*90+3,3,84,34,SLATE);
        label(i*90,19,90,nav[i],16,i == 5 ? MINTY : BRIGHT,true);
    }
    bool editing = ui.focus == ADDRESS;
    box(3,41,534,36,editing ? MINTY : SLATE);
    const char *url = !strcmp(ui.url, START_PAGE) ? "Search or enter a web address" : ui.url;
    if (editing) {
        char line[sizeof(ui.input)+1];
        size_t start = ui.cursor;
        int width = 0;
        FT_Set_Pixel_Sizes(ui.font, 0, 16);
        while (start && !FT_Load_Char(ui.font, (unsigned char)ui.input[start-1], FT_LOAD_DEFAULT)) {
            width += ui.font->glyph->advance.x >> 6;
            if (width > 440) break;
            --start;
        }
        snprintf(line, sizeof(line), "%.*s|%s", (int)(ui.cursor-start), ui.input+start, ui.input+ui.cursor);
        label(13,58,452,line,16,NIGHT,false);
        label(470,58,60,"Go",17,NIGHT,true);
    } else label(13,58,508,url,16,PALE,false);
    if (ui.keyboard) {
        box(0,KEY_TOP,WIDTH,HEIGHT-KEY_TOP,NIGHT);
        keyboard_layout(-1,-1);
    }
    if (ui.pointer) {
        box(ui.x-8,ui.y-2,17,5,NIGHT);
        box(ui.x-2,ui.y-8,5,17,NIGHT);
        box(ui.x-7,ui.y-1,15,3,MINTY);
        box(ui.x-1,ui.y-7,3,15,MINTY);
    }
    panel_show(canvas);
    ui.dirty = false;
}

static void tap(int x, int y)
{
    struct gui_window *g = window_list;
    struct browser_window *bw = g->bw;
    ui.dirty = true;
    if (ui.keyboard && y >= KEY_TOP) {
        int code = keyboard_layout(x,y);
        if (code == SHIFT_KEY) ui.shift = !ui.shift;
        else if (code == SYMBOL_KEY) ui.symbols = !ui.symbols;
        else if (code == HIDE_KEY) dismiss();
        else if (code) { type_key(code); ui.shift = false; }
        return;
    }
    if (y < 40) {
        dismiss();
        switch (x/90) {
        case 0: if (browser_window_back_available(bw)) browser_window_history_back(bw,false); break;
        case 1: if (browser_window_forward_available(bw)) browser_window_history_forward(bw,false); break;
        case 2: navigate(START_PAGE); break;
        case 3: browser_window_reload(bw,true); break;
        case 4:
            nsoption_set_bool(enable_javascript, !nsoption_bool(enable_javascript));
            break;
        case 5: fb_complete = true; break;
        }
    } else if (y < BAR) {
        if (ui.focus == ADDRESS && x >= 470) submit();
        else if (ui.focus != ADDRESS) { dismiss(); focus_entry(true,y); }
        else ui.keyboard = !ui.physical;
    } else {
        y += ui.lift;
        dismiss();
        if (x >= fbtk_get_width(g->browser) || y-BAR >= fbtk_get_height(g->browser)) return;
        struct browser_widget_s *view = fbtk_get_userpw(g->browser);
        int dx = x + view->scrollx, dy = y - BAR + view->scrolly;
        struct browser_window_features hit;
        bool text = browser_window_get_features(bw, dx, dy, &hit) == NSERROR_OK &&
                    hit.form_features == CTX_FORM_TEXT;
        browser_window_mouse_click(bw, BROWSER_MOUSE_PRESS_1, dx, dy);
        browser_window_mouse_click(bw, BROWSER_MOUSE_CLICK_1, dx, dy);
        int cx, cy, h;
        if (text && g == window_list && fbtk_get_caret(g->browser, &cx, &cy, &h) && h > 0 &&
            (browser_window_get_editor_flags(bw) & BW_EDITOR_CAN_PASTE))
            focus_entry(false,y);
    }
}

static void dispatch(struct action_event e)
{
    if (e.action == KEYBOARD) {
        ui.physical = e.x != 0;
        if (ui.physical) {
            ui.keyboard = ui.symbols = ui.shift = false;
            ui.lift = 0;
            ui.dirty = true;
        }
        return;
    }
    if (e.action == QUIT_KEY) fb_complete = true;
    if (!window_list) return;
    switch (e.action) {
    case BACK_KEY:
        if (ui.focus != BROWSING) dismiss();
        else if (browser_window_back_available(window_list->bw)) tap(10,10);
        else fb_complete = true;
        break;
    case TYPE: type_key(e.x); break;
    case TAP: ui.pointer = false; tap(e.x,e.y); break;
    case SELECT_KEY: tap(ui.x,ui.y); break;
    case MOVE:
        ui.pointer = ui.dirty = true;
        ui.x = MAX(0, MIN(WIDTH-1, ui.x+e.x*12));
        ui.y = MAX(0, MIN(HEIGHT-1, ui.y+e.y*12));
        break;
    case SCROLL: {
        if (ui.keyboard && e.origin >= KEY_TOP) break;
        int w = 0, h = 0;
        browser_window_get_extents(window_list->bw, true, &w, &h);
        if (e.x && w > fbtk_get_width(window_list->browser)) widget_scroll_x(window_list,e.x,false);
        if (e.y && h > fbtk_get_height(window_list->browser)) widget_scroll_y(window_list,e.y,false);
        break;
    }
    default: break;
    }
}

static void framebuffer_run(void)
{
    if (FT_Init_FreeType(&ui.library) ||
        FT_New_Face(ui.library, NETSURF_FB_FONTPATH "/DejaVuSans.ttf", 0, &ui.font))
        die("Cannot open interface font");
    FT_New_Face(ui.library, NETSURF_FB_FONTPATH "/../droid/DroidSansFallbackFull.ttf",
                0, &ui.fallback);
    while (!fb_complete) {
        int timeout = schedule_run();
        if (ui.dirty || fbtk_get_redraw_pending(fbtk)) timeout = 0;
        struct action_event event;
        if (panel_next(timeout, &event)) dispatch(event);
        bool redraw = fbtk_get_redraw_pending(fbtk);
        fbtk_redraw(fbtk);
        if (redraw || ui.dirty) present();
    }
    if (ui.fallback) FT_Done_Face(ui.fallback);
    FT_Done_Face(ui.font);
    FT_Done_FreeType(ui.library);
}
