/* Runs on the build machine: calendar and companion-protocol logic. */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "../kernel/timeutil.h"
#include "../ui/companion.h"
#include "../ui/tv_remote.h"
#include "bs_net.h"

/* A network that remembers the last datagram and hands over one answer. */
static char wire[64], answer[160];
static int sends;
static uint32_t sent_to;
static bs_net_config_t net_cfg = {.gateway_ip = 0x0A000202u};
const bs_net_config_t *bs_net_get_config(void) { return &net_cfg; }
int bs_net_udp_send(uint32_t ip, uint16_t sp, uint16_t dp, const void *d, int len) {
    (void)sp; (void)dp;
    memcpy(wire, d, (size_t)len);
    wire[len] = 0;
    sent_to = ip;
    sends++;
    return len;
}
int bs_net_udp_recv(uint16_t port, void *out, int max, uint32_t *from) {
    (void)port;
    int n = (int)strlen(answer);
    if (n > max) n = max;
    memcpy(out, answer, (size_t)n);
    answer[0] = 0;
    *from = 0x0A000202u;
    return n;
}

static int failures;
#define CHECK(c) do { if (!(c)) { failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static companion_msg_t parse(const char *s) {
    static char buf[256];
    companion_msg_t m;
    snprintf(buf, sizeof(buf), "%s", s);
    companion_parse(buf, &m);
    return m;
}

static void reply(const char *rest) {   /* answers what is on the wire */
    unsigned n = 0;
    sscanf(wire, "REMOTE|%u|", &n);
    snprintf(answer, sizeof(answer), "TV|%u|%s", n, rest);
}

static void test_tv_remote(void) {
    char buf[200];
    uint32_t n = 0;
    tv_status_t s = {0};
    strcpy(buf, "TV|42|PLAYING|75|Salt | \xc3\xa9\x1b[2J");
    CHECK(tv_reply_parse(buf, &n, &s) && n == 42 && s.volume == 75);
    CHECK(!strcmp(s.state, "PLAYING") && !strcmp(s.title, "Salt | ? [2J"));
    const char *bad[] = {"", "TV", "TV|", "TV|1", "TV|1|IDLE", "TV|1|IDLE|5", "TV|x|IDLE|5|", "TV|1||5|",
                         "TV|1|IDLE|101|", "TV|1|IDLE|-1|", "TV|4294967296|IDLE|5|", "XV|1|IDLE|5|"};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
        strcpy(buf, bad[i]);
        CHECK(!tv_reply_parse(buf, &n, &s));
    }
    memset(buf, 'x', sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = 0;
    memcpy(buf, "TV|1|PLAYINGPLAYINGPLAYING|5|", 29);
    CHECK(tv_reply_parse(buf, &n, &s) && strlen(s.title) == TV_TITLE_MAX - 1 && strlen(s.state) == 9);

    uint32_t t = 1000;
    tv_remote_open(t);
    CHECK(sends == 2 && strstr(wire, "|HELLO") && !tv_remote_press(TV_UP));
    tv_remote_poll(t += 500);
    CHECK(sends == 2);
    tv_remote_poll(t += 600);           /* still looking */
    CHECK(sends == 4);
    reply("IDLE|50|");
    CHECK(tv_remote_poll(t += 10) && tv_remote_status()->connected && tv_remote_status()->volume == 50);

    CHECK(tv_remote_press(TV_VOLUP) && tv_remote_press(TV_PLAY));
    tv_remote_poll(t += 10);
    char first[64];
    strcpy(first, wire);
    CHECK(strstr(first, "|VOLUP") && sent_to == 0x0A000202u);
    tv_remote_poll(t += 310);           /* no answer: the same number again */
    CHECK(sends == 6 && !strcmp(first, wire));
    strcpy(answer, "TV|1|IDLE|99|");    /* an answer to something else */
    tv_remote_poll(t += 10);
    CHECK(tv_remote_status()->volume == 50);
    reply("IDLE|55|");
    tv_remote_poll(t += 10);
    tv_remote_poll(t += 10);
    CHECK(strstr(wire, "|PLAY") && strcmp(first, wire) && tv_remote_status()->volume == 55);
    for (int i = 0; i < 5; i++) tv_remote_poll(t += 310);
    CHECK(!tv_remote_status()->connected && tv_remote_status()->lost_presses == 1);
    CHECK(strstr(wire, "|HELLO"));      /* and looks again */
    reply("PAUSED|55|Salt");
    tv_remote_poll(t += 10);
    CHECK(tv_remote_status()->connected && !strcmp(tv_remote_status()->title, "Salt"));
}

int main(void) {
    /* every ~10.3 hours, 1900 to 2200, against the C library */
    for (int64_t t = -2208988800LL; t < 7258118400LL; t += 37123) {
        time_t tt = (time_t)t;
        struct tm g;
        datetime_t d;
        gmtime_r(&tt, &g);
        time_from_unix(t, &d);
        if (d.year != g.tm_year + 1900 || d.month != g.tm_mon + 1 || d.day != g.tm_mday ||
            d.hour != g.tm_hour || d.minute != g.tm_min || d.second != g.tm_sec ||
            d.weekday != g.tm_wday) {
            printf("FAIL date %lld\n", (long long)t);
            return 1;
        }
    }

    companion_msg_t m = parse("SOPHIE | Lunch?\n");
    CHECK(m.kind == COMPANION_NOTIFY && !strcmp(m.title, "SOPHIE") && !strcmp(m.body, "Lunch?"));
    m = parse("plain text");
    CHECK(m.kind == COMPANION_NOTIFY && !strcmp(m.title, "BRIANSPHONE") && !strcmp(m.body, "plain text"));
    m = parse("@sophie hi");
    CHECK(m.kind == COMPANION_NOTIFY);
    CHECK(parse("").kind == COMPANION_IGNORE);
    CHECK(parse(" | \r\n").kind == COMPANION_IGNORE);
    m = parse("a|caf\xc3\xa9 \x1b[2J");
    CHECK(!strcmp(m.body, "caf?  [2J"));

    char big[256];
    memset(big, 'x', 255);
    big[255] = 0;
    m = parse(big);
    CHECK(strlen(m.body) == NOTIF_BODY_MAX - 1 && !strcmp(m.body + NOTIF_BODY_MAX - 3, ".."));
    big[200] = '|';
    m = parse(big);
    CHECK(strlen(m.title) == NOTIF_TITLE_MAX - 1 && strlen(m.body) == 54);

    m = parse("@TIME|1798700000|-480\n");
    CHECK(m.kind == COMPANION_TIME && m.arg[0] == 1798700000 && m.arg[1] == -480);
    CHECK(parse("@TIME|5|0").kind == COMPANION_IGNORE);
    CHECK(parse("@TIME|1798700000|9999").kind == COMPANION_IGNORE);
    CHECK(parse("@TIME|1798700000").kind == COMPANION_IGNORE);
    CHECK(parse("@TIME|99999999999999999999999|0").kind == COMPANION_IGNORE);
    m = parse("@HR|72");
    CHECK(m.kind == COMPANION_HEART_RATE && m.arg[0] == 72);
    CHECK(parse("@HR|0").kind == COMPANION_IGNORE);
    CHECK(parse("@HR|72x").kind == COMPANION_IGNORE);
    CHECK(parse("@HR|").kind == COMPANION_IGNORE);
    m = parse("@ACT|480|26|11");
    CHECK(m.kind == COMPANION_ACTIVITY && m.arg[0] == 480 && m.arg[1] == 26 && m.arg[2] == 11);
    CHECK(parse("@ACT|480|26").kind == COMPANION_IGNORE);
    CHECK(parse("@ACT|480|26|25").kind == COMPANION_IGNORE);

    test_tv_remote();
    puts(failures ? "unit tests FAILED" : "unit tests passed");
    return failures != 0;
}
