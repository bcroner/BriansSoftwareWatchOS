#include <stdint.h>
#include "../kernel/ramfb.h"
#include "../kernel/uart.h"
#include "../kernel/net.h"

typedef enum {
    SCREEN_WATCH_FACE = 0,
    SCREEN_APP_GRID   = 1,
    SCREEN_ACTIVITY   = 2,
    SCREEN_NETWORK    = 3,
    SCREEN_COUNT      = 4
} watch_screen_t;

static watch_screen_t current_screen = SCREEN_WATCH_FACE;
static int crown_index = 0;
static int face_theme = 0;
static char dns_result_str[32] = "PRESS ENTER TO TEST";
static char http_status_str[32] = "READY";

static const char *app_names[6] = {
    "HEART RATE",
    "WORKOUT",
    "NETWORK",
    "MUSIC",
    "TIMER",
    "SETTINGS"
};

static const uint32_t app_colors[6] = {
    0x00FF3B30,
    0x0034C759,
    0x00007AFF,
    0x00FF2D55,
    0x00FF9500,
    0x008E8E93
};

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
        uart_puts("[nslookup] Failed\n");
    }

    static char body[1024];
    int rx = net_http_get("example.com", "/", body, sizeof(body));
    if (rx > 0) {
        const char *ok = "HTTP 200 OK";
        for (int i = 0; i < 12; i++) http_status_str[i] = ok[i];
        uart_puts("[http] GET https://example.com succeeded!\n");
    } else {
        const char *fail = "HTTP ERR";
        for (int i = 0; i < 9; i++) http_status_str[i] = fail[i];
    }
}

void watch_shell_init(void) {
    current_screen = SCREEN_WATCH_FACE;
    crown_index = 0;
    face_theme = 0;
}

void watch_shell_handle_key(char key) {
    if (key == ' ' || key == '\t') {
        current_screen = (watch_screen_t)((current_screen + 1) % SCREEN_COUNT);
    } else if (key == 'w' || key == 'W' || key == 'k' || key == 'K') {
        if (current_screen == SCREEN_WATCH_FACE) face_theme = (face_theme + 1) % 3;
        else crown_index = (crown_index + 5) % 6;
    } else if (key == 's' || key == 'S' || key == 'j' || key == 'J') {
        if (current_screen == SCREEN_WATCH_FACE) face_theme = (face_theme + 2) % 3;
        else crown_index = (crown_index + 1) % 6;
    } else if (key == '\r' || key == '\n') {
        if (current_screen == SCREEN_APP_GRID) {
            if (crown_index == 1) current_screen = SCREEN_ACTIVITY;
            else if (crown_index == 2) current_screen = SCREEN_NETWORK;
        } else if (current_screen == SCREEN_NETWORK) {
            run_network_probe();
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
    fb_draw_string(44, 274, "HR: 68 BPM", 0x00FF3B30, 3);

    fb_fill_rect(28, 336, 340, 72, 0x00161F2C);
    fb_draw_string(44, 360, "STEPS: 3420", 0x00FF9500, 3);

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

void watch_shell_render_frame(uint32_t tick) {
    (void)tick;
    render_bezel_and_crown();
    if (current_screen == SCREEN_WATCH_FACE) render_watch_face();
    else if (current_screen == SCREEN_APP_GRID) render_app_grid();
    else if (current_screen == SCREEN_ACTIVITY) render_activity_rings();
    else render_network_screen();
}
