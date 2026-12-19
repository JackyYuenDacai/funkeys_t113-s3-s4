#include "music.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <strings.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef MP3_PLAYER
#define MP3_PLAYER "/usr/bin/mpg123"
#define WAV_PLAYER "/usr/bin/aplay"
#endif

static pid_t child;
static bool paused;

void music_stop(void)
{
    if (!child) return;
    /* Read-only decoder, possibly stopped with an ALSA buffer pending. */
    kill(child, SIGKILL);
    while (waitpid(child, NULL, 0) < 0 && errno == EINTR) {}
    child = 0;
    paused = false;
}

bool music_start(const char *path)
{
    music_stop();
    const char *ext = strrchr(path, '.');
    if (*path != '/' || !ext) return false;
    bool mp3 = !strcasecmp(ext, ".mp3");
    if (!mp3 && strcasecmp(ext, ".wav")) return false;

    pid_t parent = getpid();
    pid_t pid = fork();
    if (pid < 0) return false;
    if (!pid) {
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != parent) _exit(126);
        int fd = open("/dev/null", O_RDONLY);
        if (fd < 0 || dup2(fd, STDIN_FILENO) < 0) _exit(126);
        if (fd != STDIN_FILENO) close(fd);
        if (mp3) execl(MP3_PLAYER, "mpg123", "-q", "-o", "alsa", "-a", "default", path, (char *)NULL);
        else execl(WAV_PLAYER, "aplay", "-q", "-D", "default", path, (char *)NULL);
        _exit(127);
    }
    child = pid;
    return true;
}

void music_toggle(void)
{
    if (child && !kill(child, paused ? SIGCONT : SIGSTOP)) paused = !paused;
}

enum playback music_poll(void)
{
    if (!child) return STOPPED;
    int status;
    pid_t rc;
    do rc = waitpid(child, &status, WNOHANG); while (rc < 0 && errno == EINTR);
    if (!rc) return paused ? PAUSED : PLAYING;
    child = 0;
    paused = false;
    return rc > 0 && WIFEXITED(status) && !WEXITSTATUS(status) ? FINISHED : PLAY_FAILED;
}
