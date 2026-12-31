/* The watch as a remote for BriansSoftwareTVOS.
 *
 *   watch  REMOTE|<number>|<key>                      to UDP 5556
 *   TV     TV|<number>|<state>|<volume>|<title>       back
 *
 * One press is in flight at a time. It is repeated, with the same number, until
 * the TV answers; the TV acts on a number once. */
#include "tv_remote.h"
#include "companion.h"
#include "bs_net.h"

#define RESEND_MS   300u
#define TRIES       5
#define HELLO_MS    2000u    /* keeps the status fresh */
#define SEARCH_MS   1000u
#define QUEUE_MAX   8

static const char *const key_names[] = {
    "HELLO", "UP", "DOWN", "LEFT", "RIGHT", "SELECT", "BACK", "PLAY",
    "VOLUP", "VOLDOWN", "MENU"
};

static tv_status_t status;
static uint32_t tv_ip;
static uint32_t number;              /* of the request in flight or last sent */
static int      waiting, tries;
static tv_key_t current;
static uint32_t sent_ms, answered_ms;
static tv_key_t queue[QUEUE_MAX];
static int      queued;

const tv_status_t *tv_remote_status(void) { return &status; }

static void send_to(uint32_t ip) {
    char d[40], digits[10];
    int len = 0, n = 0;
    for (const char *s = "REMOTE|"; *s; s++) d[len++] = *s;
    for (uint32_t v = number; v; v /= 10) digits[n++] = (char)('0' + v % 10);
    while (n) d[len++] = digits[--n];
    d[len++] = '|';
    for (const char *s = key_names[current]; *s; s++) d[len++] = *s;
    bs_net_udp_send(ip, TV_REPLY_PORT, TV_PORT, d, len);
}

static void transmit(uint32_t now) {
    sent_ms = now;
    if (tv_ip) {
        send_to(tv_ip);
        return;
    }
    /* Nobody known yet: ask the whole network. The gateway is asked too,
     * because in QEMU that is the computer the TV runs on. */
    send_to(0xFFFFFFFFu);
    send_to(bs_net_get_config()->gateway_ip);
}

static void begin(tv_key_t key, uint32_t now) {
    if (++number == 0) number = 1;
    current = key;
    waiting = 1;
    tries = 1;
    transmit(now);
}

void tv_remote_open(uint32_t now) {
    status.connected = 0;
    status.lost_presses = 0;
    status.state[0] = status.title[0] = '\0';
    tv_ip = 0;
    queued = 0;
    /* The watch forgets everything at power-off, so numbers start from the
     * time: a TV that remembers the last one must not take ours for a repeat. */
    if (!number) number = now * 2654435761u | 1u;
    begin(TV_HELLO, now);
}

int tv_remote_press(tv_key_t key) {
    if (!status.connected || queued == QUEUE_MAX) return 0;
    queue[queued++] = key;
    return 1;
}

int tv_remote_poll(uint32_t now) {
    static char buf[128];
    int changed = 0;

    for (int i = 0; i < 4; i++) {
        uint32_t from = 0, n = 0;
        int len = bs_net_udp_recv(TV_REPLY_PORT, buf, sizeof(buf) - 1, &from);
        if (len <= 0) break;
        buf[len] = '\0';
        tv_status_t s = status;
        if (!tv_reply_parse(buf, &n, &s)) continue;
        if (!waiting || n != number || (tv_ip && from != tv_ip)) continue;
        s.connected = 1;
        status = s;
        tv_ip = from;
        answered_ms = now;
        waiting = 0;
        changed = 1;
    }

    if (waiting) {
        if (now - sent_ms < (tv_ip ? RESEND_MS : SEARCH_MS)) return changed;
        if (tv_ip && ++tries > TRIES) {      /* the TV has gone */
            if (current != TV_HELLO) status.lost_presses++;
            status.lost_presses += queued;
            queued = 0;
            status.connected = 0;
            tv_ip = 0;
            begin(TV_HELLO, now);
            return 1;
        }
        transmit(now);
    } else if (queued) {
        tv_key_t k = queue[0];
        for (int i = 1; i < queued; i++) queue[i - 1] = queue[i];
        queued--;
        begin(k, now);
    } else if (now - answered_ms >= HELLO_MS) {
        begin(TV_HELLO, now);
    }
    return changed;
}

/* Copies up to the next '|' (or the end) and returns what follows it. */
static const char *field(const char *s, char *dst, int cap, int last) {
    int n = 0;
    for (; *s && (last || *s != '|'); s++) if (n < cap - 1) dst[n++] = *s;
    dst[n] = '\0';
    return *s ? s + 1 : 0;
}

static int to_number(const char *s, uint32_t *out) {
    uint64_t v = 0;
    int n = 0;
    for (; *s >= '0' && *s <= '9' && n < 11; s++, n++) v = v * 10 + (uint32_t)(*s - '0');
    if (!n || *s || v > 0xFFFFFFFFu) return 0;
    *out = (uint32_t)v;
    return 1;
}

int tv_reply_parse(char *raw, uint32_t *num, tv_status_t *out) {
    char text[12];
    uint32_t volume;
    tv_status_t s = *out;
    companion_clean(raw);
    if (raw[0] != 'T' || raw[1] != 'V' || raw[2] != '|') return 0;
    const char *p = field(raw + 3, text, sizeof(text), 0);
    if (!p || !to_number(text, num)) return 0;
    p = field(p, s.state, sizeof(s.state), 0);
    if (!p || !s.state[0]) return 0;
    p = field(p, text, sizeof(text), 0);
    if (!p || !to_number(text, &volume) || volume > 100) return 0;
    field(p, s.title, sizeof(s.title), 1);
    s.volume = (int)volume;
    *out = s;
    return 1;
}
