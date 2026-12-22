#ifndef WB_USB_EXPLORER_H
#define WB_USB_EXPLORER_H

#include "wb.h"

/* Read-only USB inventory. No device nodes are opened or claimed. */
void usb_explorer_enter(void);
void usb_explorer_leave(void);
bool usb_explorer_key(enum key key);
bool usb_explorer_tap(int row);
bool usb_explorer_tick(uint32_t now_ms);
bool usb_explorer_busy(void);
void usb_explorer_view(struct view *v);

#endif
