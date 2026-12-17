#ifndef T113_SYSTEM_MENU_H
#define T113_SYSTEM_MENU_H
#include <sys/socket.h>
#include <sys/un.h>
/* Abstract socket goes away on close, including crashes. Bound only while
 * the launcher owns the screen, never while waiting for an emulator. */
static const struct sockaddr_un menu_addr = {AF_UNIX, "\0t113boy.system-menu"};
#endif
