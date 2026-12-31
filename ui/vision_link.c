/* The watch's side of the link to BriansSoftwareVisionOS; the wire format is in
 * link/bs_link.h. What the two say to each other:
 *
 * watch events    KEY|<name>          a press on the Vision screen
 *                 SYNC|<count>        forget my messages, the next <count> are all of them
 *                 MSG|<n>|title|body  a message arrived on the watch
 *                 GONE|<n>            it was cleared there
 * watch state     W|bpm|kcal|exercise min|stand h|minutes east|zone known|
 *                   workout (0 ready 1 running 2 paused)|seconds|
 *                   timer (0 ready 1 running 2 paused 3 ringing)|seconds left|being found
 * headset events  CLEAR|<n>           clear message n
 *                 NOTE|title|body     show this on the watch
 *                 WORKOUT, TIMER      start or pause
 *                 SILENCE             stop the timer ringing
 *                 FIND|<0 or 1>       flash, so it can be found
 * headset state   V|paired|immersion|window|control
 *
 * Until the headset says it is paired, the watch sends nothing but greetings. */
#include "vision_link.h"
#include "bs_net.h"
#include "../link/bs_link.h"

static bs_link_t link;
static vision_status_t status;
static uint32_t headset_ip;
static int started;

const vision_status_t *vision_link_status(void) { return &status; }

void vision_link_start(uint32_t random) {
    const uint8_t *mac = bs_net_get_config()->mac;
    uint32_t id = 2166136261u;
    for (int i = 0; i < 6; i++) id = (id ^ mac[i]) * 16777619u;
    if (!id) id = 1;
    bs_link_init(&link, 'W', id, random);
    link.quiet = 1;
    for (int i = 0; i < 4; i++) status.code[i] = "0123456789ABCDEF"[id >> (12 - 4 * i) & 15];
    status.enabled = started = 1;
}

static void lost(void) {
    headset_ip = 0;
    link.quiet = 1;
    status.connected = status.paired = 0;
    status.window[0] = status.control[0] = '\0';
}

void vision_link_enable(int on) {
    if (!started) return;
    if (!on) {
        /* A new session, so the headset cannot mistake what comes later. */
        bs_link_init(&link, 'W', link.watch_id, link.session * 1103515245u + 12345u);
        lost();
    }
    status.enabled = on;
}

int vision_link_event(const char *event) {
    return status.paired && bs_link_send(&link, event);
}

void vision_link_state(const char *state) {
    if (started) bs_link_set_state(&link, state);
}

static int take_state(const char *p) {
    int32_t n[2];
    vision_status_t s = status;
    if (!bs_link_is(p, "V") || !bs_link_ints(p, 1, n, 2)) return 0;
    s.paired = n[0] == 1;
    s.immersion = n[1] < 0 ? 0 : n[1] > 100 ? 100 : n[1];
    bs_link_field(p, 3, 0, s.window, sizeof(s.window));
    bs_link_field(p, 4, 0, s.control, sizeof(s.control));
    if (s.paired && !status.paired) s.pairings++;
    link.quiet = !s.paired;
    status = s;
    return 1;
}

int vision_link_poll(uint32_t now, void (*on_event)(const char *event)) {
    static char d[BS_LINK_DATAGRAM_MAX], payload[BS_LINK_PAYLOAD_MAX];
    int changed = 0, n;
    if (!started) return 0;

    for (int i = 0; i < 8; i++) {
        uint32_t from = 0;
        n = bs_net_udp_recv(BS_LINK_WATCH_PORT, d, sizeof(d), &from);
        if (n <= 0) break;
        if (!status.enabled || (headset_ip && from != headset_ip)) continue;
        switch (bs_link_receive(&link, now, d, n, payload)) {
        case BS_LINK_CONNECTED:
            /* This may be a headset that restarted without ever seeming lost. */
            lost();
            headset_ip = from;
            status.connected = changed = 1;
            break;
        case BS_LINK_STATE:
            changed |= take_state(payload);
            break;
        case BS_LINK_EVENT:
            if (status.paired) on_event(payload);
            break;
        }
    }
    if (!status.enabled) return changed;

    for (int i = 0; i < 4 && (n = bs_link_poll(&link, now, d)) > 0; i++) {
        if (headset_ip) {
            bs_net_udp_send(headset_ip, BS_LINK_WATCH_PORT, BS_LINK_PORT, d, n);
        } else {
            /* Ask the whole network, and the gateway: in QEMU that is the
             * computer the headset runs on. */
            bs_net_udp_send(0xFFFFFFFFu, BS_LINK_WATCH_PORT, BS_LINK_PORT, d, n);
            bs_net_udp_send(bs_net_get_config()->gateway_ip, BS_LINK_WATCH_PORT, BS_LINK_PORT, d, n);
        }
    }
    if (status.connected && !link.up) {
        lost();
        changed = 1;
    }
    return changed;
}
