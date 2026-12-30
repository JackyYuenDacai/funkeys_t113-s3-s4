#ifndef T113_OVERLAY_H
#define T113_OVERLAY_H
#include <stdbool.h>
#ifndef WB_RETURN_PATH
#define WB_RETURN_PATH "/run/t113boy-home-%d"
#endif
struct overlay_session {
    int pid, fd, slots;
    bool home, can_exit, reset, legacy;
};
/* A game can ask directly. Service requests must match the recorded PID. */
int overlay_target(void);
bool overlay_route(int pid);
int overlay_pause(int pid, struct overlay_session *session);
/* Always resumes the stopped process, including on delivery failure. */
int overlay_finish(struct overlay_session *session, int action, bool quit);
#endif
