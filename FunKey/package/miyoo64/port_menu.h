/* Private SDL bridge. A game keeps running if Startup cannot open. */
#ifndef T113_PORT_MENU_H
#define T113_PORT_MENU_H

#include <errno.h>
#include <stdbool.h>
#include <sys/wait.h>
#include <unistd.h>
#include "gamepad.h"

struct port_menu {
    pid_t child;
    unsigned blocked;
    bool down, draining;
};

/* The overlay supervisor stops and resumes the port itself. Never wait
 * synchronously here: it may also be waiting for SDL_QUIT on exit. */
static void port_menu_poll(struct port_menu *menu)
{
    if (menu->child <= 0) return;
    pid_t done = waitpid(menu->child, NULL, WNOHANG);
    if (done > 0 || (done < 0 && errno == ECHILD)) {
        menu->child = 0;
        menu->draining = true;
    }
}

static unsigned port_menu_keys(struct port_menu *menu, unsigned keys)
{
    bool down = keys & (1u << PAD_MENU);
    if (down && !menu->down && !menu->child && !menu->draining) {
        pid_t pid = fork();
        if (!pid) {
            /* SDL may have other threads. Use only async-signal-safe calls
             * after fork and pass no glibc loader overrides to musl. */
            char *const argv[] = {"t113boy-startup", "--game-menu", NULL};
            char *const env[] = {"PATH=/usr/bin:/bin:/usr/sbin:/sbin", "HOME=/root", NULL};
            execve("/usr/bin/t113boy-startup", argv, env);
            _exit(127);
        }
        if (pid > 0) menu->child = pid;
    }
    menu->down = down;
    keys &= ~(1u << PAD_MENU);
    /* Send releases for gameplay buttons when opening. Each button used in
     * the overlay must be released before it can reach the game again. */
    if (menu->child || menu->draining)
        menu->blocked = keys;
    else
        menu->blocked &= keys;
    return keys & ~menu->blocked;
}

#endif
