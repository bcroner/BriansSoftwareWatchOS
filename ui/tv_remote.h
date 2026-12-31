#ifndef TV_REMOTE_H
#define TV_REMOTE_H

#include <stdint.h>

#define TV_PORT         5556   /* where the TV listens */
#define TV_REPLY_PORT   5557   /* where the watch hears the answers */
#define TV_TITLE_MAX    62

typedef enum {
    TV_HELLO, TV_UP, TV_DOWN, TV_LEFT, TV_RIGHT, TV_SELECT, TV_BACK, TV_PLAY,
    TV_VOLUP, TV_VOLDOWN, TV_MENU
} tv_key_t;

typedef struct {
    int      connected;
    int      volume;                 /* 0-100 */
    char     state[10];              /* PLAYING, PAUSED, IDLE... */
    char     title[TV_TITLE_MAX];    /* what is on, or empty */
    int      lost_presses;           /* given up on since opening */
} tv_status_t;

/* Call when the remote screen opens; it looks for the TV from then on. */
void tv_remote_open(uint32_t now_ms);
/* Queues a press. Returns 0 if there is no TV or the queue is full. */
int  tv_remote_press(tv_key_t key);
/* Call often while the screen is open. Returns 1 if the status changed. */
int  tv_remote_poll(uint32_t now_ms);
const tv_status_t *tv_remote_status(void);

/* Parses "TV|number|state|volume|title". Returns 0 if it is not one.
 * `raw` is cleaned in place. */
int  tv_reply_parse(char *raw, uint32_t *number, tv_status_t *out);

#endif
