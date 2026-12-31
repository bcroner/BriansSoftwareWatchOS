/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* The link between BriansSoftwareWatchOS and BriansSoftwareVisionOS.
 *
 * This folder is the same in both repositories: change it in both. It does no
 * I/O, needs no libc and no clock of its own, and never touches FP registers.
 *
 * One text datagram per message, watch to UDP 5558 and back to where it came from:
 *
 *   BSL1|<W or V>|<watch id, hex>|<session>|<peer session>|<seq>|<ack>|<kind>|<payload>
 *
 * kind E  an event: delivered once, in order, repeated until acknowledged
 *      S  the sender's current state: repeated every second, the newest wins
 *      A  nothing but the header: a greeting or an acknowledgement
 *
 * The session is a new random number each time a side starts. A side is only
 * believed once it repeats our session back, so a restart is noticed at once and
 * nothing from before it is mistaken for news.
 *
 * The watch speaks first. That lets each side sit behind its own NAT, as two QEMU
 * machines on one computer do. */
#ifndef BS_LINK_H
#define BS_LINK_H

#include <stdint.h>

#define BS_LINK_PORT        5558    /* where VisionOS listens */
#define BS_LINK_WATCH_PORT  5559    /* where the watch hears the answers */
#define BS_LINK_PAYLOAD_MAX 168
#define BS_LINK_DATAGRAM_MAX 256
#define BS_LINK_QUEUE       24
#define BS_LINK_LOST_MS     6000u

enum { BS_LINK_IGNORED, BS_LINK_HEARD, BS_LINK_CONNECTED, BS_LINK_EVENT, BS_LINK_STATE };

typedef struct {
    char     role;                  /* 'W' or 'V' */
    int      up;                    /* both sides have heard each other */
    int      quiet;                 /* greet only: send no events or state */
    uint32_t watch_id;
    uint32_t session, peer_session;
    uint32_t seq, seen;             /* last event sent, last event received */
    uint32_t heard_ms, sent_ms, event_ms, state_ms;
    int      in_flight, answer, state_new;
    int      first, queued;
    char     queue[BS_LINK_QUEUE][BS_LINK_PAYLOAD_MAX];
    char     state[BS_LINK_PAYLOAD_MAX];
} bs_link_t;

/* watch_id is the watch's own id, or 0 on the VisionOS side. */
void bs_link_init(bs_link_t *l, char role, uint32_t watch_id, uint32_t random);

/* Queue an event. Returns 0 if the link is down or the queue is full. */
int  bs_link_send(bs_link_t *l, const char *event);
/* Set what S messages say. Cheap to call often: it is sent early only on change. */
void bs_link_set_state(bs_link_t *l, const char *state);

/* Buffers: `out` holds BS_LINK_DATAGRAM_MAX bytes, `payload` BS_LINK_PAYLOAD_MAX. */

/* Call often, until it returns 0: writes the next datagram to send. */
int  bs_link_poll(bs_link_t *l, uint32_t now_ms, char *out);
/* Feed a received datagram. payload is set for BS_LINK_EVENT and BS_LINK_STATE. */
int  bs_link_receive(bs_link_t *l, uint32_t now_ms, const char *data, int len,
                     char *payload);
/* The watch id in a datagram, or 0 if it is not one of ours. */
uint32_t bs_link_peek(const char *data, int len);

/* Payload helpers. Fields are separated by '|'. */
int  bs_link_is(const char *payload, const char *name);     /* first field equals name */
/* Copy field n (0 is the first); if rest, everything from there on. 1 if present. */
int  bs_link_field(const char *payload, int n, int rest, char *out, int cap);
int  bs_link_ints(const char *payload, int first, int32_t *out, int n);     /* 1 if all are there */
/* Append text or a number to a payload, cutting it to fit. */
void bs_link_add(char *payload, const char *text);
void bs_link_add_int(char *payload, int32_t v);

#endif
