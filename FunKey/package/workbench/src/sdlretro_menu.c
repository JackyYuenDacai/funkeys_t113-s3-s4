/* SDLRetro 0.1.1 handles Q before applying input.json. Interpose only
 * its SDL 1.2 event reader, leaving joystick mappings and SDL intact. */
#define _GNU_SOURCE
#include <stdbool.h>
#include <signal.h>
#include <string.h>

static volatile sig_atomic_t resumed;

static bool selected(const char *exe, const char *enabled)
{
    return enabled && !strcmp(enabled, "1") && !strcmp(exe, "/usr/games/sdlretro");
}

#ifndef SDLRETRO_MENU_TEST
#include <SDL/SDL_events.h>
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static int (*next_poll)(SDL_Event *);
static pid_t child;

static void on_resume(int sig)
{
    (void)sig;
    resumed = 1;
}

static bool init_adapter(void)
{
    char exe[128] = {0};
    if (readlink("/proc/self/exe", exe, sizeof exe - 1) < 0 ||
        !selected(exe, getenv("T113_SDLRETRO_MENU"))) return false;
    /* Gestures and the passive PS/Menu listener can also pause this game.
     * Respect any resume handler already installed by the application. */
    struct sigaction old, action = {.sa_handler=on_resume, .sa_flags=SA_RESTART};
    sigemptyset(&action.sa_mask);
    if (!sigaction(SIGCONT, NULL, &old) && old.sa_handler == SIG_DFL)
        sigaction(SIGCONT, &action, NULL);
    return true;
}

static void reap_menu(void)
{
    if (child <= 0) return;
    pid_t done = waitpid(child, NULL, WNOHANG);
    if (done == child || (done < 0 && errno == ECHILD)) child = 0;
}

static void request_menu(void)
{
    if (child > 0) return;
    FILE *f = fopen("/run/funkey.pid", "re");
    if (!f) return;
    int pid;
    char extra;
    bool active = fscanf(f, "%9d %c", &pid, &extra) == 1 && pid > 1 && pid == getpid();
    fclose(f);
    if (!active) return;
    /* The supervisor stops and resumes this process. Waiting here would
     * prevent SDL_QUIT from reaching SDLRetro during a confirmed exit. */
    char target[40];
    snprintf(target, sizeof target, "T113_GAME_PID=%d", pid);
    char *argv[] = {"t113boy-startup", "--game-menu", NULL};
    char *env[] = {"PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin",
                   "HOME=/mnt/FunKey", target, NULL};
    child = fork();
    if (!child) {
        if (getppid() == pid) execve("/usr/bin/t113boy-startup", argv, env);
        _exit(127);
    }
}
#endif

/* Only the SDL video thread polls. Suppress the opening press, repeats
 * and its release. On resume discard queued navigation presses once, while
 * still forwarding releases, SDL_QUIT, and unrelated events in order. */
static int poll_game(SDL_Event *event)
{
    static bool down, draining;
    reap_menu();
    if (!event) return next_poll(NULL);
    for (int i = 0; i < 64; ++i) {
        int result = next_poll(event);
        if (resumed) {
            resumed = 0;
            draining = true;
        }
        if (result <= 0) {
            draining = false;
            return result;
        }
        if ((event->type == SDL_KEYDOWN || event->type == SDL_KEYUP) &&
            event->key.keysym.sym == SDLK_q) {
            bool pressed = event->type == SDL_KEYDOWN;
            if (pressed && !down && !draining) request_menu();
            down = pressed;
            continue;
        }
        if (draining && (event->type == SDL_KEYDOWN || event->type == SDL_JOYBUTTONDOWN))
            continue;
        return result;
    }
    return 0;
}

#ifndef SDLRETRO_MENU_TEST
int SDLCALL SDL_PollEvent(SDL_Event *event)
{
    static bool enabled;
    if (!next_poll) {
        next_poll = (int (*)(SDL_Event *))dlsym(RTLD_NEXT, "SDL_PollEvent");
        if (!next_poll) return 0;
        enabled = init_adapter();
    }
    return enabled ? poll_game(event) : next_poll(event);
}
#endif
