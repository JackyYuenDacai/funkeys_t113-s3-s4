/* Standalone Linux test. Exercise the real fork/wait path, without opening
 * Startup, accessing game files or requiring an SDL framebuffer. */
#undef NDEBUG
#include <assert.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int ready[2], finish[2];

static int check_exec(const char *path, char *const argv[], char *const env[])
{
    assert(!strcmp(path, "/usr/bin/t113boy-startup"));
    assert(!strcmp(argv[0], "t113boy-startup"));
    assert(!strcmp(argv[1], "--game-menu") && !argv[2]);
    for (int i = 0; env[i]; ++i) {
        assert(strncmp(env[i], "LD_PRELOAD=", 11));
        assert(strncmp(env[i], "LD_LIBRARY_PATH=", 16));
    }
    char byte = 'R';
    assert(write(ready[1], &byte, 1) == 1);
    assert(read(finish[0], &byte, 1) == 1);
    _exit(0);
}

#define execve check_exec
#include "../port_menu.h"

int main(void)
{
    alarm(5);
    assert(pipe(ready) == 0 && pipe(finish) == 0);
    assert(!setenv("LD_PRELOAD", "private-preload", 1));
    assert(!setenv("LD_LIBRARY_PATH", "/private-runtime", 1));

    struct port_menu menu = {0};
    unsigned a = 1u << PAD_A, b = 1u << PAD_B, ps = 1u << PAD_MENU;
    assert(port_menu_keys(&menu, a) == a);
    assert(port_menu_keys(&menu, ps | a) == 0);
    pid_t child = menu.child;
    assert(child > 0);
    char byte;
    assert(read(ready[0], &byte, 1) == 1 && byte == 'R');
    port_menu_poll(&menu); /* The child is waiting. Must not block. */
    assert(port_menu_keys(&menu, 0) == 0);
    assert(port_menu_keys(&menu, ps | b) == 0);
    assert(menu.child == child);
    assert(write(finish[1], &byte, 1) == 1);
    while (menu.child) {
        port_menu_poll(&menu);
        usleep(1000);
    }
    assert(menu.draining);
    assert(port_menu_keys(&menu, 0) == 0);
    assert(port_menu_keys(&menu, ps | b) == 0 && !menu.child);
    menu.draining = false;
    assert(port_menu_keys(&menu, ps | a | b) == a && !menu.child);
    assert(port_menu_keys(&menu, 0) == 0);
    assert(port_menu_keys(&menu, b) == b);
    assert(port_menu_keys(&menu, ps) == 0 && menu.child > 0);
    assert(read(ready[0], &byte, 1) == 1 && byte == 'R');
    assert(write(finish[1], &byte, 1) == 1);
    assert(waitpid(menu.child, NULL, 0) == menu.child);
    port_menu_poll(&menu); /* Another thread already reaped the child. */
    assert(!menu.child && menu.draining);
    return 0;
}
