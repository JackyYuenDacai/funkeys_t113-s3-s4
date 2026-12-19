#include "preferences.h"
#include <stdio.h>

struct controls preferences = DEFAULT_CONTROLS;
#ifdef WB_PC
void sound_play(int tone, int level) { (void)tone; (void)level; }
void sound_stop(void) {}
static int brightness = 50, volume = 50;
int picture_level(void) { return brightness; }
int adjust_control(enum action a)
{
    if (a == LOUDER || a == QUIETER) {
        volume += a == LOUDER ? 15 : -15;
        return volume = volume > 100 ? 100 : volume < 0 ? 0 : volume;
    }
    brightness += a == BRIGHTER ? 5 : -5;
    return brightness = brightness > 80 ? 80 : brightness < 20 ? 20 : brightness;
}
void preferences_load(void) {}
#else
void preferences_load(void) { controls_load(&preferences); }
#endif

int preference_rows(enum page page)
{
    return page == PAGE_GESTURES ? 1 + GESTURES : 5;
}

#define LINE(i, ...) snprintf(v->lines[i], WB_COLS, __VA_ARGS__)
void preference_view(struct view *v, enum page page, int row)
{
    static const char *const labels[] = {"3-finger swipe up", "3-finger swipe down", "2-finger pinch in", "2-finger pinch out"};
    static const char *const actions[] = {"Off", "System Menu", "Volume up", "Volume down",
                                         "Brighter", "Dimmer"};
    static const char *const tones[] = {"Off", "Tick", "Pop", "Chime"};
    v->selected = row;
    snprintf(v->hint, sizeof(v->hint), "Up/down Move    Left/right Change    B Back");
    if (page == PAGE_GESTURES) {
        snprintf(v->subtitle, sizeof(v->subtitle), "Tap to change what happens in the launcher and games");
        LINE(0, "System gestures");
        snprintf(v->cards[0].tag,sizeof v->cards[0].tag,"%s", preferences.enabled ? "On" : "Off");
        for (int i = 0; i < GESTURES; i++) {
            LINE(i+1, "%s", labels[i]);
            snprintf(v->cards[i+1].tag,sizeof v->cards[i+1].tag,"%s",actions[preferences.binding[i]]);
        }
        LINE(6, "Swipe or pinch, then lift all fingers.");
        LINE(7, "System Menu also works in games.");
    } else {
        snprintf(v->subtitle, sizeof(v->subtitle), "Tap to cycle through sounds and hear a preview");
        LINE(0, "Navigation");
        LINE(1, "Opening");
        LINE(2, "Effects level");
        snprintf(v->cards[0].tag,sizeof v->cards[0].tag,"%s", tones[preferences.move]);
        snprintf(v->cards[1].tag,sizeof v->cards[1].tag,"%s", tones[preferences.open]);
        snprintf(v->cards[2].tag,sizeof v->cards[2].tag,"%d%%", preferences.level*20);
        LINE(3, "Preview navigation");
        LINE(4, "Preview opening");
        LINE(6, "Set level to 0%% to mute menu sounds.");
        LINE(7, "Game audio keeps its own volume.");
    }
}

int preference_change(enum page page, int row, int direction)
{
    struct controls next = preferences;
    if (page == PAGE_GESTURES) {
        if (!row) next.enabled = !next.enabled;
        else next.binding[row-1] = (next.binding[row-1] + direction + ACTIONS) % ACTIONS;
    } else {
        if (row == 0) next.move = (next.move + direction + TONES) % TONES;
        if (row == 1) next.open = (next.open + direction + TONES) % TONES;
        if (row == 2) next.level = (next.level + direction + 6) % 6;
        if (row >= 3) return 0;
    }
#ifndef WB_PC
    int rc = controls_save(&next);
    if (rc) return rc;
#endif
    preferences = next;
    return 0;
}
