/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ui.h"
#include "engine-crc.h"
#include <stdint.h>
#include "../port/f3app.h"

#include "framebuffer.h"

#define EMBEDDED_MARKER 0x58443346u /* F3DX */

static int open_payload(const F3Api *api) {
    for (int slot = 0; slot < F3X_SLOTS; slot++) {
        char path[24];
        put(putn(put(path, "/user/hub/a"), slot, 2), ".f3x");
        int fd = api->fopen(path, "r");
        if (fd < 0) continue;
        F3xHeader h;
        u32 marker;
        int valid = api->fread(fd, &h, sizeof h) == sizeof h;
        if (valid) mcopy(&marker, h.reserved, sizeof marker);
        if (valid && h.magic == F3X_MAGIC && marker == EMBEDDED_MARKER &&
            h.image_size <= 0x8000u && h.reloc_len <= 0x2000u) {
            int offset = sizeof h + F3X_ICON_SIZE + h.image_size + h.reloc_len;
            int64_t (*seek)(int, int64_t, int) = (void *)0x2c1430c5u;
            u32 header[7];
            if (seek(fd, offset, 0) == offset &&
                api->fread(fd, header, sizeof header) == sizeof header &&
                header[0] == 0x31443346u && header[5] == ENGINE_CRC &&
                seek(fd, offset, 0) == offset) return fd;
        }
        api->fclose(fd);
    }
    return -1;
}

#define OPEN_ENGINE(api) open_payload(api)
#define ENGINE_OPEN_ERROR "Bundled engine missing"
#include "../launcher.c"

typedef struct {
    F3Api api;
    F3App *launcher;
    Icon image;
    lv_obj_t *canvas;
    lv_timer_t *timer;
    int pressed, x, y, tap;
} DoomView;

static void destroy(void *state) {
    DoomView *view = state;
    if (view->timer) lv_timer_del(view->timer);
    if (view->launcher) view->launcher->close(view->launcher);
    if (view->api.fb) app_free(view->api.fb);
    app_free(view);
}

static void refresh(lv_timer_t *timer) {
    DoomView *view = timer_user_data(timer);
    int tap = view->tap;
    view->tap = 0;
    view->launcher->tick(view->launcher, view->pressed, view->x, view->y, tap);
    F(0x2c2782a8, void, (lv_obj_t *))(view->canvas);
}

static void touch(lv_event_t *event) {
    DoomView *view = lv_event_get_user_data(event);
    u32 code = lv_event_get_code(event);
    if (code == EV_PRESSED || code == 2) {
        int point[2];
        F(0x2c279310, void, (lv_indev_t *, int *))(lv_indev_get_act(), point);
        if (point[0] >= 0 && point[1] >= 0) {
            view->x = point[0];
            view->y = point[1];
            view->pressed = 1;
        }
    } else if (code == EV_CLICKED) {
        view->pressed = 0;
        view->tap = 1;
    } else if (code == 3 || code == 8) {
        view->pressed = 0;
    }
}

static int back(void *state) { (void)state; return 0; }

static void exit_click(lv_event_t *event) {
    (void)event;
    wm_open(3, -1, 0, BACK_ANIM);
}

static void *create(lv_obj_t *root) {
    DoomView *view = app_malloc(sizeof *view);
    if (!view) return 0;
    fill8(view, 0, sizeof *view);
    view->api = (F3Api){
        .version = 1, .fb = app_malloc(F3_W * F3_H * sizeof(u16)), .width = F3_W, .height = F3_H,
        .malloc = light_alloc, .free = light_free, .ticks = light_ticks, .vibrate = light_vibrate,
        .rect = light_rect, .rrect = light_rrect, .disc = light_disc,
        .text = light_text, .ctext = light_ctext, .num = light_number,
        .fopen = light_open, .fread = light_read, .fwrite = light_write, .fclose = light_close,
    };
    if (!view->api.fb) goto fail;
    view->launcher = f3app_main(&view->api);
    if (!view->launcher) goto fail;
    view->timer = lv_timer_create(refresh, 33, view);
    if (!view->timer) goto fail;

    view->canvas = lv_img_create(root);
    view->image = (Icon){4u | (F3_W << 10) | (F3_H << 21), F3_W * F3_H * sizeof(u16), view->api.fb, 0};
    lv_img_set_src(view->canvas, &view->image);
    lv_obj_clear_flag(view->canvas, FL_SCROLLABLE);
    lv_obj_add_flag(view->canvas, FL_CLICKABLE);
    lv_obj_add_event_cb(view->canvas, touch, 0, view);

    lv_obj_t *exit = mk_box(root, 216, 0, 40, 30, 8, C_BTN_OFF);
    mk_text(exit, 0, 1, 40, FT_SMALL, C_WHITE, ALIGN_CENTER, "X");
    lv_obj_add_event_cb(exit, exit_click, EV_CLICKED, 0);
    return view;

fail:
    destroy(view);
    return 0;
}

APP_EXPORT(doom, "Doom Engine V8", 0, create, back, destroy)
