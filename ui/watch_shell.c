#include <stdint.h>
#include "watch_shell.h"
#include "tv_remote.h"
#include "vision_link.h"
#include "../kernel/platform.h"
#include "../kernel/ramfb.h"
#include "../kernel/timeutil.h"
#include "../kernel/uart.h"
#include "../kernel/version.h"
#include "bs_net.h"
#include "../link/bs_link.h"

#ifndef BS_NET_ERR_TIMEOUT
#error "BriansSoftwareNet is too old: update the checkout next to this repo, or run git submodule update --init"
#endif

#define C_WHITE  0x00FFFFFF
#define C_GREY   0x008E8E93
#define C_PANEL  0x00161F2C
#define C_RED    0x00FF3B30
#define C_GREEN  0x0034C759
#define C_BLUE   0x00007AFF
#define C_CYAN   0x005AC8FA
#define C_ORANGE 0x00FF9500

#define ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))

typedef enum {
    SCREEN_WATCH_FACE    = 0,
    SCREEN_APP_GRID      = 1,
    SCREEN_ACTIVITY      = 2,
    SCREEN_NETWORK       = 3,
    /* Everything from here on is a sub-app: SPACE returns to the grid. */
    SCREEN_HEART_RATE    = 4,
    SCREEN_STOPWATCH     = 5,
    SCREEN_NOTIFICATIONS = 6,
    SCREEN_WORKOUT       = 7,
    SCREEN_TIMER         = 8,
    SCREEN_SETTINGS      = 9,
    SCREEN_TV_REMOTE     = 10,
    SCREEN_VISION        = 11
} watch_screen_t;

static const char *const screen_names[] = {
    "FACE", "GRID", "ACTIVITY", "NETWORK", "HEART", "STOPWATCH",
    "NOTIFICATIONS", "WORKOUT", "TIMER", "SETTINGS", "TVREMOTE", "VISION"
};

static const struct {
    const char *name;
    uint32_t color;
    watch_screen_t screen;
} apps[] = {
    {"HEART RATE", C_RED,      SCREEN_HEART_RATE},
    {"WORKOUT",    C_GREEN,    SCREEN_WORKOUT},
    {"NETWORK",    C_BLUE,     SCREEN_NETWORK},
    {"MESSAGES",   0x00328CC8, SCREEN_NOTIFICATIONS},
    {"STOPWATCH",  C_ORANGE,   SCREEN_STOPWATCH},
    {"TIMER",      0x00AF52DE, SCREEN_TIMER},
    {"ACTIVITY",   0x00C2185B, SCREEN_ACTIVITY},
    {"SETTINGS",   C_GREY,     SCREEN_SETTINGS},
    {"TV REMOTE",  0x005856D6, SCREEN_TV_REMOTE},
    {"VISION",     0x00B8860B, SCREEN_VISION},
};
#define APP_COUNT ARRAY_LEN(apps)

static watch_screen_t current_screen;
static int crown_index;
static int dirty;
static uint64_t last_frame_key;

/* Settings (held in RAM; there is no storage driver yet) */
static int face_theme, clock_24h, brightness, setting_index;
static int utc_offset_min;
static int utc_offset_known; /* set by the phone or by hand, not just the default */
static int64_t rtc_adjust;   /* seconds to add to the RTC to get UTC */

/* Network screen */
static int net_up;
static char dns_result_str[20];
static char http_status_str[20];

/* Health data. There is no sensor on this machine, so these stay empty until
 * the phone supplies them. */
#define HR_FRESH_MS 60000u
static int hr_bpm;
static uint64_t hr_at_ms;
static int act_move, act_exercise, act_stand;
static int act_day;          /* day number the totals belong to */
#define GOAL_MOVE     600
#define GOAL_EXERCISE 30
#define GOAL_STAND    12

/* A pausable elapsed-time counter */
typedef struct {
    int running;
    uint64_t started_ms, banked_ms;
} span_t;

static span_t stopwatch, workout;
static uint64_t sw_lap_ms, sw_lap_mark;
static int sw_lap_count;

/* Countdown timer */
static span_t timer;
static int timer_minutes, timer_ringing;

/* Notifications, newest first */
#define NOTIF_MAX     8
#define NOTIF_VISIBLE 3
static struct { int id; char title[NOTIF_TITLE_MAX]; char body[NOTIF_BODY_MAX]; } notifs[NOTIF_MAX];
static int notif_count, notif_selected, notif_last_id;

static int being_found;     /* the headset asked the watch to show itself */

/* ---- helpers ---------------------------------------------------------- */

static char *put_str(char *p, const char *s) {
    while (*s) *p++ = *s++;
    *p = '\0';
    return p;
}

static char *put_int(char *p, int v, int min_digits) {
    char tmp[12];
    int n = 0;
    if (v < 0) { *p++ = '-'; v = -v; }
    do { tmp[n++] = (char)('0' + v % 10); v /= 10; } while (v || n < min_digits);
    while (n) *p++ = tmp[--n];
    *p = '\0';
    return p;
}

static int str_len(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}

static void draw_centered(int y, const char *s, uint32_t color, int scale) {
    int w = str_len(s) * 6 * scale - scale;
    fb_draw_string((FB_WIDTH - w) / 2, y, s, color, scale);
}

static uint64_t span_ms(const span_t *s) {
    return s->banked_ms + (s->running ? plat_ms() - s->started_ms : 0);
}

static void span_toggle(span_t *s) {
    if (s->running) s->banked_ms = span_ms(s);
    else s->started_ms = plat_ms();
    s->running = !s->running;
}

static void span_reset(span_t *s) {
    s->running = 0;
    s->banked_ms = 0;
}

/* MM:SS, or H:MM:SS from an hour up */
static char *put_clock(char *p, uint64_t ms) {
    int sec = (int)(ms / 1000);
    if (sec >= 3600) { p = put_int(p, sec / 3600, 1); *p++ = ':'; }
    p = put_int(p, sec / 60 % 60, 2);
    *p++ = ':';
    return put_int(p, sec % 60, 2);
}

static int64_t local_seconds(void) {
    return (int64_t)plat_rtc_seconds() + rtc_adjust + (int64_t)utc_offset_min * 60;
}

static int hr_is_fresh(void) {
    return hr_bpm && plat_ms() - hr_at_ms < HR_FRESH_MS;
}

/* Activity totals belong to one local day. */
static void roll_activity_day(void) {
    int day = (int)(local_seconds() / 86400);
    if (day != act_day) {
        act_day = day;
        act_move = act_exercise = act_stand = 0;
        dirty = 1;
    }
}

static uint64_t timer_left_ms(void) {
    uint64_t total = (uint64_t)timer_minutes * 60000, used = span_ms(&timer);
    return used >= total ? 0 : total - used;
}

static void go_to(watch_screen_t s) {
    if (s == SCREEN_TV_REMOTE && net_up) tv_remote_open((uint32_t)plat_ms());
    current_screen = s;
    dirty = 1;
    uart_puts("[shell] screen=");
    uart_puts(screen_names[s]);
    uart_puts("\n");
}

static void render(void);

/* ---- events ----------------------------------------------------------- */

static void run_network_probe(void) {
    if (!net_up) {
        put_str(dns_result_str, "NO NETWORK");
        put_str(http_status_str, "NO NETWORK");
        uart_puts("[Network] no network device\n");
        return;
    }
    /* The lookup blocks, so say what is happening first. */
    put_str(dns_result_str, "LOOKING UP...");
    put_str(http_status_str, "WAITING...");
    render();

    uint32_t ip = 0;
    if (bs_net_dns_lookup("example.com", &ip) != 0) {
        put_str(dns_result_str, "DNS FAILED");
        put_str(http_status_str, "NOT TRIED");
        uart_puts("[Network] DNS failed\n");
        return;
    }
    bs_net_format_ip(ip, dns_result_str);
    render();

    static char resp[4096];
    int status = 0;
    int n = bs_net_http_get("example.com", "/", resp, sizeof(resp));
    if (n >= 0 && bs_net_http_body(resp, n, &status) >= 0 && status > 0)
        put_int(put_str(http_status_str, "HTTP "), status, 3);
    else
        put_str(http_status_str, n == BS_NET_ERR_CONNECT ? "CONNECT FAILED" :
                                 n == BS_NET_ERR_TIMEOUT ? "TIMED OUT" : "BAD RESPONSE");
    uart_puts("[Network] example.com ");
    uart_puts(dns_result_str);
    uart_puts(" ");
    uart_puts(http_status_str);
    uart_puts("\n");
}

static void vision_send_message(int i) {
    char ev[BS_LINK_PAYLOAD_MAX] = "MSG|";
    bs_link_add_int(ev, notifs[i].id);
    bs_link_add(ev, "|");
    bs_link_add(ev, notifs[i].title);
    bs_link_add(ev, "|");
    bs_link_add(ev, notifs[i].body);
    vision_link_event(ev);
}

static void notif_add(const companion_msg_t *m) {
    if (notif_count < NOTIF_MAX) notif_count++;   /* else the oldest drops off */
    for (int i = notif_count - 1; i > 0; i--) notifs[i] = notifs[i - 1];
    put_str(notifs[0].title, m->title);
    put_str(notifs[0].body, m->body);
    notifs[0].id = ++notif_last_id;
    notif_selected = 0;
    vision_send_message(0);
}

static void notif_clear(int at) {
    char ev[BS_LINK_PAYLOAD_MAX] = "GONE|";
    if (at >= notif_count) return;
    uart_puts("[Messages] cleared: ");
    uart_puts(notifs[at].title);
    uart_puts("\n");
    bs_link_add_int(ev, notifs[at].id);
    vision_link_event(ev);
    notif_count--;
    for (int i = at; i < notif_count; i++) notifs[i] = notifs[i + 1];
    if (notif_selected > at) notif_selected--;
    if (notif_selected >= notif_count) notif_selected = notif_count ? notif_count - 1 : 0;
}

/* Something the headset asks for; the list is in vision_link.c. */
static void on_vision_event(const char *ev) {
    int32_t n;
    uart_puts("[Vision] ");
    uart_puts(ev);
    uart_puts("\n");
    if (bs_link_is(ev, "CLEAR") && bs_link_ints(ev, 1, &n, 1)) {
        for (int i = 0; i < notif_count; i++) if (notifs[i].id == n) { notif_clear(i); break; }
    } else if (bs_link_is(ev, "NOTE")) {
        char text[BS_LINK_PAYLOAD_MAX];
        companion_msg_t m;
        bs_link_field(ev, 1, 1, text, sizeof(text));
        companion_parse(text, &m);
        /* a note is only ever a note, whatever it starts with */
        if (m.kind == COMPANION_NOTIFY) watch_shell_on_companion_msg(&m);
    } else if (bs_link_is(ev, "WORKOUT")) {
        span_toggle(&workout);
    } else if (bs_link_is(ev, "TIMER")) {
        if (!timer_ringing) span_toggle(&timer);
    } else if (bs_link_is(ev, "SILENCE")) {
        timer_ringing = 0;
    } else if (bs_link_is(ev, "FIND") && bs_link_ints(ev, 1, &n, 1)) {
        being_found = n == 1;
    }
    dirty = 1;
}

/* What the headset shows about the watch. */
static void vision_tell_state(void) {
    const int v[] = {
        hr_is_fresh() ? hr_bpm : 0, act_move, act_exercise, act_stand, utc_offset_min, utc_offset_known,
        workout.running ? 1 : span_ms(&workout) ? 2 : 0, (int)(span_ms(&workout) / 1000),
        timer_ringing ? 3 : timer.running ? 1 : span_ms(&timer) ? 2 : 0, (int)((timer_left_ms() + 999) / 1000),
        being_found,
    };
    char s[BS_LINK_PAYLOAD_MAX] = "W";
    for (int i = 0; i < ARRAY_LEN(v); i++) {
        bs_link_add(s, "|");
        bs_link_add_int(s, v[i]);
    }
    vision_link_state(s);
}

void watch_shell_on_companion_msg(const companion_msg_t *m) {
    switch (m->kind) {
    case COMPANION_NOTIFY:
        notif_add(m);
        /* While the watch steers the headset, the message shows up there. */
        if (!timer_ringing && !(current_screen == SCREEN_VISION && vision_link_status()->paired))
            go_to(SCREEN_NOTIFICATIONS);
        break;
    case COMPANION_TIME:
        rtc_adjust = m->arg[0] - (int64_t)plat_rtc_seconds();
        utc_offset_min = (int)m->arg[1];
        utc_offset_known = 1;
        uart_puts("[clock] set by phone\n");
        break;
    case COMPANION_HEART_RATE:
        hr_bpm = (int)m->arg[0];
        hr_at_ms = plat_ms();
        break;
    case COMPANION_ACTIVITY:
        roll_activity_day();
        act_move = (int)m->arg[0];
        act_exercise = (int)m->arg[1];
        act_stand = (int)m->arg[2];
        break;
    default:
        uart_puts("[companion] ignored: empty or malformed\n");
        return;
    }
    dirty = 1;
}

void watch_shell_set_network(int up) {
    net_up = up;
    if (up) vision_link_start((plat_rtc_seconds() * 2654435761u) ^ ((uint32_t)plat_ms() << 20));
    dirty = 1;
}

void watch_shell_init(void) {
    current_screen = SCREEN_WATCH_FACE;
    brightness = 100;
    timer_minutes = 5;
    put_str(dns_result_str, "PRESS ENTER");
    put_str(http_status_str, "READY");
    act_day = (int)(local_seconds() / 86400);
    dirty = 1;
}

static void setting_activate(void) {
    switch (setting_index) {
    case 0: face_theme = (face_theme + 1) % 3; break;
    case 1: clock_24h = !clock_24h; break;
    case 2:
        utc_offset_min += 30;
        utc_offset_known = 1;
        if (utc_offset_min > 840) utc_offset_min = -720;
        break;
    case 3: brightness = brightness > 25 ? brightness - 25 : 100; break;
    case 4:
        uart_puts("\n[WatchOS] Shutting down...\n");
        plat_power_off();
    }
}
#define SETTING_COUNT 5

static void crown(int dir) {   /* -1 = up (W), +1 = down (S) */
    switch (current_screen) {
    case SCREEN_WATCH_FACE:
        face_theme = (face_theme + (dir < 0 ? 1 : 2)) % 3;
        break;
    case SCREEN_APP_GRID:
        crown_index = (crown_index + APP_COUNT + dir) % APP_COUNT;
        break;
    case SCREEN_NOTIFICATIONS:
        if (notif_count) notif_selected = (notif_selected + notif_count + dir) % notif_count;
        break;
    case SCREEN_SETTINGS:
        setting_index = (setting_index + SETTING_COUNT + dir) % SETTING_COUNT;
        break;
    case SCREEN_STOPWATCH:
        if (dir < 0) {
            if (!stopwatch.running) break;
            uint64_t now = span_ms(&stopwatch);
            sw_lap_ms = now - sw_lap_mark;
            sw_lap_mark = now;
            sw_lap_count++;
            uart_puts("[Stopwatch] Lap recorded\n");
        } else {
            span_reset(&stopwatch);
            sw_lap_ms = sw_lap_mark = 0;
            sw_lap_count = 0;
            uart_puts("[Stopwatch] Reset\n");
        }
        break;
    case SCREEN_TIMER:
        if (dir < 0) {
            if (timer_minutes < 99) timer_minutes++;
        } else if (span_ms(&timer)) {
            span_reset(&timer);
        } else if (timer_minutes > 1) {
            timer_minutes--;
        }
        break;
    case SCREEN_TV_REMOTE:
        tv_remote_press(dir < 0 ? TV_UP : TV_DOWN);
        break;
    case SCREEN_VISION:
        vision_link_event(dir < 0 ? "KEY|PREV" : "KEY|NEXT");
        break;
    case SCREEN_WORKOUT:
        if (dir > 0 && span_ms(&workout)) {
            int mins = (int)(span_ms(&workout) / 60000);
            char buf[48];
            put_str(put_int(put_str(buf, "[Workout] saved minutes="), mins, 1), "\n");
            uart_puts(buf);
            act_exercise += mins;
            span_reset(&workout);
            go_to(SCREEN_ACTIVITY);
        }
        break;
    default:
        break;
    }
}

static void enter(void) {
    switch (current_screen) {
    case SCREEN_APP_GRID:      go_to(apps[crown_index].screen); break;
    case SCREEN_NETWORK:       run_network_probe(); break;
    case SCREEN_NOTIFICATIONS: notif_clear(notif_selected); break;
    case SCREEN_WORKOUT:       span_toggle(&workout); break;
    case SCREEN_TIMER:         span_toggle(&timer); break;
    case SCREEN_SETTINGS:      setting_activate(); break;
    case SCREEN_TV_REMOTE:     tv_remote_press(TV_SELECT); break;
    case SCREEN_VISION:        vision_link_event("KEY|PINCH"); break;
    case SCREEN_STOPWATCH:
        span_toggle(&stopwatch);
        uart_puts(stopwatch.running ? "[Stopwatch] Started\n" : "[Stopwatch] Paused\n");
        break;
    default:
        break;
    }
}

/* Swipes and buttons that only the TV remote has. */
static int tv_key(char key) {
    static const struct { char key; tv_key_t press; } map[] = {
        {'a', TV_LEFT}, {'d', TV_RIGHT}, {'b', TV_BACK}, {'\b', TV_BACK}, {0x7F, TV_BACK},
        {'p', TV_PLAY}, {'=', TV_VOLUP}, {'+', TV_VOLUP}, {'-', TV_VOLDOWN}, {'m', TV_MENU},
    };
    for (int i = 0; i < ARRAY_LEN(map); i++) {
        if (map[i].key == key) {
            tv_remote_press(map[i].press);
            return 1;
        }
    }
    return 0;
}

/* The same for the Vision screen. */
static int vision_key(char key) {
    static const struct { char key; const char *event; } map[] = {
        {'a', "KEY|LEFT"}, {'d', "KEY|RIGHT"}, {'k', "KEY|UP"}, {'j', "KEY|DOWN"},
        {'b', "KEY|HOME"}, {'\b', "KEY|HOME"}, {0x7F, "KEY|HOME"}, {'r', "KEY|CENTER"},
        {'-', "KEY|LESS"}, {'=', "KEY|MORE"}, {'+', "KEY|MORE"},
    };
    if (key == 'x') {
        vision_link_enable(!vision_link_status()->enabled);
        uart_puts(vision_link_status()->enabled ? "[Vision] on\n" : "[Vision] off\n");
        return 1;
    }
    for (int i = 0; i < ARRAY_LEN(map); i++) {
        if (map[i].key == key) {
            vision_link_event(map[i].event);
            return 1;
        }
    }
    return 0;
}

void watch_shell_handle_key(char key) {
    if (key >= 'A' && key <= 'Z') key = (char)(key - 'A' + 'a');
    dirty = 1;
    if (timer_ringing) {       /* any key silences the timer */
        timer_ringing = 0;
        uart_puts("[Timer] dismissed\n");
        return;
    }
    if (being_found) {
        being_found = 0;
        uart_puts("[Vision] found\n");
        return;
    }
    if (key == ' ' || key == '\t') {
        go_to(current_screen >= SCREEN_HEART_RATE ? SCREEN_APP_GRID
                                                  : (watch_screen_t)((current_screen + 1) % 4));
    } else if ((current_screen == SCREEN_TV_REMOTE && tv_key(key)) ||
               (current_screen == SCREEN_VISION && vision_key(key))) {
        /* sent */
    } else if (key == 'w' || key == 'k') {
        crown(-1);
    } else if (key == 's' || key == 'j') {
        crown(+1);
    } else if (key == '\r' || key == '\n') {
        enter();
    }
}

/* ---- drawing ---------------------------------------------------------- */

static uint32_t accent(void) {
    static const uint32_t c[3] = {C_CYAN, C_GREEN, C_ORANGE};
    return c[face_theme];
}

static void render_bezel_and_crown(void) {
    fb_clear(0x00080B10);
    fb_fill_rect(12, 12, 372, 4, 0x002B3545);
    fb_fill_rect(12, 468, 372, 4, 0x002B3545);
    fb_fill_rect(12, 12, 4, 460, 0x002B3545);
    fb_fill_rect(380, 12, 4, 460, 0x002B3545);

    fb_fill_rect(386, 110 + crown_index * 12, 8, 44, C_CYAN);
    fb_fill_rect(386, 265, 6, 70, C_GREY);
}

static void render_watch_face(void) {
    static const char days[] = "SUNMONTUEWEDTHUFRISAT";
    static const char months[] = "JANFEBMARAPRMAYJUNJULAUGSEPOCTNOVDEC";
    datetime_t t;
    char buf[32], *p;
    time_from_unix(local_seconds(), &t);

    fb_draw_string(28, 28, "BRIANSWATCHOS", accent(), 2);
    fb_draw_string(net_up ? 332 : 284, 28, net_up ? "NET" : "OFFLINE", net_up ? C_GREEN : C_GREY, 2);

    int h = clock_24h ? t.hour : (t.hour + 11) % 12 + 1;
    p = put_int(buf, h, clock_24h ? 2 : 1);
    *p++ = ':';
    put_int(p, t.minute, 2);
    draw_centered(130, buf, C_WHITE, 8);

    p = buf;
    for (int i = 0; i < 3; i++) *p++ = days[t.weekday * 3 + i];
    *p++ = ' ';
    for (int i = 0; i < 3; i++) *p++ = months[(t.month - 1) * 3 + i];
    *p++ = ' ';
    p = put_int(p, t.day, 1);
    if (!clock_24h) put_str(p, t.hour < 12 ? "  AM" : "  PM");
    draw_centered(205, buf, accent(), 2);

    fb_fill_rect(28, 250, 340, 72, C_PANEL);
    p = put_str(buf, "HR: ");
    put_str(hr_is_fresh() ? put_int(p, hr_bpm, 1) : put_str(p, "--"), " BPM");
    fb_draw_string(44, 274, buf, C_RED, 3);

    fb_fill_rect(28, 336, 340, 72, C_PANEL);
    put_int(put_str(buf, "NOTIFS: "), notif_count, 1);
    fb_draw_string(44, 360, buf, C_CYAN, 3);

    fb_draw_string(36, 434, "SPACE:APPS  W-S:THEME", C_GREY, 2);
}

static void render_app_grid(void) {
    fb_draw_string(28, 28, "APP GRID", C_CYAN, 3);
    for (int i = 0; i < APP_COUNT; i++) {
        int row = i / 2;
        int x = 36 + (i % 2) * 170 + ((row % 2) * 14);
        int y = 70 + row * 72;
        if (i == crown_index) fb_fill_rect(x - 5, y - 5, 150, 68, C_WHITE);
        fb_fill_rect(x, y, 140, 58, apps[i].color);
        fb_draw_string(x + 11, y + 22, apps[i].name, C_WHITE, 2);
    }
    fb_draw_string(30, 436, "W-S:CROWN  ENTER:OPEN", C_GREY, 2);
}

static void activity_row(int y, const char *name, int v, int goal, const char *unit, uint32_t color) {
    char buf[32];
    char *p = put_int(put_str(buf, name), v, 1);
    *p++ = '/';
    put_str(put_int(p, goal, 1), unit);
    fb_draw_string(56, y, buf, color, 2);
}

static void render_activity_rings(void) {
    fb_draw_string(28, 28, "ACTIVITY RINGS", C_GREEN, 2);
    fb_draw_ring(198, 184, 122, 98, (uint32_t)act_move, GOAL_MOVE, C_RED, 0x002C1618);
    fb_draw_ring(198, 184, 92, 68, (uint32_t)act_exercise, GOAL_EXERCISE, C_GREEN, 0x00162C1D);
    fb_draw_ring(198, 184, 62, 38, (uint32_t)act_stand, GOAL_STAND, C_CYAN, 0x0016252C);

    activity_row(330, "MOVE ", act_move, GOAL_MOVE, " KCAL", C_RED);
    activity_row(358, "EXERCISE ", act_exercise, GOAL_EXERCISE, " MIN", C_GREEN);
    activity_row(386, "STAND ", act_stand, GOAL_STAND, " HRS", C_CYAN);

    fb_draw_string(36, 436, "SPACE:NETWORK SCREEN", C_GREY, 2);
}

static void render_network_screen(void) {
    char ip_buf[20], dns_buf[20];
    const bs_net_config_t *nc = bs_net_get_config();
    if (net_up) {
        bs_net_format_ip(nc->local_ip, ip_buf);
        bs_net_format_ip(nc->dns_ip, dns_buf);
    } else {
        put_str(ip_buf, "NO DEVICE");
        put_str(dns_buf, "--");
    }

    fb_draw_string(28, 28, "VIRTIO-NET + DNS", C_BLUE, 2);

    fb_fill_rect(26, 70, 344, 90, C_PANEL);
    fb_draw_string(38, 84, "IP:", C_GREY, 2);
    fb_draw_string(86, 84, ip_buf, C_GREEN, 2);
    if (net_up) fb_draw_string(290, 84, nc->dhcp_bound ? "DHCP" : "STATIC", C_GREY, 2);
    fb_draw_string(38, 120, "DNS:", C_GREY, 2);
    fb_draw_string(98, 120, dns_buf, C_CYAN, 2);

    fb_fill_rect(26, 178, 344, 110, C_PANEL);
    fb_draw_string(38, 192, "NSLOOKUP EXAMPLE.COM", C_WHITE, 2);
    fb_draw_string(38, 232, dns_result_str, C_ORANGE, 2);

    fb_fill_rect(26, 306, 344, 80, C_PANEL);
    fb_draw_string(38, 334, http_status_str, C_GREEN, 2);

    fb_draw_string(28, 436, "ENTER:NSLOOKUP+HTTP", C_GREY, 2);
}

static void render_heart_rate(void) {
    /* One stylised beat. It is drawn at the reported rate; it is not a
     * recording, which is why the screen does not call it an ECG. */
    static const int8_t beat[32] = {
         0,  0,  0,  0, -4, -8, -4,  0,  0,  0,  8, -42, 24, -6,  0,  0,
        -6, -12, -14, -8, 0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0
    };
    int live = hr_is_fresh();

    fb_draw_string(28, 28, "HEART RATE", C_RED, 2);
    fb_fill_rect(26, 72, 344, 170, 0x00180D10);
    for (int gx = 40; gx < 360; gx += 32) fb_fill_rect(gx, 76, 1, 162, 0x0033181E);

    /* 32 samples per beat, bpm beats per minute */
    uint32_t phase = live ? (uint32_t)(plat_ms() * (uint32_t)hr_bpm * 32 / 60000) : 0;
    int prev = 166;
    for (int i = 0; i < 110; i++) {
        int y = 166 + (live ? beat[((uint32_t)i + phase) % 32] : 0);
        if (!i) prev = y;
        /* join each sample to the one before it */
        fb_fill_rect(32 + i * 3, y < prev ? y : prev, 3,
                     (y < prev ? prev - y : y - prev) + 3, live ? C_RED : 0x00602020);
        prev = y;
    }

    char buf[8];
    if (live) put_int(buf, hr_bpm, 1);
    else put_str(buf, "--");
    fb_draw_string(36, 276, buf, C_WHITE, 7);
    fb_draw_string(180, 298, "BPM", C_RED, 3);

    fb_draw_string(32, 378, live ? "FROM PHONE" : "NO RECENT READING", live ? C_GREEN : C_GREY, 2);
    fb_draw_string(32, 436, "SPACE:BACK", C_GREY, 2);
}

static void render_stopwatch(void) {
    char buf[24], *p;
    uint64_t ms = span_ms(&stopwatch);
    fb_draw_string(28, 28, "STOPWATCH", C_ORANGE, 3);

    p = put_clock(buf, ms);
    *p++ = '.';
    put_int(p, (int)(ms / 100 % 10), 1);
    fb_fill_rect(26, 106, 344, 110, C_PANEL);
    draw_centered(138, buf, C_WHITE, 6);

    if (sw_lap_count) {
        p = put_int(put_str(buf, "LAP "), sw_lap_count, 1);
        *p++ = ' ';
        p = put_clock(p, sw_lap_ms);
        *p++ = '.';
        put_int(p, (int)(sw_lap_ms / 100 % 10), 1);
    } else {
        put_str(buf, "NO LAPS");
    }
    fb_draw_string(36, 250, buf, C_CYAN, 3);
    fb_draw_string(36, 310, stopwatch.running ? "RUNNING" : ms ? "PAUSED" : "READY",
                   stopwatch.running ? C_GREEN : C_ORANGE, 3);

    fb_draw_string(24, 404, "ENTER:START-STOP  W:LAP", C_GREY, 2);
    fb_draw_string(24, 436, "S:RESET      SPACE:BACK", C_GREY, 2);
}

static void render_timer(void) {
    char buf[24];
    uint64_t used = span_ms(&timer);
    fb_draw_string(28, 28, "TIMER", 0x00AF52DE, 3);

    fb_fill_rect(26, 106, 344, 110, C_PANEL);
    put_clock(buf, (timer_left_ms() + 999) / 1000 * 1000);
    draw_centered(138, buf, C_WHITE, 7);

    uint64_t total = (uint64_t)timer_minutes * 60000;
    fb_fill_rect(26, 236, 344, 12, C_PANEL);
    fb_fill_rect(26, 236, (int)(timer_left_ms() * 344 / total), 12, 0x00AF52DE);
    fb_draw_string(36, 290, timer.running ? "RUNNING" : used ? "PAUSED" : "READY",
                   timer.running ? C_GREEN : C_ORANGE, 3);

    fb_draw_string(24, 404, used ? "W:+1 MIN  S:RESET" : "W-S:MINUTES", C_GREY, 2);
    fb_draw_string(24, 436, "ENTER:START-STOP", C_GREY, 2);
}

static void render_alarm(const char *text, uint32_t bright, uint32_t dark) {
    int on = (plat_ms() / 500) & 1;
    fb_fill_rect(16, 16, 364, 452, on ? bright : dark);
    draw_centered(170, text, C_WHITE, 5);
    draw_centered(250, "ANY KEY TO DISMISS", C_WHITE, 2);
}

static void render_workout(void) {
    char buf[24];
    uint64_t ms = span_ms(&workout);
    fb_draw_string(28, 28, "WORKOUT", C_GREEN, 3);

    fb_fill_rect(26, 106, 344, 110, C_PANEL);
    put_clock(buf, ms);
    draw_centered(138, buf, C_WHITE, str_len(buf) > 5 ? 6 : 7);

    if (hr_is_fresh()) put_str(put_int(put_str(buf, "HR: "), hr_bpm, 1), " BPM");
    else put_str(buf, "HR: --");
    fb_draw_string(36, 250, buf, C_RED, 3);
    fb_draw_string(36, 310, workout.running ? "ACTIVE" : ms ? "PAUSED" : "READY",
                   workout.running ? C_GREEN : C_ORANGE, 3);

    fb_draw_string(24, 404, "ENTER:START-PAUSE", C_GREY, 2);
    fb_draw_string(24, 436, "S:FINISH    SPACE:BACK", C_GREY, 2);
}

/* Word-wraps s into at most `lines` lines of `cols` characters. */
static void draw_wrapped(int x, int y, const char *s, int cols, int lines, uint32_t color) {
    while (*s && lines--) {
        int n = 0, brk = 0;
        while (s[n] && n < cols) {
            if (s[n] == ' ') brk = n;
            n++;
        }
        if (s[n] && s[n] != ' ' && brk) n = brk;
        for (int i = 0; i < n; i++) {
            /* last line but text remains: mark the cut */
            char c = (!lines && s[n] && i >= n - 2) ? '.' : s[i];
            fb_draw_char(x + i * 12, y, c, color, 2);
        }
        s += n;
        while (*s == ' ') s++;
        y += 20;
    }
}

static void render_notifications(void) {
    fb_draw_string(28, 28, "BRIANSPHONE DRAWER", C_CYAN, 2);

    if (notif_count == 0) {
        fb_fill_rect(28, 160, 340, 100, C_PANEL);
        draw_centered(203, "NO NOTIFICATIONS", C_GREY, 2);
    } else {
        char buf[12], *p = put_int(buf, notif_selected + 1, 1);
        *p++ = '/';
        put_int(p, notif_count, 1);
        fb_draw_string(332, 28, buf, C_GREY, 2);

        int first = notif_selected < NOTIF_VISIBLE ? 0 : notif_selected - NOTIF_VISIBLE + 1;
        for (int i = first; i < notif_count && i < first + NOTIF_VISIBLE; i++) {
            int y = 70 + (i - first) * 108;
            if (i == notif_selected) fb_fill_rect(24, y - 4, 348, 102, C_CYAN);
            fb_fill_rect(28, y, 340, 94, C_PANEL);
            fb_draw_string(42, y + 8, notifs[i].title, C_CYAN, 2);
            draw_wrapped(42, y + 30, notifs[i].body, 26, 3, C_WHITE);
        }
    }

    fb_draw_string(24, 404, "W-S:SCROLL  ENTER:CLEAR", C_GREY, 2);
    fb_draw_string(24, 436, "SPACE:BACK TO APP GRID", C_GREY, 2);
}

static void render_tv_remote(void) {
    const tv_status_t *tv = tv_remote_status();
    fb_draw_string(28, 28, "TV REMOTE", 0x005856D6, 3);

    fb_fill_rect(26, 66, 344, 112, C_PANEL);
    if (!net_up) {
        fb_draw_string(38, 80, "NO NETWORK", C_GREY, 2);
    } else if (!tv->connected) {
        fb_draw_string(38, 80, tv->lost_presses ? "TV STOPPED ANSWERING" : "LOOKING FOR THE TV...", C_ORANGE, 2);
        draw_wrapped(38, 106, "ON THE TV: SETTINGS, WATCH AS A REMOTE, ON", 27, 3, C_GREY);
    } else {
        char buf[16];
        fb_draw_string(38, 80, tv->state, C_GREEN, 2);
        put_str(put_int(put_str(buf, "VOL "), tv->volume, 1), "%");
        fb_draw_string(358 - str_len(buf) * 12, 80, buf, C_GREY, 2);
        draw_wrapped(38, 106, tv->title[0] ? tv->title : "NOTHING PLAYING", 27, 3, tv->title[0] ? C_WHITE : C_GREY);
    }

    static const struct { const char *key, *does; } help[] = {
        {"W-S", "UP-DOWN"}, {"A-D", "LEFT-RIGHT"}, {"ENTER", "SELECT"}, {"P", "PLAY-PAUSE"},
        {"B", "BACK"}, {"- +", "VOLUME"}, {"M", "TV MENU"},
    };
    uint32_t c = tv->connected && net_up ? C_WHITE : 0x00505058;
    for (int i = 0; i < ARRAY_LEN(help); i++) {
        fb_draw_string(38, 200 + i * 32, help[i].key, c == C_WHITE ? accent() : c, 2);
        fb_draw_string(130, 200 + i * 32, help[i].does, c, 2);
    }
    fb_draw_string(24, 436, "SPACE:BACK TO APP GRID", C_GREY, 2);
}

static void render_vision(void) {
    const vision_status_t *v = vision_link_status();
    int live = net_up && v->paired;
    char buf[48];
    fb_draw_string(28, 28, "VISION", 0x00D9A520, 3);

    fb_fill_rect(26, 66, 344, 112, C_PANEL);
    if (!net_up) {
        fb_draw_string(38, 80, "NO NETWORK", C_GREY, 2);
    } else if (!v->enabled) {
        fb_draw_string(38, 80, "TURNED OFF", C_GREY, 2);
        fb_draw_string(38, 106, "X: TURN ON", C_GREY, 2);
    } else if (!v->connected) {
        fb_draw_string(38, 80, "LOOKING FOR VISION...", C_ORANGE, 2);
        draw_wrapped(38, 106, "START BRIANSSOFTWAREVISIONOS NEARBY", 27, 3, C_GREY);
    } else if (!v->paired) {
        put_str(put_str(buf, "CODE "), v->code);
        fb_draw_string(38, 76, buf, C_WHITE, 4);
        draw_wrapped(38, 118, "IN VISION: OPEN WATCH AND ALLOW THIS CODE", 27, 3, C_GREY);
    } else {
        fb_draw_string(38, 80, v->window[0] ? v->window : "CONNECTED", C_GREEN, 2);
        put_str(put_int(buf, v->immersion, 1), "%");
        fb_draw_string(358 - str_len(buf) * 12, 80, buf, C_GREY, 2);
        draw_wrapped(38, 110, v->control[0] ? v->control : "W-S TO CHOOSE", 27, 3, v->control[0] ? C_WHITE : C_GREY);
    }

    static const struct { const char *key, *does; } help[] = {
        {"W-S", "CHOOSE"}, {"ENTER", "PINCH"}, {"A-D", "TURN HEAD"}, {"K-J", "SCROLL"},
        {"- +", "IMMERSION"}, {"B", "HOME"}, {"R", "RECENTER"},
    };
    for (int i = 0; i < ARRAY_LEN(help); i++) {
        fb_draw_string(38, 200 + i * 32, help[i].key, live ? accent() : 0x00505058, 2);
        fb_draw_string(130, 200 + i * 32, help[i].does, live ? C_WHITE : 0x00505058, 2);
    }
    fb_draw_string(24, 436, v->enabled ? "SPACE:BACK    X:TURN OFF" : "SPACE:BACK TO APP GRID", C_GREY, 2);
}

static void render_settings(void) {
    static const char *const names[SETTING_COUNT] = {
        "THEME", "CLOCK", "UTC", "BRIGHTNESS", "POWER OFF"
    };
    static const char *const themes[3] = {"CYAN", "GREEN", "ORANGE"};
    fb_draw_string(28, 28, "SETTINGS", C_GREY, 3);
    for (int i = 0; i < SETTING_COUNT; i++) {
        int y = 74 + i * 62, off = utc_offset_min < 0 ? -utc_offset_min : utc_offset_min;
        char v[12] = "", *p;
        if (i == setting_index) fb_fill_rect(24, y - 4, 348, 60, accent());
        fb_fill_rect(28, y, 340, 52, C_PANEL);
        fb_draw_string(42, y + 19, names[i], i == 4 ? C_RED : C_WHITE, 2);
        if (i == 0) put_str(v, themes[face_theme]);
        else if (i == 1) put_str(v, clock_24h ? "24H" : "12H");
        else if (i == 2) {
            v[0] = utc_offset_min < 0 ? '-' : '+';
            p = put_int(v + 1, off / 60, 2);
            *p++ = ':';
            put_int(p, off % 60, 2);
        } else if (i == 3) put_str(put_int(v, brightness, 1), "%");
        fb_draw_string(354 - str_len(v) * 12, y + 19, v, accent(), 2);
    }
    fb_draw_string(28, 400, "BRIANSWATCHOS V" BWATCHOS_VERSION, C_GREY, 2);
    fb_draw_string(24, 436, "ENTER:CHANGE  SPACE:BACK", C_GREY, 2);
}

static void render(void) {
    render_bezel_and_crown();
    if (timer_ringing) render_alarm("TIME'S UP", 0x00AF52DE, 0x00301640);
    else if (being_found) render_alarm("OVER HERE", 0x00D9A520, 0x00403010);
    else switch (current_screen) {
    case SCREEN_WATCH_FACE:    render_watch_face(); break;
    case SCREEN_APP_GRID:      render_app_grid(); break;
    case SCREEN_ACTIVITY:      render_activity_rings(); break;
    case SCREEN_NETWORK:       render_network_screen(); break;
    case SCREEN_HEART_RATE:    render_heart_rate(); break;
    case SCREEN_STOPWATCH:     render_stopwatch(); break;
    case SCREEN_NOTIFICATIONS: render_notifications(); break;
    case SCREEN_WORKOUT:       render_workout(); break;
    case SCREEN_TIMER:         render_timer(); break;
    case SCREEN_SETTINGS:      render_settings(); break;
    case SCREEN_TV_REMOTE:     render_tv_remote(); break;
    case SCREEN_VISION:        render_vision(); break;
    }
    fb_present(brightness);
}

/* Changes whenever the current screen would look different without input. */
static uint64_t frame_key(void) {
    if (timer_ringing || being_found) return plat_ms() / 500;
    switch (current_screen) {
    case SCREEN_WATCH_FACE: return (uint64_t)(local_seconds() / 60) * 2 + (uint64_t)hr_is_fresh();
    case SCREEN_HEART_RATE: return hr_is_fresh() ? plat_ms() / 50 : 0;
    case SCREEN_STOPWATCH:  return span_ms(&stopwatch) / 100;
    case SCREEN_TIMER:      return (timer_left_ms() + 999) / 1000;
    case SCREEN_WORKOUT:    return span_ms(&workout) / 1000 * 2 + (uint64_t)hr_is_fresh();
    default:                return 0;
    }
}

void watch_shell_update(void) {
    roll_activity_day();
    if (current_screen == SCREEN_TV_REMOTE && net_up) {
        int was = tv_remote_status()->connected;
        if (tv_remote_poll((uint32_t)plat_ms())) dirty = 1;
        if (tv_remote_status()->connected != was) uart_puts(was ? "[TV] lost\n" : "[TV] connected\n");
    }
    if (net_up) {
        vision_status_t was = *vision_link_status();
        vision_tell_state();
        if (vision_link_poll((uint32_t)plat_ms(), on_vision_event) && current_screen == SCREEN_VISION) dirty = 1;
        const vision_status_t *v = vision_link_status();
        if (v->connected != was.connected) uart_puts(was.connected ? "[Vision] lost\n" : "[Vision] connected\n");
        if (v->pairings != was.pairings) {
            uart_puts("[Vision] paired\n");
            char sync[BS_LINK_PAYLOAD_MAX] = "SYNC|";
            bs_link_add_int(sync, notif_count);
            vision_link_event(sync);
            for (int i = notif_count - 1; i >= 0; i--) vision_send_message(i);
        }
        if (!v->connected && being_found) { being_found = 0; dirty = 1; }
    }
    if (timer.running && timer_left_ms() == 0) {
        span_reset(&timer);
        timer_ringing = 1;
        dirty = 1;
        uart_puts("[Timer] time's up\n");
    }
    uint64_t key = frame_key();
    if (dirty || key != last_frame_key) {
        dirty = 0;
        last_frame_key = key;
        render();
    }
}
