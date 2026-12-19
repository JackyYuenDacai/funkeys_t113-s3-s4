#ifndef WB_RADIO_SLEEP_H
#define WB_RADIO_SLEEP_H
#include <glib.h>
#include <stdbool.h>

/* The worker owns the snapshot. Only a successful suspend creates a
 * restore obligation. Each radio progresses independently of the other. */
struct sleep_radio {
    bool (*suspend)(void);
    bool (*resume)(void);
    bool restore, busy, sleeping;
};
void radio_request(struct sleep_radio *radio, bool sleeping);
bool radio_busy(struct sleep_radio *radio);
void radio_wait(struct sleep_radio *radio);
#endif
