#include <stdint.h>
#include "../kernel/ramfb.h"
#include "../kernel/uart.h"
#include "../kernel/net.h"

typedef enum {
    SCREEN_WATCH_FACE    = 0,
    SCREEN_APP_GRID      = 1,
    SCREEN_ACTIVITY      = 2,
    SCREEN_NETWORK       = 3,
    SCREEN_HEART_RATE    = 4,
    SCREEN_STOPWATCH     = 5,
    SCREEN_NOTIFICATIONS = 6
} watch_screen_t;

static watch_screen_t current_screen = SCREEN_WATCH_FACE;
static int crown_index = 0;
static int face_theme = 0;

/* Network screen state */
static char dns_result_str[32] = "PRESS ENTER TO TEST";
static char http_status_str[32] = "READY";

/* Heart Rate ECG state */
static uint32_t bpm_current = 72;
static uint32_t ecg_phase = 0;

/* Stopwatch state (in tenths of a second) */
static int sw_running = 0;
static uint32_t sw_tenths = 0;
static uint32_t sw_lap_tenths = 0;

/* BriansPhone Companion Notification Drawer state */
static int notif_selected = 0;
static int notif_count = 3;
static const char *notif_titles[3] = {
    "BRIANSPHONE SYNC",
    "MESSAGES: SOPHIE",
    "ACTIVITY GOAL"
};
static const char *notif_bodies[3] = {
    "CONNECTED VIA BLE-IPC",
    "LUNCH AT 12:30 PM?",
    "MOVE RING 80% COMPLETE"
};

static const char *app_names[6] = {
    "HEART RATE",
    "WORKOUT",
    "NETWORK",
    "MESSAGES",
    "TIMER",
    "SETTINGS"
};

static const uint32_t app_colors[6] = {
    0x00FF3B30,
    0x0034C759,
    0x00007AFF,
    0x005AC8FA,
    0x00FF9500,
    0x008E8E93
};

static void format_uint2(uint32_t v, char out[3]) {
    out[0] = (char)('0' + ((v / 10) % 10));
    out[1] = (char)('0' + (v % 10));
    out[2] = '\0';
}

static void run_network_probe(void) {
    uart_puts("[Network] Running nslookup example.com...\n");
    uint32_t resolved = 0;
    if (net_dns_lookup("example.com", &resolved) == 0) {
        net_format_ip(resolved, dns_result_str);
        uart_puts("[nslookup] example.com -> ");
        uart_puts(dns_result_str);
        uart_puts("\n");
    } else {
        const char *err = "DNS TIMEOUT";
        for (int i = 0; i < 12; i++) dns_result_str[i] = err[i];
    }

    static char body[1024];
    int rx = net_http_get("example.com", "/", body, sizeof(body));
    if (rx > 0) {
        const char *ok = "HTTP 200 OK";
        for (int i = 0; i < 12; i++) http_status_str[i] = ok[i];
    } else {
        const char *fail = "HTTP ERR";
        for (int i = 0; i < 9; i++) http_status_str[i] = fail[i];
    }
}

static char live_companion_title[32] = "BRIANSPHONE SYNC";
static char live_companion_body[32]  = "UDP :5555 LISTENING";

void watch_shell_on_companion_msg(const char *msg) {
    int i = 0;
    while (msg[i] && msg[i] != '\n' && msg[i] != '\r' && i < 24) {
        live_companion_body[i] = msg[i];
        i++;
    }
    live_companion_body[i] = '\0';
    notif_titles[0] = live_companion_title;
    notif_bodies[0] = live_companion_body;
    if (notif_count == 0) notif_count = 1;
    current_screen = SCREEN_NOTIFICATIONS;
}

void watch_shell_init(void) {
    notif_titles[0] = live_companion_title;
    notif_bodies[0] = live_companion_body;
    current_screen = SCREEN_WATCH_FACE;
    crown_index = 0;
    face_theme = 0;
    sw_running = 0;
    sw_tenths = 0;
    notif_selected = 0;
}

void watch_shell_tick(uint32_t tick) {
    ecg_phase = (ecg_phase + 2) % 64;
    if ((tick % 5) == 0) {
        bpm_current = 68 + (tick % 9);
    }
    if (sw_running) {
        sw_tenths += 2;
    }
}

void watch_shell_handle_key(char key) {
    if (key == ' ' || key == '\t') {
        /* Side Button: return to App Grid from any sub-app, or cycle main screens */
        if (current_screen >= SCREEN_HEART_RATE) {
            current_screen = SCREEN_APP_GRID;
        } else {
            current_screen = (watch_screen_t)((current_screen + 1) % 4);
        }
    } else if (key == 'w' || key == 'W' || key == 'k' || key == 'K') {
        if (current_screen == SCREEN_WATCH_FACE) face_theme = (face_theme + 1) % 3;
        else if (current_screen == SCREEN_APP_GRID) crown_index = (crown_index + 5) % 6;
        else if (current_screen == SCREEN_NOTIFICATIONS && notif_count > 0) {
            notif_selected = (notif_selected + notif_count - 1) % notif_count;
        } else if (current_screen == SCREEN_STOPWATCH) {
            sw_lap_tenths = sw_tenths;
            uart_puts("[Stopwatch] Lap recorded\n");
        }
    } else if (key == 's' || key == 'S' || key == 'j' || key == 'J') {
        if (current_screen == SCREEN_WATCH_FACE) face_theme = (face_theme + 2) % 3;
        else if (current_screen == SCREEN_APP_GRID) crown_index = (crown_index + 1) % 6;
        else if (current_screen == SCREEN_NOTIFICATIONS && notif_count > 0) {
            notif_selected = (notif_selected + 1) % notif_count;
        } else if (current_screen == SCREEN_STOPWATCH) {
            sw_running = 0;
            sw_tenths = 0;
            sw_lap_tenths = 0;
            uart_puts("[Stopwatch] Reset\n");
        }
    } else if (key == '\r' || key == '\n') {
        if (current_screen == SCREEN_APP_GRID) {
            if (crown_index == 0) current_screen = SCREEN_HEART_RATE;
            else if (crown_index == 1) current_screen = SCREEN_ACTIVITY;
            else if (crown_index == 2) current_screen = SCREEN_NETWORK;
            else if (crown_index == 3) current_screen = SCREEN_NOTIFICATIONS;
            else if (crown_index == 4) current_screen = SCREEN_STOPWATCH;
        } else if (current_screen == SCREEN_NETWORK) {
            run_network_probe();
        } else if (current_screen == SCREEN_STOPWATCH) {
            sw_running = !sw_running;
            uart_puts(sw_running ? "[Stopwatch] Started\n" : "[Stopwatch] Paused\n");
        } else if (current_screen == SCREEN_HEART_RATE) {
            bpm_current = 76;
            ecg_phase = 14;
        } else if (current_screen == SCREEN_NOTIFICATIONS) {
            if (notif_count > 0) {
                notif_count--;
                if (notif_selected >= notif_count && notif_count > 0) notif_selected = notif_count - 1;
                uart_puts("[BriansPhone] Notification cleared\n");
            }
        }
    }
}

static void render_bezel_and_crown(void) {
    fb_clear(0x00080B10);
    fb_fill_rect(12, 12, 372, 4, 0x002B3545);
    fb_fill_rect(12, 468, 372, 4, 0x002B3545);
    fb_fill_rect(12, 12, 4, 460, 0x002B3545);
    fb_fill_rect(380, 12, 4, 460, 0x002B3545);

    int crown_y = 110 + (crown_index * 14);
    fb_fill_rect(386, crown_y, 8, 44, 0x005AC8FA);
    fb_fill_rect(386, 265, 6, 70, 0x008E8E93);
}

static void render_watch_face(void) {
    uint32_t accent = (face_theme == 0) ? 0x005AC8FA :
                      (face_theme == 1) ? 0x0034C759 : 0x00FF9500;

    fb_draw_string(28, 28, "BRIANSWATCHOS", accent, 2);
    fb_draw_string(305, 28, "98%", 0x0034C759, 2);

    fb_draw_string(82, 130, "10:40", 0x00FFFFFF, 8);
    fb_draw_string(96, 205, "WED DEC 30", accent, 2);

    fb_fill_rect(28, 250, 340, 72, 0x00161F2C);
    fb_draw_string(44, 274, "HR: 72 BPM", 0x00FF3B30, 3);

    fb_fill_rect(28, 336, 340, 72, 0x00161F2C);
    fb_draw_string(44, 360, "NOTIFS: 3", 0x005AC8FA, 3);

    fb_draw_string(36, 434, "SPACE:APPS  W-S:THEME", 0x008E8E93, 2);
}

static void render_app_grid(void) {
    fb_draw_string(28, 28, "APP GRID", 0x005AC8FA, 3);
    for (int i = 0; i < 6; i++) {
        int col = i % 2;
        int row = i / 2;
        int x = 36 + col * 170 + ((row % 2) * 14);
        int y = 84 + row * 114;
        if (i == crown_index) fb_fill_rect(x - 6, y - 6, 152, 96, 0x00FFFFFF);
        fb_fill_rect(x, y, 140, 84, app_colors[i]);
        fb_draw_string(x + 12, y + 34, app_names[i], 0x00FFFFFF, 2);
    }
    fb_draw_string(30, 436, "W-S:CROWN  ENTER:OPEN", 0x008E8E93, 2);
}

static void render_activity_rings(void) {
    fb_draw_string(28, 28, "ACTIVITY RINGS", 0x0034C759, 2);
    fb_draw_string(32, 90, "MOVE: 480-600 KCAL", 0x00FF3B30, 2);
    fb_fill_rect(32, 118, 332, 34, 0x002C1618);
    fb_fill_rect(32, 118, 265, 34, 0x00FF3B30);

    fb_draw_string(32, 185, "EXERCISE: 26-30 MIN", 0x0034C759, 2);
    fb_fill_rect(32, 213, 332, 34, 0x00162C1D);
    fb_fill_rect(32, 213, 288, 34, 0x0034C759);

    fb_draw_string(32, 280, "STAND: 11-12 HRS", 0x005AC8FA, 2);
    fb_fill_rect(32, 308, 332, 34, 0x0016252C);
    fb_fill_rect(32, 308, 304, 34, 0x005AC8FA);

    fb_draw_string(36, 436, "SPACE:NETWORK SCREEN", 0x008E8E93, 2);
}

static void render_network_screen(void) {
    const net_config_t *nc = net_get_config();
    char ip_buf[20], dns_buf[20];
    net_format_ip(nc->local_ip, ip_buf);
    net_format_ip(nc->dns_ip, dns_buf);

    fb_draw_string(28, 28, "VIRTIO-NET + DNS", 0x00007AFF, 2);

    fb_fill_rect(26, 70, 344, 90, 0x00161F2C);
    fb_draw_string(38, 84, "IP:", 0x008E8E93, 2);
    fb_draw_string(86, 84, ip_buf, 0x0034C759, 2);
    fb_draw_string(38, 120, "DNS:", 0x008E8E93, 2);
    fb_draw_string(98, 120, dns_buf, 0x005AC8FA, 2);

    fb_fill_rect(26, 178, 344, 110, 0x00161F2C);
    fb_draw_string(38, 192, "NSLOOKUP EXAMPLE.COM", 0x00FFFFFF, 2);
    fb_draw_string(38, 232, dns_result_str, 0x00FF9500, 2);

    fb_fill_rect(26, 306, 344, 80, 0x00161F2C);
    fb_draw_string(38, 334, http_status_str, 0x0034C759, 2);

    fb_draw_string(28, 436, "ENTER:NSLOOKUP+HTTP", 0x008E8E93, 2);
}

static void render_heart_rate_ecg(void) {
    /* 64-sample P-QRS-T cardiac waveform offset table */
    static const int8_t ecg_wave[64] = {
         0,  0,  0,  0, -4, -8, -4,  0,  0,  0,  8, -42, 24, -6,  0,  0,
        -6, -12, -14, -8, 0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
         0,  0,  0,  0, -4, -8, -4,  0,  0,  0,  8, -42, 24, -6,  0,  0,
        -6, -12, -14, -8, 0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0
    };

    fb_draw_string(28, 28, "HEART RATE ECG", 0x00FF3B30, 2);

    /* Live ECG Graph Container */
    fb_fill_rect(26, 72, 344, 170, 0x00180D10);
    for (int gx = 40; gx < 360; gx += 32) {
        fb_fill_rect(gx, 76, 1, 162, 0x0033181E);
    }

    int base_y = 166;
    for (int x = 0; x < 330; x += 3) {
        uint32_t sample_idx = ((uint32_t)(x / 3) + ecg_phase) % 64;
        int y = base_y + ecg_wave[sample_idx];
        fb_fill_rect(32 + x, y, 4, 4, 0x00FF3B30);
    }

    char bpm_str[4];
    format_uint2(bpm_current, bpm_str);
    fb_draw_string(36, 276, bpm_str, 0x00FFFFFF, 7);
    fb_draw_string(140, 298, "BPM LIVE", 0x00FF3B30, 3);

    fb_draw_string(32, 378, "SINUS RHYTHM NORMAL", 0x0034C759, 2);
    fb_draw_string(32, 436, "ENTER:PULSE  SPACE:BACK", 0x008E8E93, 2);
}

static void render_stopwatch(void) {
    fb_draw_string(28, 28, "STOPWATCH", 0x00FF9500, 3);

    uint32_t total_sec = sw_tenths / 10;
    uint32_t mins = (total_sec / 60) % 100;
    uint32_t secs = total_sec % 60;
    uint32_t tenths = sw_tenths % 10;

    char mm[3], ss[3], tt[2];
    format_uint2(mins, mm);
    format_uint2(secs, ss);
    tt[0] = (char)('0' + tenths);
    tt[1] = '\0';

    char time_buf[12];
    time_buf[0] = mm[0]; time_buf[1] = mm[1]; time_buf[2] = ':';
    time_buf[3] = ss[0]; time_buf[4] = ss[1]; time_buf[5] = '.';
    time_buf[6] = tt[0]; time_buf[7] = '\0';

    fb_fill_rect(26, 106, 344, 110, 0x00161F2C);
    fb_draw_string(48, 138, time_buf, 0x00FFFFFF, 6);

    /* Lap readout */
    uint32_t l_sec = sw_lap_tenths / 10;
    char l_mm[3], l_ss[3];
    format_uint2((l_sec / 60) % 100, l_mm);
    format_uint2(l_sec % 60, l_ss);
    char lap_buf[16];
    lap_buf[0] = 'L'; lap_buf[1] = 'A'; lap_buf[2] = 'P'; lap_buf[3] = ' ';
    lap_buf[4] = l_mm[0]; lap_buf[5] = l_mm[1]; lap_buf[6] = ':';
    lap_buf[7] = l_ss[0]; lap_buf[8] = l_ss[1]; lap_buf[9] = '\0';

    fb_draw_string(36, 250, lap_buf, 0x005AC8FA, 3);
    fb_draw_string(36, 310, sw_running ? "RUNNING" : "PAUSED",
                   sw_running ? 0x0034C759 : 0x00FF9500, 3);

    fb_draw_string(24, 404, "ENTER:START-STOP  W:LAP", 0x008E8E93, 2);
    fb_draw_string(24, 436, "S:RESET      SPACE:BACK", 0x008E8E93, 2);
}

static void render_notifications(void) {
    fb_draw_string(28, 28, "BRIANSPHONE DRAWER", 0x005AC8FA, 2);

    if (notif_count == 0) {
        fb_fill_rect(28, 160, 340, 100, 0x00161F2C);
        fb_draw_string(64, 198, "NO NOTIFICATIONS", 0x008E8E93, 2);
    } else {
        for (int i = 0; i < notif_count; i++) {
            int y = 76 + i * 108;
            if (i == notif_selected) {
                fb_fill_rect(24, y - 4, 348, 98, 0x005AC8FA);
            }
            fb_fill_rect(28, y, 340, 90, 0x00161F2C);
            fb_draw_string(42, y + 16, notif_titles[i], 0x005AC8FA, 2);
            fb_draw_string(42, y + 48, notif_bodies[i], 0x00FFFFFF, 2);
        }
    }

    fb_draw_string(24, 404, "W-S:SCROLL  ENTER:CLEAR", 0x008E8E93, 2);
    fb_draw_string(24, 436, "SPACE:BACK TO APP GRID", 0x008E8E93, 2);
}

void watch_shell_render_frame(uint32_t tick) {
    (void)tick;
    render_bezel_and_crown();
    if (current_screen == SCREEN_WATCH_FACE) render_watch_face();
    else if (current_screen == SCREEN_APP_GRID) render_app_grid();
    else if (current_screen == SCREEN_ACTIVITY) render_activity_rings();
    else if (current_screen == SCREEN_NETWORK) render_network_screen();
    else if (current_screen == SCREEN_HEART_RATE) render_heart_rate_ecg();
    else if (current_screen == SCREEN_STOPWATCH) render_stopwatch();
    else render_notifications();
}
