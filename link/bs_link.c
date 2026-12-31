/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Kept identical in BriansSoftwareWatchOS and BriansSoftwareVisionOS. */
#include "bs_link.h"

#define GREET_MS  1000u
#define RESEND_MS 200u
#define STATE_MS  1000u
#define CHANGE_MS 80u       /* least time between two states */

static int length(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void copy(char *d, const char *s, int cap) {
    int i = 0;
    for (; i < cap - 1 && s[i]; i++) d[i] = s[i];
    d[i] = 0;
}

static int same(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

void bs_link_init(bs_link_t *l, char role, uint32_t watch_id, uint32_t random) {
    char *p = (char *)l;
    for (unsigned i = 0; i < sizeof(*l); i++) p[i] = 0;
    l->role = role;
    l->watch_id = watch_id;
    l->session = random ? random : 1;
}

int bs_link_send(bs_link_t *l, const char *event) {
    if (!l->up || l->queued == BS_LINK_QUEUE) return 0;
    copy(l->queue[(l->first + l->queued) % BS_LINK_QUEUE], event, BS_LINK_PAYLOAD_MAX);
    l->queued++;
    return 1;
}

void bs_link_set_state(bs_link_t *l, const char *state) {
    if (same(l->state, state)) return;
    copy(l->state, state, BS_LINK_PAYLOAD_MAX);
    l->state_new = 1;
}

/* ---- Text --------------------------------------------------------------- */

static int add_text(char *o, int n, const char *s, int cap) {
    while (*s && n < cap - 1) o[n++] = *s++;
    o[n] = 0;
    return n;
}

static int add_number(char *o, int n, uint32_t v, uint32_t base, int cap) {
    char t[12];
    int i = 11;
    t[i] = 0;
    do { t[--i] = "0123456789abcdef"[v % base]; v /= base; } while (v);
    return add_text(o, n, t + i, cap);
}

void bs_link_add(char *p, const char *text) { add_text(p, length(p), text, BS_LINK_PAYLOAD_MAX); }

void bs_link_add_int(char *p, int32_t v) {
    if (v < 0) bs_link_add(p, "-");
    add_number(p, length(p), v < 0 ? 0u - (uint32_t)v : (uint32_t)v, 10, BS_LINK_PAYLOAD_MAX);
}

int bs_link_field(const char *p, int n, int rest, char *out, int cap) {
    int i = 0;
    out[0] = 0;
    for (; n; p++) {
        if (!*p) return 0;
        if (*p == '|') n--;
    }
    for (; *p && (rest || *p != '|'); p++) if (i < cap - 1) out[i++] = *p;
    out[i] = 0;
    return 1;
}

int bs_link_is(const char *p, const char *name) {
    while (*name && *p == *name) { p++; name++; }
    return !*name && (!*p || *p == '|');
}

/* Reads a number and the '|' or end after it. Returns the length used, or 0. */
static int number(const char *s, int len, uint32_t base, uint32_t *out) {
    uint64_t v = 0;
    int i = 0;
    for (; i < len; i++) {
        char c = s[i];
        uint32_t d = c >= '0' && c <= '9' ? (uint32_t)(c - '0') : c >= 'a' && c <= 'f' ? (uint32_t)(c - 'a') + 10 : 99;
        if (d >= base) break;
        v = v * base + d;
        if (v > 0xffffffffu) return 0;
    }
    if (!i || i >= len || s[i] != '|') return 0;
    *out = (uint32_t)v;
    return i + 1;
}

int bs_link_ints(const char *p, int first, int32_t *out, int n) {
    for (int i = 0; i < n; i++) {
        char t[16];
        uint32_t v;
        if (!bs_link_field(p, first + i, 0, t, 15)) return 0;
        int neg = t[0] == '-', len = length(t);
        t[len] = '|';
        if (number(t + neg, len + 1 - neg, 10, &v) != len + 1 - neg || v > 0x7fffffffu) return 0;
        out[i] = neg ? -(int32_t)v : (int32_t)v;
    }
    return 1;
}

/* ---- Datagrams ---------------------------------------------------------- */

struct header { char role, kind; uint32_t id, session, peer, seq, ack; int payload; };

static int parse(const char *d, int len, struct header *h) {
    static const char magic[] = "BSL1|";
    int i = 0, n;
    uint32_t *const f[] = { &h->id, &h->session, &h->peer, &h->seq, &h->ack };
    if (len < 8 || len >= BS_LINK_DATAGRAM_MAX) return 0;
    for (; magic[i]; i++) if (d[i] != magic[i]) return 0;
    h->role = d[i];
    if (d[i + 1] != '|') return 0;
    i += 2;
    for (int k = 0; k < 5; k++) {
        n = number(d + i, len - i, k ? 10 : 16, f[k]);
        if (!n) return 0;
        i += n;
    }
    if (i + 2 > len || d[i + 1] != '|') return 0;
    h->kind = d[i];
    h->payload = i + 2;
    return h->id && h->session;
}

uint32_t bs_link_peek(const char *d, int len) {
    struct header h;
    return parse(d, len, &h) ? h.id : 0;
}

static void forget(bs_link_t *l) {
    l->up = 0;
    l->queued = l->first = l->in_flight = 0;
}

int bs_link_receive(bs_link_t *l, uint32_t now, const char *d, int len, char *payload) {
    struct header h;
    int result = BS_LINK_HEARD;
    payload[0] = 0;
    if (!parse(d, len, &h) || h.role != (l->role == 'W' ? 'V' : 'W')) return BS_LINK_IGNORED;
    if (l->role == 'W' && h.id != l->watch_id) return BS_LINK_IGNORED;

    if (h.session != l->peer_session || h.id != l->watch_id) {      /* new, or restarted */
        forget(l);
        l->watch_id = h.id;
        l->peer_session = h.session;
        l->seen = 0;
        l->answer = 1;
    }
    l->heard_ms = now;
    if (h.peer != l->session) { l->answer = 1; return result; }     /* has not heard us yet */
    if (!l->up) {
        l->up = 1;
        l->state_new = 1;
        l->answer = 1;
        result = BS_LINK_CONNECTED;     /* any event with it is not acknowledged, so it comes again */
        if (h.kind == 'E') return result;
    }
    if (l->in_flight && h.ack == l->seq) {
        l->in_flight = 0;
        l->first = (l->first + 1) % BS_LINK_QUEUE;
        l->queued--;
    }
    if (h.kind == 'E') {
        l->answer = 1;
        if ((int32_t)(h.seq - l->seen) <= 0) return result;         /* a repeat */
        l->seen = h.seq;
        result = BS_LINK_EVENT;
    } else if (h.kind == 'S' && result == BS_LINK_HEARD) {
        result = BS_LINK_STATE;
    } else return result;

    int n = 0;
    for (int i = h.payload; i < len && n < BS_LINK_PAYLOAD_MAX - 1; i++) {
        uint8_t c = (uint8_t)d[i];
        payload[n++] = c < 32 || c > 126 ? '?' : (char)c;           /* safe to draw and print */
    }
    payload[n] = 0;
    return result;
}

static int build(bs_link_t *l, uint32_t now, char kind, const char *payload, char *o) {
    const uint32_t f[] = { l->watch_id, l->session, l->peer_session, kind == 'E' ? l->seq : 0, l->seen };
    char mark[] = "BSL1|?|", end[] = "?|";
    mark[5] = l->role;
    end[0] = kind;
    int n = add_text(o, 0, mark, BS_LINK_DATAGRAM_MAX);
    for (int i = 0; i < 5; i++) {
        n = add_number(o, n, f[i], i ? 10 : 16, BS_LINK_DATAGRAM_MAX);
        n = add_text(o, n, "|", BS_LINK_DATAGRAM_MAX);
    }
    n = add_text(o, n, end, BS_LINK_DATAGRAM_MAX);
    l->sent_ms = now;
    l->answer = 0;                      /* every datagram acknowledges */
    return add_text(o, n, payload, BS_LINK_DATAGRAM_MAX);
}

int bs_link_poll(bs_link_t *l, uint32_t now, char *out) {
    if (l->up && now - l->heard_ms > BS_LINK_LOST_MS) forget(l);

    if (l->up && !l->quiet && l->queued && (!l->in_flight || now - l->event_ms >= RESEND_MS)) {
        if (!l->in_flight) { l->in_flight = 1; l->seq++; }
        l->event_ms = now;
        return build(l, now, 'E', l->queue[l->first], out);
    }
    if (l->up && !l->quiet && l->state[0] &&
        (now - l->state_ms >= STATE_MS || (l->state_new && now - l->state_ms >= CHANGE_MS))) {
        l->state_ms = now;
        l->state_new = 0;
        return build(l, now, 'S', l->state, out);
    }
    if (l->answer || ((l->up || l->role == 'W') && now - l->sent_ms >= GREET_MS)) return build(l, now, 'A', "", out);
    return 0;
}
