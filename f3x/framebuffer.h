/* SPDX-License-Identifier: Apache-2.0 */
/* Framebuffer helpers adapted from the fit3-toolkit Light loader. */
#include "lightfont.h"

#define LIGHT_W F3_W
#define LIGHT_H F3_H

static void light_rect(u16 *fb, int x, int y, int w, int h, u16 color) {
    if (w <= 0 || h <= 0 || x >= LIGHT_W || y >= LIGHT_H || x <= -w || y <= -h) return;
    int right = x >= 0 && w > LIGHT_W - x ? LIGHT_W : x + w;
    int bottom = y >= 0 && h > LIGHT_H - y ? LIGHT_H : y + h;
    if (right > LIGHT_W) right = LIGHT_W;
    if (bottom > LIGHT_H) bottom = LIGHT_H;
    for (int row = y < 0 ? 0 : y; row < bottom; row++)
        for (int col = x < 0 ? 0 : x; col < right; col++)
            fb[row * LIGHT_W + col] = color;
}

static void light_rrect(u16 *fb, int x, int y, int w, int h, int r, u16 color) {
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r <= 0) { light_rect(fb, x, y, w, h, color); return; }
    if (r > LIGHT_H) r = LIGHT_H;
    light_rect(fb, x, y + r, w, h - 2 * r, color);
    int inset = r;
    for (int row = 0; row < r; row++) {
        int dy = r - row - 1;
        while (inset > 0 && (r - inset + 1) * (r - inset + 1) + dy * dy <= r * r) inset--;
        light_rect(fb, x + inset, y + row, w - 2 * inset, 1, color);
        light_rect(fb, x + inset, y + h - row - 1, w - 2 * inset, 1, color);
    }
}

static void light_disc(u16 *fb, int x, int y, int r, u16 color) {
    if (r < 0 || r > LIGHT_H) return;
    for (int dy = -r, dx = 0; dy <= r; dy++) {
        while (dx < r && (dx + 1) * (dx + 1) + dy * dy <= r * r) dx++;
        while (dx * dx + dy * dy > r * r) dx--;
        light_rect(fb, x - dx, y + dy, 2 * dx + 1, 1, color);
    }
}

static void light_text(u16 *fb, int x, int y, const char *s, int scale, u16 color) {
    if (scale <= 0 || scale > 32) return;
    for (; *s && x < LIGHT_W; s++, x += 8 * scale) {
        unsigned c = (u8)*s;
        if (c < 32 || c > 126) c = '?';
        for (int row = 0; row < 12; row++) {
            u8 bits = light_font[c - 32][row];
            for (int col = 0; bits; col++, bits >>= 1)
                if (bits & 1) light_rect(fb, x + col * scale, y + row * scale, scale, scale, color);
        }
    }
}

static void light_ctext(u16 *fb, int x, int y, const char *s, int scale, u16 color) {
    int n = 0;
    while (s[n]) n++;
    if (scale > 0 && scale <= 32) light_text(fb, x - n * 4 * scale, y, s, scale, color);
}

static void light_number(u16 *fb, int x, int y, int value, int scale, u16 color) {
    char buf[12], *p = buf;
    if (value < 0) *p++ = '-';
    putn(p, value < 0 ? 0u - (u32)value : (u32)value, 1);
    light_text(fb, x, y, buf, scale, color);
}

static void *light_alloc(u32 size) { return app_malloc(size); }
static void light_free(void *ptr) { app_free(ptr); }
static u32 light_ticks(void) { return lv_tick_get(); }
static void light_vibrate(int id) { motor_once(id, 1); }
static int light_open(const char *path, const char *mode) { return f_open(path, mode); }
static int light_read(int fd, void *data, u32 size) { return f_read(fd, data, size); }
static int light_write(int fd, const void *data, u32 size) { return f_write(fd, data, size); }
static int light_close(int fd) { return (int)f_close(fd); }
