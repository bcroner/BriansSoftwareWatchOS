#ifndef COMPANION_H
#define COMPANION_H

#include <stdint.h>

#define COMPANION_PORT   5555
#define NOTIF_TITLE_MAX  25
#define NOTIF_BODY_MAX   105

typedef enum {
    COMPANION_IGNORE = 0,  /* empty, or a malformed @ command */
    COMPANION_NOTIFY,
    COMPANION_TIME,
    COMPANION_HEART_RATE,
    COMPANION_ACTIVITY
} companion_kind_t;

typedef struct {
    companion_kind_t kind;
    char title[NOTIF_TITLE_MAX];
    char body[NOTIF_BODY_MAX];
    /* TIME: unix seconds, UTC offset minutes. HEART_RATE: bpm.
     * ACTIVITY: move kcal, exercise minutes, stand hours. */
    int64_t arg[3];
} companion_msg_t;

/* Makes received text safe to draw and print: control bytes become spaces and
 * each non-ASCII character becomes '?'. */
void companion_clean(char *s);

/* Parses one datagram. `raw` is cleaned in place: control bytes become spaces
 * and each non-ASCII character becomes '?', so it is safe to print after. */
void companion_parse(char *raw, companion_msg_t *out);

#endif
