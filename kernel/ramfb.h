#ifndef RAMFB_H
#define RAMFB_H

#include <stdint.h>

#define FB_WIDTH  396
#define FB_HEIGHT 484

void ramfb_init(void);
void fb_clear(uint32_t color);
void fb_present(int brightness_pct);
void fb_draw_ring(int cx, int cy, int r_out, int r_in, uint32_t num, uint32_t den,
                  uint32_t fg, uint32_t track);
void fb_fill_rect(int x, int y, int w, int h, uint32_t color);
void fb_draw_char(int x, int y, char c, uint32_t fg, int scale);
void fb_draw_string(int x, int y, const char *s, uint32_t fg, int scale);

#endif
