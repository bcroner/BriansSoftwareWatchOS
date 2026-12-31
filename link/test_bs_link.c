/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Two ends of the link over a simulated network that loses, repeats, delays and
 * damages datagrams. Runs on the build machine. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bs_link.h"

static int failures;
#define CHECK(c) do { if (!(c)) { failures++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

struct packet { int due, len, to; char d[BS_LINK_DATAGRAM_MAX]; };
static struct packet air[4096];
static int nair, loss;
static uint32_t now = 0xffff0000u;      /* the clock wraps during the test */

static bs_link_t end[2];                /* 0 watch, 1 vision */
static int expect[2], got[2];
static char last_state[2][BS_LINK_PAYLOAD_MAX];
static int connects[2];

static void tick(void) {
    char p[BS_LINK_PAYLOAD_MAX];
    now += 10;
    for (int i = 0; i < 2; i++) {
        struct packet k;
        for (int guard = 0; guard < 8 && (k.len = bs_link_poll(&end[i], now, k.d)) > 0; guard++) {
            CHECK(k.len < BS_LINK_DATAGRAM_MAX);
            int copies = rand() % 100 < loss ? 0 : rand() % 100 < loss ? 2 : 1;
            while (copies--) {
                k.to = !i;
                k.due = loss ? rand() % 12 : 0;
                if (nair < 4096) air[nair++] = k;
            }
        }
    }
    for (int i = 0; i < nair;) {
        if (air[i].due-- > 0) { i++; continue; }
        struct packet k = air[i];
        air[i] = air[--nair];
        if (loss && rand() % 50 == 0) k.d[rand() % 5] ^= 1 << rand() % 7;       /* as a checksum would reject */
        char *exact = malloc((size_t)k.len);                                    /* for the sanitizer */
        memcpy(exact, k.d, (size_t)k.len);
        int r = bs_link_receive(&end[k.to], now, exact, k.len, p);
        free(exact);
        if (r == BS_LINK_CONNECTED) connects[k.to]++;
        if (r == BS_LINK_STATE) strcpy(last_state[k.to], p);
        if (r == BS_LINK_EVENT) {
            CHECK(bs_link_is(p, "N") && atoi(p + 2) == expect[k.to]);
            expect[k.to]++;
            got[k.to]++;
        }
    }
}

static void run(int ms) { for (; ms > 0; ms -= 10) tick(); }

static void say(int who, int n) {
    char p[BS_LINK_PAYLOAD_MAX] = "N|";
    bs_link_add_int(p, n);
    while (!bs_link_send(&end[who], p)) tick();
}

int main(void) {
    char p[BS_LINK_PAYLOAD_MAX], d[BS_LINK_DATAGRAM_MAX];
    int32_t v[3];
    srand(7);

    bs_link_init(&end[0], 'W', 0xa1b2c3d4u, 1111);
    bs_link_init(&end[1], 'V', 0, 2222);
    CHECK(!bs_link_send(&end[0], "early"));
    run(1500);
    CHECK(end[0].up && end[1].up && end[1].watch_id == 0xa1b2c3d4u && connects[0] == 1 && connects[1] == 1);

    /* On a good network an event arrives within two polls. */
    say(0, 0);
    run(20);
    CHECK(got[1] == 1);
    bs_link_set_state(&end[1], "hello");
    run(100);
    CHECK(!strcmp(last_state[0], "hello"));

    /* Both ways at once over a terrible one: everything, once, in order. */
    loss = 30;
    int sent[2] = { 1, 0 };
    for (int i = 0; i < 400; i++) {
        int who = rand() % 2;
        say(who, sent[who]++);
        if (rand() % 3 == 0) tick();
    }
    run(60000);
    CHECK(got[1] == sent[0] && got[0] == sent[1]);
    CHECK(end[0].up && end[1].up && connects[0] == 1);

    /* Either side restarts; the other notices and the numbering starts over. */
    for (int who = 0; who < 2; who++) {
        bs_link_init(&end[who], who ? 'V' : 'W', who ? 0 : 0xa1b2c3d4u, 5000 + (uint32_t)who);
        nair = 0;
        expect[0] = expect[1] = got[0] = got[1] = 0;
        run(5000);
        CHECK(end[0].up && end[1].up && connects[!who] == 2 + who);
        for (int i = 0; i < 20; i++) { say(0, i); say(1, i); }
        run(20000);
        CHECK(got[0] == 20 && got[1] == 20);
    }

    /* Silence is noticed, and so is the return. */
    loss = 100;
    run(BS_LINK_LOST_MS + 200);
    CHECK(!end[0].up && !end[1].up && !end[0].queued);
    loss = 0;
    run(1500);
    CHECK(end[0].up && end[1].up);

    /* Quiet: the link stays up but says nothing. */
    end[0].quiet = 1;
    bs_link_set_state(&end[0], "secret");
    last_state[1][0] = 0;
    run(8000);
    CHECK(end[1].up && !last_state[1][0]);
    end[0].quiet = 0;
    run(100);
    CHECK(!strcmp(last_state[1], "secret"));

    /* Another watch's traffic, and noise. */
    CHECK(bs_link_receive(&end[0], now, "BSL1|V|99|1|1|0|0|E|x", 21, p) == BS_LINK_IGNORED);
    CHECK(bs_link_receive(&end[0], now, "BSL1|W|a1b2c3d4|1|1|0|0|E|x", 27, p) == BS_LINK_IGNORED);
    CHECK(bs_link_peek("BSL1|W|ff|1|1|0|0|A|", 20) == 0xff && !bs_link_peek("BSL1|W|ff|1|1|0|0|A", 19));
    CHECK(!bs_link_peek("BSL1|W|1ffffffff|1|1|0|0|A|", 27) && !bs_link_peek("BSL1|W|0|1|1|0|0|A|", 19));
    for (int i = 0; i < 300000; i++) {
        static const char good[] = "BSL1|V|a1b2c3d4|5001|5000|3|2|E|N|77|more";
        int len = rand() % (int)sizeof(good);
        char *x = malloc((size_t)len + 1);
        memcpy(x, good, (size_t)len);
        for (int k = rand() % 3; k && len; k--) x[rand() % len] = (char)rand();
        bs_link_t copy = end[0];
        bs_link_receive(&copy, now, x, len, p);
        CHECK(strlen(p) < sizeof(p));
        free(x);
    }

    /* Payload helpers */
    CHECK(bs_link_field("A|b c||d|e", 1, 0, d, 9) && !strcmp(d, "b c"));
    CHECK(bs_link_field("A|b c||d|e", 2, 0, d, 9) && !d[0]);
    CHECK(bs_link_field("A|b c||d|e", 3, 1, d, 9) && !strcmp(d, "d|e"));
    CHECK(!bs_link_field("A|b", 2, 0, d, 9));
    CHECK(bs_link_field("A|abcdefgh", 1, 0, d, 4) && !strcmp(d, "abc"));
    CHECK(bs_link_is("KEY|UP", "KEY") && !bs_link_is("KEYS|UP", "KEY") && !bs_link_is("KE", "KEY"));
    CHECK(bs_link_ints("X|-5|0|2147483647", 1, v, 3) && v[0] == -5 && v[1] == 0 && v[2] == 2147483647);
    CHECK(!bs_link_ints("X|5|", 1, v, 2) && !bs_link_ints("X|5x", 1, v, 1) && !bs_link_ints("X|99999999999", 1, v, 1));
    CHECK(!bs_link_ints("X|123456789012345678901234", 1, v, 1) && !bs_link_ints("X|--5", 1, v, 1));

    puts(failures ? "link tests FAILED" : "link tests passed");
    return failures != 0;
}
