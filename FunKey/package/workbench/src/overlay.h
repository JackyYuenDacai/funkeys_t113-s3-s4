#ifndef T113_OVERLAY_H
#define T113_OVERLAY_H
#include <stdbool.h>
#ifndef WB_RETURN_PATH
#define WB_RETURN_PATH "/run/t113boy-home-%d"
#endif
/* Accept only the emulator recorded by the launcher. */
int overlay_target(bool *legacy_key);
int overlay_pause(int pid);
bool overlay_can_return(int pid);
bool overlay_pico(int pid, int *slots);
bool overlay_pico_command(int pid, int action, int shown_slots);
int overlay_return(int pid);
void overlay_resume(int pid, bool native);
#endif
