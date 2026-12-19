#ifndef WB_CONTROLLER_H
#define WB_CONTROLLER_H

#include "wb.h"

enum controller_button {
    CTRL_A, CTRL_B, CTRL_START, CTRL_MENU, CTRL_X, CTRL_Y, CTRL_L, CTRL_R,
    CTRL_SELECT, CTRL_L2, CTRL_R2, CTRL_BUTTONS
};

void controller_init(void);
void controller_enter(void);
void controller_leave(void);
bool controller_key(enum key key);
void controller_tap(int row);
bool controller_tick(void);
void controller_view(struct view *v);

/* The FD identifies a live input. The fingerprint identifies its saved profile. */
void controller_attach(int fd, uint32_t fingerprint, const char *name, unsigned buttons,
                       bool onboard, bool stick);
void controller_detach(int fd);
void controller_button_down(int fd, enum controller_button button);
/* External axes are normalized to -1000..1000. The optional PMHID stick
 * provides unsigned raw samples and is disabled until explicitly calibrated. */
int controller_axis(int fd, int axis, int value);
bool controller_needs_raw(int fd);
void controller_raw_lost(int fd);
#ifdef WB_PC
void controller_demo_button(char letter);
#endif
#endif
