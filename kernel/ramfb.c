#include "ramfb.h"

extern void uart_puts(const char *s);

#define FW_CFG_DMA_ADDR ((volatile uint64_t *)0x09020010ULL)
#define FB_BASE         ((volatile uint32_t *)0x42000000ULL)

#define DMA_CTL_ERROR  0x01u
#define DMA_CTL_READ   0x02u
#define DMA_CTL_SKIP   0x04u
#define DMA_CTL_SELECT 0x08u
#define DMA_CTL_WRITE  0x10u

struct fw_cfg_dma_access {
    uint32_t control;
    uint32_t length;
    uint64_t address;
} __attribute__((packed));

struct ramfb_cfg {
    uint64_t addr;
    uint32_t fourcc;
    uint32_t flags;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
} __attribute__((packed));

static volatile struct fw_cfg_dma_access dma_acc __attribute__((aligned(16)));
static struct ramfb_cfg rf_cfg __attribute__((aligned(16)));
static uint32_t dir_count_be __attribute__((aligned(16)));
static struct {
    uint32_t size;
    uint16_t select;
    uint16_t reserved;
    char name[56];
} __attribute__((packed, aligned(16))) dir_entry;

static inline uint16_t bswap16(uint16_t x) {
    return (uint16_t)((x >> 8) | (x << 8));
}

static inline uint32_t bswap32(uint32_t x) {
    return ((x & 0xff000000u) >> 24) | ((x & 0x00ff0000u) >> 8) |
           ((x & 0x0000ff00u) << 8)  | ((x & 0x000000ffu) << 24);
}

static inline uint64_t bswap64(uint64_t x) {
    return ((uint64_t)bswap32((uint32_t)x) << 32) | bswap32((uint32_t)(x >> 32));
}

static int str_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a++ != *b++) return 0;
    }
    return *a == *b;
}

static void fw_cfg_dma_xfer(uint32_t control, void *buf, uint32_t len) {
    dma_acc.control = bswap32(control);
    dma_acc.length  = bswap32(len);
    dma_acc.address = bswap64((uint64_t)(uintptr_t)buf);
    __asm__ volatile("dsb sy" ::: "memory");
    *FW_CFG_DMA_ADDR = bswap64((uint64_t)(uintptr_t)&dma_acc);
    __asm__ volatile("dsb sy" ::: "memory");
    while (bswap32(dma_acc.control) & ~DMA_CTL_ERROR) {}
}

void ramfb_init(void) {
    /* Select FW_CFG_FILE_DIR (0x0019) and read 32-bit big-endian file count */
    fw_cfg_dma_xfer((0x0019u << 16) | DMA_CTL_SELECT | DMA_CTL_READ, &dir_count_be, 4);
    uint32_t count = bswap32(dir_count_be);

    for (uint32_t i = 0; i < count; i++) {
        fw_cfg_dma_xfer(DMA_CTL_READ, &dir_entry, sizeof(dir_entry));
        if (str_eq(dir_entry.name, "etc/ramfb")) {
            uint16_t sel = bswap16(dir_entry.select);
            rf_cfg.addr   = bswap64(0x42000000ULL);
            rf_cfg.fourcc = bswap32(0x34325258u); /* DRM_FORMAT_XRGB8888 ('XR24') */
            rf_cfg.flags  = 0;
            rf_cfg.width  = bswap32(FB_WIDTH);
            rf_cfg.height = bswap32(FB_HEIGHT);
            rf_cfg.stride = bswap32(FB_WIDTH * 4);
            fw_cfg_dma_xfer(((uint32_t)sel << 16) | DMA_CTL_SELECT | DMA_CTL_WRITE,
                            &rf_cfg, sizeof(rf_cfg));
            uart_puts("[ramfb] OK: 396x484 XRGB8888 active at 0x42000000\n");
            return;
        }
    }
    uart_puts("[ramfb] ERROR: etc/ramfb not found\n");
}

/* Everything is drawn here, then copied to the scanout buffer in one go,
 * so a half-drawn frame is never visible. */
static uint32_t back[FB_WIDTH * FB_HEIGHT];

void fb_clear(uint32_t color) {
    for (int i = 0; i < FB_WIDTH * FB_HEIGHT; i++) {
        back[i] = color;
    }
}

void fb_present(int brightness_pct) {
    uint32_t k = (uint32_t)(brightness_pct * 256 / 100);
    for (int i = 0; i < FB_WIDTH * FB_HEIGHT; i++) {
        uint32_t p = back[i];
        if (k < 256) {
            uint32_t rb = (((p & 0x00FF00FFu) * k) >> 8) & 0x00FF00FFu;
            uint32_t g  = (((p & 0x0000FF00u) * k) >> 8) & 0x0000FF00u;
            p = rb | g;
        }
        FB_BASE[i] = p;
    }
}

/* sin() over a quarter turn in 16 steps, scaled by 1024 */
static const int16_t qsin[17] = {
    0, 100, 200, 297, 392, 483, 569, 650, 724,
    792, 851, 903, 946, 980, 1004, 1019, 1024
};

/* a: angle in 1/1024ths of a turn */
static int isin(int a) {
    a &= 1023;
    int half = a >= 512;
    a &= 511;
    if (a > 256) a = 512 - a;
    int i = a >> 4, f = a & 15;
    int v = qsin[i];
    if (f) v += (qsin[i + 1] - qsin[i]) * f / 16;
    return half ? -v : v;
}

/* Ring filled clockwise from 12 o'clock to num/den of a turn. */
void fb_draw_ring(int cx, int cy, int r_out, int r_in, uint32_t num, uint32_t den,
                  uint32_t fg, uint32_t track) {
    if (den == 0) { num = 0; den = 1; }
    if (num > den) num = den;
    int a = (int)((uint64_t)num * 1024 / den);
    int ex = isin(a), ey = -isin(a + 256);

    for (int y = -r_out; y <= r_out; y++) {
        int py = cy + y;
        if (py < 0 || py >= FB_HEIGHT) continue;
        for (int x = -r_out; x <= r_out; x++) {
            int px = cx + x, d = x * x + y * y;
            if (px < 0 || px >= FB_WIDTH || d > r_out * r_out || d < r_in * r_in) continue;
            int after_start = x >= 0;
            int before_end  = x * ey - y * ex >= 0;
            int on = (a >= 1024) ? 1 : (a == 0) ? 0 :
                     (a <= 512) ? (after_start && before_end) : (after_start || before_end);
            back[py * FB_WIDTH + px] = on ? fg : track;
        }
    }
}

void fb_fill_rect(int x, int y, int w, int h, uint32_t color) {
    for (int dy = 0; dy < h; dy++) {
        int py = y + dy;
        if (py < 0 || py >= FB_HEIGHT) continue;
        for (int dx = 0; dx < w; dx++) {
            int px = x + dx;
            if (px < 0 || px >= FB_WIDTH) continue;
            back[py * FB_WIDTH + px] = color;
        }
    }
}

/* 5x7 font, one byte per column (bit 0 = top), ASCII 0x20-0x5F. Lowercase is
 * drawn as uppercase. */
static const uint8_t glyphs[64][5] = {
    {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x5F,0x00,0x00}, {0x00,0x07,0x00,0x07,0x00}, {0x14,0x7F,0x14,0x7F,0x14}, /*   ! " # */
    {0x24,0x2A,0x7F,0x2A,0x12}, {0x23,0x13,0x08,0x64,0x62}, {0x36,0x49,0x56,0x20,0x50}, {0x00,0x05,0x03,0x00,0x00}, /* $ % & ' */
    {0x00,0x1C,0x22,0x41,0x00}, {0x00,0x41,0x22,0x1C,0x00}, {0x2A,0x1C,0x7F,0x1C,0x2A}, {0x08,0x08,0x3E,0x08,0x08}, /* ( ) star + */
    {0x00,0x50,0x30,0x00,0x00}, {0x08,0x08,0x08,0x08,0x08}, {0x00,0x60,0x60,0x00,0x00}, {0x20,0x10,0x08,0x04,0x02}, /* , - . slash */
    {0x3E,0x51,0x49,0x45,0x3E}, {0x00,0x42,0x7F,0x40,0x00}, {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4B,0x31}, /* 0 1 2 3 */
    {0x18,0x14,0x12,0x7F,0x10}, {0x27,0x45,0x45,0x45,0x39}, {0x3C,0x4A,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03}, /* 4 5 6 7 */
    {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1E}, {0x00,0x36,0x36,0x00,0x00}, {0x00,0x56,0x36,0x00,0x00}, /* 8 9 : ; */
    {0x00,0x08,0x14,0x22,0x41}, {0x14,0x14,0x14,0x14,0x14}, {0x41,0x22,0x14,0x08,0x00}, {0x02,0x01,0x51,0x09,0x06}, /* < = > ? */
    {0x32,0x49,0x79,0x41,0x3E}, {0x7E,0x11,0x11,0x11,0x7E}, {0x7F,0x49,0x49,0x49,0x36}, {0x3E,0x41,0x41,0x41,0x22}, /* @ A B C */
    {0x7F,0x41,0x41,0x22,0x1C}, {0x7F,0x49,0x49,0x49,0x41}, {0x7F,0x09,0x09,0x09,0x01}, {0x3E,0x41,0x49,0x49,0x7A}, /* D E F G */
    {0x7F,0x08,0x08,0x08,0x7F}, {0x00,0x41,0x7F,0x41,0x00}, {0x20,0x40,0x41,0x3F,0x01}, {0x7F,0x08,0x14,0x22,0x41}, /* H I J K */
    {0x7F,0x40,0x40,0x40,0x40}, {0x7F,0x02,0x0C,0x02,0x7F}, {0x7F,0x04,0x08,0x10,0x7F}, {0x3E,0x41,0x41,0x41,0x3E}, /* L M N O */
    {0x7F,0x09,0x09,0x09,0x06}, {0x3E,0x41,0x51,0x21,0x5E}, {0x7F,0x09,0x19,0x29,0x46}, {0x46,0x49,0x49,0x49,0x31}, /* P Q R S */
    {0x01,0x01,0x7F,0x01,0x01}, {0x3F,0x40,0x40,0x40,0x3F}, {0x1F,0x20,0x40,0x20,0x1F}, {0x3F,0x40,0x38,0x40,0x3F}, /* T U V W */
    {0x63,0x14,0x08,0x14,0x63}, {0x07,0x08,0x70,0x08,0x07}, {0x61,0x51,0x49,0x45,0x43}, {0x00,0x7F,0x41,0x41,0x00}, /* X Y Z [ */
    {0x02,0x04,0x08,0x10,0x20}, {0x00,0x41,0x41,0x7F,0x00}, {0x04,0x02,0x01,0x02,0x04}, {0x40,0x40,0x40,0x40,0x40}, /* \ ] ^ _ */
};

static int glyph_index(char c) {
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    if (c < 0x20 || c > 0x5F) c = '?';
    return c - 0x20;
}

void fb_draw_char(int x, int y, char c, uint32_t fg, int scale) {
    int idx = glyph_index(c);
    for (int col = 0; col < 5; col++) {
        uint8_t bits = glyphs[idx][col];
        for (int row = 0; row < 7; row++) {
            if (bits & (1 << row)) {
                fb_fill_rect(x + col * scale, y + row * scale, scale, scale, fg);
            }
        }
    }
}

void fb_draw_string(int x, int y, const char *s, uint32_t fg, int scale) {
    while (*s) {
        fb_draw_char(x, y, *s++, fg, scale);
        x += 6 * scale;
    }
}
