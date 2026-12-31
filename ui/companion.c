/* Companion protocol: one UTF-8 datagram per message, UDP port 5555.
 *
 *   text                     notification titled BRIANSPHONE
 *   title|body               notification
 *   @TIME|unix_utc|offset    set clock; offset = minutes east of UTC
 *   @HR|bpm                  heart-rate reading
 *   @ACT|kcal|min|hours      today's move / exercise / stand totals
 */
#include "companion.h"

void companion_clean(char *s) {
    char *w = s;
    for (; *s; s++) {
        uint8_t c = (uint8_t)*s;
        if ((c & 0xC0) == 0x80) continue;          /* UTF-8 continuation */
        *w++ = c >= 0x80 ? '?' : (c < 0x20 || c == 0x7F) ? ' ' : (char)c;
    }
    *w = '\0';
}

static void copy_trim(char *dst, int cap, const char *s, const char *end) {
    while (s < end && *s == ' ') s++;
    while (end > s && end[-1] == ' ') end--;
    int n = 0;
    while (s < end && n < cap - 1) dst[n++] = *s++;
    if (s < end && n >= 2) dst[n - 1] = dst[n - 2] = '.';
    dst[n] = '\0';
}

/* If s starts with "key|", returns what follows; otherwise 0. */
static const char *after(const char *s, const char *key) {
    while (*key) if (*s++ != *key++) return 0;
    return *s == '|' ? s + 1 : 0;
}

/* Reads exactly n '|'-separated integers and nothing else. */
static int parse_ints(const char *s, int64_t *out, int n) {
    for (int i = 0; i < n; i++) {
        int neg = 0, digits = 0;
        int64_t v = 0;
        if (*s == '-') { neg = 1; s++; }
        while (*s >= '0' && *s <= '9') {
            if (++digits > 12) return 0;
            v = v * 10 + (*s++ - '0');
        }
        if (!digits) return 0;
        out[i] = neg ? -v : v;
        while (*s == ' ') s++;
        if (i < n - 1 && *s++ != '|') return 0;
    }
    return *s == '\0';
}

static int in(int64_t v, int64_t lo, int64_t hi) { return v >= lo && v <= hi; }

void companion_parse(char *raw, companion_msg_t *m) {
    const char *p;
    companion_clean(raw);
    m->kind = COMPANION_IGNORE;
    m->title[0] = m->body[0] = '\0';
    m->arg[0] = m->arg[1] = m->arg[2] = 0;

    if ((p = after(raw, "@TIME"))) {
        if (parse_ints(p, m->arg, 2) && in(m->arg[0], 1600000000, 4102444800LL) &&
            in(m->arg[1], -720, 840)) m->kind = COMPANION_TIME;
        return;
    }
    if ((p = after(raw, "@HR"))) {
        if (parse_ints(p, m->arg, 1) && in(m->arg[0], 20, 250)) m->kind = COMPANION_HEART_RATE;
        return;
    }
    if ((p = after(raw, "@ACT"))) {
        if (parse_ints(p, m->arg, 3) && in(m->arg[0], 0, 9999) &&
            in(m->arg[1], 0, 1440) && in(m->arg[2], 0, 24)) m->kind = COMPANION_ACTIVITY;
        return;
    }

    const char *bar = raw, *end = raw;
    while (*bar && *bar != '|') bar++;
    while (*end) end++;
    if (*bar) {
        copy_trim(m->title, NOTIF_TITLE_MAX, raw, bar);
        copy_trim(m->body, NOTIF_BODY_MAX, bar + 1, end);
    } else {
        copy_trim(m->body, NOTIF_BODY_MAX, raw, end);
    }
    if (!m->title[0] && !m->body[0]) return;
    if (!m->title[0]) {
        static const char dflt[] = "BRIANSPHONE";
        copy_trim(m->title, NOTIF_TITLE_MAX, dflt, dflt + sizeof(dflt) - 1);
    }
    m->kind = COMPANION_NOTIFY;
}
