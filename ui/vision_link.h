#ifndef VISION_LINK_H
#define VISION_LINK_H

#include <stdint.h>

typedef struct {
    int  enabled;          /* X on the Vision screen turns the link off and on */
    int  connected;        /* the headset answers */
    int  paired;           /* and its wearer has allowed this watch */
    uint32_t pairings;     /* goes up each time paired becomes true */
    int  immersion;        /* 0-100 */
    char window[20];       /* the window in use, or empty */
    char control[44];      /* what is being looked at, or empty */
    char code[5];          /* shown on both sides when pairing */
} vision_status_t;

/* Call once the network is up. `random` should differ from boot to boot. */
void vision_link_start(uint32_t random);
void vision_link_enable(int on);

/* Call often. Looks for the headset, keeps the link up, and passes on each event
 * the headset sends. Returns 1 if the status changed. */
int  vision_link_poll(uint32_t now_ms, void (*on_event)(const char *event));
const vision_status_t *vision_link_status(void);

/* Both do nothing unless paired. An event returns 0 if it could not be queued. */
int  vision_link_event(const char *event);
void vision_link_state(const char *state);

#endif
