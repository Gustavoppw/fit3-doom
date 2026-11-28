/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "f3app.h"

#define PATH "/user/apps/fitdoom.f3d"
#ifndef OPEN_ENGINE
#define OPEN_ENGINE(api) ((api)->fopen(PATH, "r"))
#endif
#ifndef ENGINE_OPEN_ERROR
#define ENGINE_OPEN_ERROR "Send fitdoom.f3d first"
#endif
#define INK RGB(240,242,247)
#define BG RGB(11,20,30)

typedef struct { u32 magic, size, bss, entry, relocs, crc, reserved; } Header;
typedef struct {
    F3App app;
    const F3Api *api;
    F3App *child;
    u8 *module;
    int phase, fd;
    Header h;
    u32 capacity, position, previous, crc;
} Launcher;

static void splash(const F3Api *api, const char *status) {
    api->rect(api->fb, 0, 0, 256, 402, BG);
    api->ctext(api->fb, 128, 110, "DOOM ENGINE", 2, INK);
    api->ctext(api->fb, 128, 170, status, 1, INK);
}

static int read_exact(const F3Api *api, int fd, void *out, u32 size) {
    u8 *data = out;
    while (size) {
        int n = api->fread(fd, data, size);
        if (n <= 0 || (u32)n > size) return 0;
        data += n;
        size -= n;
    }
    return 1;
}

static u32 crc32(u32 crc, const u8 *data, u32 size) {
    while (size--) {
        crc ^= *data++;
        for (int i = 0; i < 8; i++) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1)));
    }
    return crc;
}

enum { OPEN, READ_IMAGE, ZERO_BSS, RELOCATE, START, ACTIVE, STOPPED };
#define SLICE 4096u

static void finish_file(Launcher *s) {
    if (s->fd >= 0) {
        s->api->fclose(s->fd);
        s->fd = -1;
    }
}

static void load_slice(Launcher *s) {
    const F3Api *api = s->api;
    Header *h = &s->h;
    const char *error = "Invalid engine image";

    switch (s->phase) {
    case OPEN:
        s->fd = OPEN_ENGINE(api);
        if (s->fd < 0) { error = ENGINE_OPEN_ERROR; break; }
        if (!read_exact(api, s->fd, h, sizeof *h) || h->magic != 0x31443346u || h->reserved ||
            h->size < 64 || h->size > 512 * 1024 || h->bss > 384 * 1024 ||
            (h->entry & 1) || h->entry > h->size - 2 || h->relocs > 16384) break;
        s->capacity = (h->size + h->bss + 7) & ~7u;
        s->module = api->malloc(s->capacity);
        if (!s->module) { error = "Not enough engine memory"; break; }
        s->phase = READ_IMAGE;
        splash(api, "Reading engine...");
        return;
    case READ_IMAGE: {
        u32 remain = h->size - s->position;
        u32 count = remain < SLICE ? remain : SLICE;
        u8 *out = s->module + s->position;
        if (!read_exact(api, s->fd, out, count)) break;
        s->crc = crc32(s->crc, out, count);
        s->position += count;
        if (s->position == h->size) {
            s->phase = ZERO_BSS;
            splash(api, "Preparing engine memory...");
        }
        return;
    }
    case ZERO_BSS: {
        u32 remain = s->capacity - s->position;
        u32 count = remain < 4 * SLICE ? remain : 4 * SLICE;
        u8 *out = s->module + s->position;
        for (u32 i = 0; i < count; i++) out[i] = 0;
        s->position += count;
        if (s->position == s->capacity) {
            s->position = 0;
            s->phase = RELOCATE;
            splash(api, "Checking engine...");
        }
        return;
    }
    case RELOCATE: {
        u32 buffer[128];
        u32 remain = h->relocs - s->position;
        u32 count = remain < sizeof buffer / sizeof buffer[0] ? remain : sizeof buffer / sizeof buffer[0];
        if (!read_exact(api, s->fd, buffer, count * 4)) break;
        s->crc = crc32(s->crc, (const u8 *)buffer, count * 4);
        for (u32 i = 0; i < count; i++) {
            u32 off = buffer[i];
            if ((off & 3) || off > h->size - 4 || ((s->position || i) && off <= s->previous))
                goto fail;
            u32 *address = (u32 *)(s->module + off);
            if (*address > s->capacity) goto fail;
            *address += (u32)s->module;
            s->previous = off;
        }
        s->position += count;
        if (s->position == h->relocs) {
            u8 trailer;
            if (~s->crc != h->crc || api->fread(s->fd, &trailer, 1) != 0) break;
            finish_file(s);
            s->phase = START;
            splash(api, "Launching engine...");
        }
        return;
    }
    case START: {
        __asm__ volatile("dsb\n\tisb" ::: "memory");
        F3App *(*entry)(const F3Api *) = (void *)(((u32)s->module + h->entry) | 1u);
        s->child = entry(api);
        if (s->child && s->child->tick) { s->phase = ACTIVE; return; }
        if (s->child && s->child->close) s->child->close(s->child);
        s->child = 0;
        error = "Engine could not start";
        break;
    }
    default:
        return;
    }

fail:
    finish_file(s);
    if (s->module) api->free(s->module);
    s->module = 0;
    s->phase = STOPPED;
    splash(api, error);
}

static int tick(F3App *app, int pressed, int x, int y, int tap) {
    Launcher *s = (Launcher *)app;
    if (s->phase == ACTIVE) return s->child->tick(s->child, pressed, x, y, tap);
    load_slice(s);
    return 1;
}

static void close_app(F3App *app) {
    Launcher *s = (Launcher *)app;
    finish_file(s);
    if (s->child && s->child->close) s->child->close(s->child);
    if (s->module) s->api->free(s->module);
    s->api->free(s);
}

F3App *f3app_main(const F3Api *api) {
    Launcher *s = api->malloc(sizeof *s);
    if (!s) return 0;
    s->app.tick = tick;
    s->app.close = close_app;
    s->api = api;
    s->module = 0;
    s->child = 0;
    s->phase = OPEN;
    s->fd = -1;
    s->position = s->previous = 0;
    s->crc = ~0u;
    splash(api, "Starting engine...");
    return &s->app;
}
