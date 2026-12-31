/* Runs on the build machine: calendar and companion-protocol logic. */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "../kernel/timeutil.h"
#include "../ui/companion.h"

static int failures;
#define CHECK(c) do { if (!(c)) { failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static companion_msg_t parse(const char *s) {
    static char buf[256];
    companion_msg_t m;
    snprintf(buf, sizeof(buf), "%s", s);
    companion_parse(buf, &m);
    return m;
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

    puts(failures ? "unit tests FAILED" : "unit tests passed");
    return failures != 0;
}
