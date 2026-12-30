#ifndef T113BOY_DS4_USB_H
#define T113BOY_DS4_USB_H

#include <stdbool.h>

/* Scan once per service tick. Return a MAC only for one unambiguous USB
 * controller. The second call reports presence from the same scan, even
 * for an unreadable controller or multiple attached pads. */
bool ds4_usb_address(char address[18]);
bool ds4_usb_attached(void);
#endif
