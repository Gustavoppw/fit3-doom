/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "f3app.h"
#include "fitdoom_save.h"
#include "doomgeneric.h"
#include "doomkeys.h"
#include "i_video.h"
#include <setjmp.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define WAD "/user/apps/doom.wad"
#define STACK_WORDS (24 * 1024 / sizeof(u32))
#define SLICE_MS 12u
#ifndef ZONE_KIB
#define ZONE_KIB 512
#endif
#define APP_HEADROOM_KIB 64u
#define VIDEO_KIB 63u
#define UI_MINIMUM_KIB 192u
#define UI_ZONE_HEADROOM_KIB 512u
#define UI_ZONE_APP_MIN_KIB 128u
#define GAME_Y 38
#define GAME_W 256
#define GAME_H 192
#define CONTROL_Y 232
#define CONTROL_H (F3_H - CONTROL_Y)
#define CONTROL_GRID 3
#define FILE_SLOTS 4
#define FILE_FIRST_FD 3
#define INK RGB(240,242,247)
#define TILE RGB(46,61,83)
#define ACTIVE RGB(43,111,87)
#define BG RGB(11,20,30)
#define HEAP_FREE_KIB ((u32 (*)(u32,u32))0x2c14a791u)
#define UI_ALLOC ((void *(*)(u32))0x2c28a659u)
#define UI_FREE ((void (*)(void *))0x2c28a669u)

typedef union Allocation Allocation;
union Allocation {
    struct {
        Allocation *prev, *next;
        size_t size;
    } block;
    uint64_t alignment;
};

typedef struct {
    int descriptor;
    int open;
} EngineFile;

typedef struct {
    F3App app;
    const F3Api *api;
    Allocation *allocations;
    jmp_buf exit;
    u32 *stack, *caller_sp, *worker_sp;
    u32 slice_start, requested;
    void *zone, *ui_video;
    u32 zone_kib;
    int video_in_ui, zone_in_ui;
    int preflight, armed;
    unsigned io_count;
    EngineFile files[FILE_SLOTS];
    int initialized, failed, held;
    char error[157];
    unsigned read, write;
    struct { unsigned char key; unsigned char down; } queue[16];
} FitDoom;

enum { CHECK_WAD, CHECK_RAM, RESERVE_RAM, START_GAME, RUN_GAME };
static FitDoom *game;
extern struct color colors[256];

/* Both contexts run on the same GUI task and never execute concurrently. */
__attribute__((naked, noinline)) static void resume_context(u32 **from, u32 *to) {
    __asm__ volatile(
        "stmdb sp!, {r3-r11, lr}\n"
        "str sp, [r0]\n"
        "mov sp, r1\n"
        "ldmia sp!, {r3-r11, pc}\n");
}

static void yield_engine(void) {
    resume_context(&game->worker_sp, game->caller_sp);
}

static void yield_after_io(void) {
    if (++game->io_count >= 16 || game->api->ticks() - game->slice_start >= SLICE_MS)
        yield_engine();
}

static const struct {
    short key;
    const char *label;
} controls[CONTROL_GRID * CONTROL_GRID] = {
    {KEY_ENTER, "OK"},       {KEY_UPARROW, "FORWARD"}, {KEY_FIRE, "FIRE"},
    {KEY_LEFTARROW, "LEFT"},  {KEY_DOWNARROW, "BACK"}, {KEY_RIGHTARROW, "RIGHT"},
    {KEY_ESCAPE, "MENU"},     {KEY_USE, "USE"},        {'2', "WEAPON 2"},
};

/* Round up grid edges to match the cells used for touch input. */
static int control_edge(int cell, int span) {
    return (cell * span + CONTROL_GRID - 1) / CONTROL_GRID;
}

static void draw_controls(void) {
    const F3Api *api = game->api;
    for (int i = 0; i < CONTROL_GRID * CONTROL_GRID; i++) {
        int col = i % CONTROL_GRID, row = i / CONTROL_GRID;
        int x = control_edge(col, F3_W);
        int y = CONTROL_Y + control_edge(row, CONTROL_H);
        int w = control_edge(col + 1, F3_W) - x;
        int h = CONTROL_Y + control_edge(row + 1, CONTROL_H) - y;
        u16 color = game->held == controls[i].key ? ACTIVE : TILE;
        api->rrect(api->fb, x + 1, y + 1, w - 2, h - 2, 9, color);
        api->ctext(api->fb, x + w/2, y + (h - 12)/2, controls[i].label, 1, INK);
    }
}

void *__wrap_malloc(size_t size) {
    if (!game || size > 8u * 1024u * 1024u) return NULL;
    Allocation *a = game->api->malloc(sizeof *a + (size ? size : 1));
    if (!a) return NULL;
    a->block.prev = NULL;
    a->block.next = game->allocations;
    a->block.size = size;
    if (a->block.next) a->block.next->block.prev = a;
    game->allocations = a;
    return a + 1;
}
void __wrap_free(void *ptr) {
    if (!ptr) return;
    Allocation *a = (Allocation *)ptr - 1;
    if (a->block.prev) a->block.prev->block.next = a->block.next;
    else game->allocations = a->block.next;
    if (a->block.next) a->block.next->block.prev = a->block.prev;
    game->api->free(a);
}
void *__wrap_realloc(void *ptr, size_t size) {
    if (!ptr) return __wrap_malloc(size);
    if (!size) { __wrap_free(ptr); return NULL; }
    void *next = __wrap_malloc(size);
    if (!next) return NULL;
    size_t old = ((Allocation *)ptr - 1)->block.size;
    memcpy(next, ptr, size < old ? size : old);
    __wrap_free(ptr);
    return next;
}
void *__wrap_calloc(size_t count, size_t size) {
    if (count && size > SIZE_MAX / count) return NULL;
    size_t total = count * size;
    void *p = __wrap_malloc(total);
    if (p) memset(p, 0, total);
    return p;
}
void *__wrap__malloc_r(void *r, size_t size) { (void)r; return __wrap_malloc(size); }
void __wrap__free_r(void *r, void *p) { (void)r; __wrap_free(p); }
void *__wrap__calloc_r(void *r, size_t n, size_t size) { (void)r; return __wrap_calloc(n, size); }
void *__wrap__realloc_r(void *r, void *p, size_t size) { (void)r; return __wrap_realloc(p, size); }

_Noreturn void _exit(int code) { longjmp(game->exit, code == 0 ? 1 : 2); }
_Noreturn void __wrap_exit(int code) { _exit(code); }
_Noreturn void abort(void) { _exit(2); }
void DG_SetError(const char *format, va_list args) {
    vsnprintf(game->error, sizeof game->error, format, args);
}
int mkdir(const char *path, mode_t mode) { (void)path; (void)mode; errno = EROFS; return -1; }
void *_sbrk(ptrdiff_t size) { (void)size; errno = ENOMEM; return (void *)-1; }

static long seek_file(int fd, long offset, int whence) {
    /* The SDK's file API has no seek. Use the AZA3 filesystem entry. */
    typedef int64_t (*Seek)(int, int64_t, int);
    int64_t result = ((Seek)0x2c1430c5u)(fd, offset, whence);
    return result < 0 || result > INT32_MAX ? -1 : (long)result;
}

static int save_path(const char *path) {
    const size_t prefix = sizeof(FITDOOM_SAVE_PREFIX) - 1;
    if (strncmp(path, FITDOOM_SAVE_PREFIX, prefix) != 0) return 0;
    const char *name = path + prefix;
    size_t length = strlen(name);
    return length > 4 && strcmp(name + length - 4, ".dsg") == 0
           && strchr(name, '/') == NULL;
}

int fitdoom_commit_save(const char *temporary, const char *destination) {
    if (!save_path(temporary) || !save_path(destination)) return -1;
    /* YAFFS rename replaces an existing file on the same volume. */
    int (*rename_file)(const char *, const char *) = (void *)0x2c1432c7u;
    return rename_file(temporary, destination);
}

void fitdoom_discard_save(const char *temporary) {
    if (!save_path(temporary)) return;
    int (*unlink_file)(const char *) = (void *)0x2c1430a5u;
    unlink_file(temporary);
}

static EngineFile *open_file(int fd) {
    if (fd < FILE_FIRST_FD || fd >= FILE_FIRST_FD + FILE_SLOTS
        || !game->files[fd - FILE_FIRST_FD].open) {
        errno = EBADF;
        return NULL;
    }
    return &game->files[fd - FILE_FIRST_FD];
}

int _open(const char *name, int flags, int permissions) {
    (void)permissions;
    const char *mode;
    if ((flags & O_ACCMODE) == O_RDONLY) {
        if (strcmp(name, WAD) != 0 && !save_path(name)) { errno = ENOENT; return -1; }
        mode = "r";
    } else if ((flags & O_ACCMODE) == O_WRONLY && (flags & O_TRUNC) && save_path(name)) {
        mode = "w";
    } else {
        errno = EACCES;
        return -1;
    }

    for (int i = 0; i < FILE_SLOTS; i++) {
        EngineFile *file = &game->files[i];
        if (file->open) continue;
        int descriptor = game->api->fopen(name, mode);
        if (descriptor < 0) { errno = mode[0] == 'r' ? ENOENT : EIO; return -1; }
        file->descriptor = descriptor;
        file->open = 1;
        return FILE_FIRST_FD + i;
    }
    errno = EMFILE;
    return -1;
}

int _close(int fd) {
    EngineFile *file = open_file(fd);
    if (!file) return -1;
    int result = game->api->fclose(file->descriptor);
    file->open = 0;
    if (result == 0) return 0;
    errno = EIO;
    return -1;
}

int _read(int fd, void *buf, size_t len) {
    EngineFile *file = open_file(fd);
    if (!file) return -1;
    int result = game->api->fread(file->descriptor, buf, len > 4096 ? 4096 : len);
    yield_after_io();
    if (result >= 0) return result;
    errno = EIO;
    return -1;
}

int _write(int fd, const void *buf, size_t len) {
    if (fd == 1 || fd == 2) return len;
    EngineFile *file = open_file(fd);
    if (!file) return -1;
    int result = game->api->fwrite(file->descriptor, buf, len > 4096 ? 4096 : len);
    yield_after_io();
    yield_after_io();
    if (result > 0 || (result == 0 && len == 0)) return result;
    errno = EIO;
    return -1;
}

int _isatty(int fd) { return fd == 1 || fd == 2; }

off_t _lseek(int fd, off_t offset, int whence) {
    EngineFile *file = open_file(fd);
    if (!file) return -1;
    off_t result = seek_file(file->descriptor, offset, whence);
    yield_after_io();
    if (result < 0) errno = EIO;
    return result;
}

int _fstat(int fd, struct stat *st) {
    memset(st, 0, sizeof *st);
    if (_isatty(fd)) { st->st_mode = S_IFCHR; return 0; }
    EngineFile *file = open_file(fd);
    if (!file) return -1;
    st->st_mode = S_IFREG;
    long pos = seek_file(file->descriptor, 0, SEEK_CUR);
    st->st_size = seek_file(file->descriptor, 0, SEEK_END);
    if (pos < 0 || st->st_size < 0 || seek_file(file->descriptor, pos, SEEK_SET) < 0) {
        errno = EIO;
        return -1;
    }
    return 0;
}

void DG_Init(void) {}
void DG_SetWindowTitle(const char *title) { (void)title; }
void DG_SleepMs(uint32_t ms) {
    (void)ms;
    yield_engine();
}
uint32_t DG_GetTicksMs(void) {
    if (game->api->ticks() - game->slice_start >= SLICE_MS) yield_engine();
    return game->api->ticks();
}
void DG_DrawFrame(void) {
    u16 color[256];
    for (unsigned n = 0; n < 256; n++) color[n] = RGB(colors[n].r, colors[n].g, colors[n].b);
    for (unsigned y = 0; y < GAME_H; y++) {
        const pixel_t *input = DG_ScreenBuffer + (y * 200 / GAME_H) * 320;
        u16 *row = game->api->fb + (y + GAME_Y) * GAME_W;
        for (unsigned x = 0; x < GAME_W; x++) row[x] = color[input[x * 5 / 4]];
    }
}

static void key_event(int key, int down) {
    if (!key || game->write - game->read >= 16) return;
    unsigned n = game->write++ & 15;
    game->queue[n].key = key;
    game->queue[n].down = down;
}
int DG_GetKey(int *down, unsigned char *key) {
    if (game->read == game->write) return 0;
    unsigned n = game->read++ & 15;
    *down = game->queue[n].down;
    *key = game->queue[n].key;
    return 1;
}

unsigned char *__wrap_I_ZoneBase(int *size) {
    *size = game->zone_kib * 1024u;
    return game->zone;
}

static void panel(const char *title, const char *message, const char *action) {
    const F3Api *api = game->api;
    api->rect(api->fb, 0, 0, 256, 402, BG);
    api->ctext(api->fb, 128, 12, "DOOM ENGINE", 1, INK);
    api->ctext(api->fb, 128, 104, title, 2, INK);
    api->ctext(api->fb, 128, 156, message, 1, INK);
    if (action) {
        api->rrect(api->fb, 28, 240, 200, 54, 10, ACTIVE);
        api->ctext(api->fb, 128, 261, action, 1, INK);
    }
}

static int check_wad(const F3Api *api) {
    int fd = api->fopen(WAD, "r");
    if (fd < 0) return 0;
    u32 header[3], first[4];
    int ok = api->fread(fd, header, sizeof header) == sizeof header && header[0] == 0x44415749u &&
             header[1] > 0 && header[1] <= 65536 && header[2] >= 12 && header[2] <= 32u * 1024u * 1024u;
    if (ok) {
        long length = seek_file(fd, 0, SEEK_END);
        ok = length > 0 && header[2] + header[1] * 16u <= (u32)length &&
             seek_file(fd, header[2], SEEK_SET) == (long)header[2] &&
             api->fread(fd, first, sizeof first) == sizeof first;
    }
    api->fclose(fd);
    return ok;
}

static void show_free_ram(const F3Api *api, u32 free_kib, u32 ui_kib, u32 min_kib) {
    api->text(api->fb, 50, 178, "App free:", 1, INK);
    api->num(api->fb, 130, 178, free_kib, 1, INK);
    api->text(api->fb, 50, 197, "App min:", 1, INK);
    api->num(api->fb, 130, 197, min_kib, 1, INK);
    api->text(api->fb, 50, 216, "UI free:", 1, INK);
    api->num(api->fb, 130, 216, ui_kib, 1, INK);
}

void *DG_AllocateScreen(size_t size) {
    if (!game->video_in_ui) return __wrap_malloc(size);
    u32 min_kib = game->zone_in_ui ? UI_ZONE_HEADROOM_KIB + VIDEO_KIB : UI_MINIMUM_KIB;
    if (HEAP_FREE_KIB(3, 1) < min_kib || size > VIDEO_KIB * 1024u) return NULL;
    game->ui_video = UI_ALLOC((u32)size);
    return game->ui_video;
}

/* Prefer the larger game heap when the UI can still keep its own reserve. */
static const u32 ui_zone_sizes[] = { 1536u, 1024u, ZONE_KIB };

static u32 ui_zone_capacity(u32 ui_kib) {
    for (unsigned i = 0; i < sizeof ui_zone_sizes / sizeof ui_zone_sizes[0]; i++) {
        if (ui_kib >= ui_zone_sizes[i] + VIDEO_KIB + UI_ZONE_HEADROOM_KIB)
            return ui_zone_sizes[i];
    }
    return 0;
}

static void preflight_step(int x, int y, int tap) {
    const F3Api *api = game->api;
    if (!game->armed) {
        if (!tap || x < 28 || x >= 228 || y < 240 || y >= 294) return;
        game->armed = 1;
        game->requested = api->ticks();
        if (game->preflight == CHECK_WAD) panel("Checking WAD", "Reading and seeking on the band", 0);
        if (game->preflight == CHECK_RAM) panel("Checking RAM", "Reading app and UI heaps", 0);
        if (game->preflight == RESERVE_RAM) panel("Reserving RAM", "Allocating the game heap", 0);
        if (game->preflight == START_GAME) panel("Starting engine", "Switching to the engine stack", 0);
        return;
    }
    if (api->ticks() - game->requested < 220) return;
    game->armed = 0;
    if (game->preflight == CHECK_WAD) {
        if (check_wad(api)) {
            game->preflight = CHECK_RAM;
            panel("WAD readable", "Header and file seeks passed", "Check game RAM");
        } else {
            panel("WAD check failed", "Send a compatible IWAD", "Try again");
        }
    } else if (game->preflight == CHECK_RAM || game->preflight == RESERVE_RAM) {
        u32 free_kib = HEAP_FREE_KIB(2, 1);
        u32 ui_kib = HEAP_FREE_KIB(3, 1);
        game->video_in_ui = ui_kib >= UI_MINIMUM_KIB;
        u32 min_kib = ZONE_KIB + APP_HEADROOM_KIB + (game->video_in_ui ? 0 : VIDEO_KIB);
        u32 ui_zone_kib = ui_zone_capacity(ui_kib);
        game->zone_in_ui = ui_zone_kib > ZONE_KIB || (free_kib < min_kib && ui_zone_kib != 0);
        game->zone_kib = game->zone_in_ui ? ui_zone_kib : ZONE_KIB;
        if (game->zone_in_ui) min_kib = UI_ZONE_APP_MIN_KIB;
        if (free_kib < min_kib) {
            game->preflight = CHECK_RAM;
            panel("Low app RAM", "Allocation skipped", "Check again");
            show_free_ram(api, free_kib, ui_kib, min_kib);
            return;
        }
        if (game->preflight == CHECK_RAM) {
            game->preflight = RESERVE_RAM;
            panel("Game RAM check", game->zone_in_ui ? "Game heap will use UI RAM" : "Game heap will use app RAM",
                  "Reserve game RAM");
            show_free_ram(api, free_kib, ui_kib, min_kib);
            return;
        }
        if (game->zone_in_ui) {
            for (unsigned i = 0; i < sizeof ui_zone_sizes / sizeof ui_zone_sizes[0]; i++) {
                if (ui_zone_sizes[i] > game->zone_kib) continue;
                game->zone = UI_ALLOC(ui_zone_sizes[i] * 1024u);
                if (game->zone) {
                    game->zone_kib = ui_zone_sizes[i];
                    break;
                }
            }
        } else {
            game->zone = api->malloc(game->zone_kib * 1024u);
        }
        if (game->zone) {
            game->preflight = START_GAME;
            panel("Game RAM ready", "WAD and game RAM checks passed", "Start engine");
            api->num(api->fb, 51, 188, game->zone_kib, 1, INK);
            api->text(api->fb, 92, 188, game->zone_in_ui ? "KiB in UI heap" : "KiB in app heap", 1, INK);
        } else {
            game->preflight = CHECK_RAM;
            panel("RAM check failed", "No large enough free block", "Check again");
            show_free_ram(api, free_kib, ui_kib, min_kib);
        }
    } else {
        game->preflight = RUN_GAME;
    }
}

static void show_engine_error(void) {
    const F3Api *api = game->api;
    panel("Engine stopped", "", NULL);
    const char *message = game->error;
    if (!*message) message = "Engine exited unexpectedly";
    for (int y = 145; *message && y < 235; y += 17) {
        while (*message == '\n' || *message == '\r' || *message == ' ') message++;
        char line[31];
        unsigned n = 0;
        while (n < sizeof line - 1 && message[n] && message[n] != '\n' && message[n] != '\r') n++;
        if (n == sizeof line - 1 && message[n] && message[n] != ' ') {
            for (unsigned split = n; split > 0; split--) {
                if (message[split - 1] == ' ') {
                    n = split - 1;
                    break;
                }
            }
        }
        memcpy(line, message, n);
        line[n] = '\0';
        api->text(api->fb, 8, y, line, 1, INK);
        message += n;
    }
    api->text(api->fb, 8, 258, "Game heap KiB", 1, INK);
    api->num(api->fb, 144, 258, game->zone_kib, 1, INK);
    api->text(api->fb, 8, 276, "App free KiB", 1, INK);
    api->num(api->fb, 144, 276, HEAP_FREE_KIB(2, 1), 1, INK);
    api->text(api->fb, 8, 294, "UI free KiB", 1, INK);
    api->num(api->fb, 144, 294, HEAP_FREE_KIB(3, 1), 1, INK);
}

static void worker(void) {
    const F3Api *api = game->api;
    panel("Initializing", "Starting DoomGeneric", 0);
    yield_engine();
    if (setjmp(game->exit)) {
        game->failed = 1;
        show_engine_error();
        yield_engine();
        for (;;) yield_engine();
    }

    static char *argv[] = {
        "fitdoom", "-iwad", WAD, "-nosound", "-nomouse", "-nointro", "-noautoload", NULL,
    };
    doomgeneric_Create(7, argv);
    game->initialized = 1;
    api->rect(api->fb, 0, CONTROL_Y, F3_W, CONTROL_H, BG);
    draw_controls();
    for (;;) {
        yield_engine();
        doomgeneric_Tick();
    }
}

static int tick(F3App *app, int pressed, int x, int y, int tap) {
    (void)app;
    if (game->failed) return 1;
    if (game->preflight != RUN_GAME) {
        preflight_step(x, y, tap);
        return 1;
    }
    int desired = 0;
    if (game->initialized && (pressed || tap) && x >= 0 && x < F3_W && y >= CONTROL_Y && y < F3_H) {
        int col = x * CONTROL_GRID / F3_W;
        int row = (y - CONTROL_Y) * CONTROL_GRID / CONTROL_H;
        desired = controls[row * CONTROL_GRID + col].key;
    }
    if (game->held != desired) {
        key_event(game->held, 0);
        key_event(desired, 1);
        game->held = desired;
        draw_controls();
    }
    game->slice_start = game->api->ticks();
    game->io_count = 0;
    resume_context(&game->caller_sp, game->worker_sp);
    return 1;
}

static void close_game(F3App *app) {
    (void)app;
    for (int i = 0; i < FILE_SLOTS; i++)
        if (game->files[i].open) _close(FILE_FIRST_FD + i);
    while (game->allocations) __wrap_free(game->allocations + 1);
    const F3Api *api = game->api;
    FitDoom *p = game;
    game = NULL;
    if (p->ui_video) UI_FREE(p->ui_video);
    if (p->stack) api->free(p->stack);
    if (p->zone) {
        if (p->zone_in_ui) UI_FREE(p->zone);
        else api->free(p->zone);
    }
    api->free(p);
}

F3App *f3app_main(const F3Api *api) {
    game = api->malloc(sizeof *game);
    if (!game) return NULL;
    memset(game, 0, sizeof *game);
    game->api = api;
    game->app.tick = tick;
    game->app.close = close_game;
    game->stack = api->malloc(STACK_WORDS * sizeof(u32));
    if (!game->stack) {
        game->failed = 1;
        panel("Startup stopped", "Not enough stack memory", 0);
    } else {
        game->worker_sp = game->stack + STACK_WORDS - 10;
        memset(game->worker_sp, 0, 10 * sizeof(u32));
        game->worker_sp[9] = (u32)worker;
        panel("Startup check", "Open WAD, check RAM, then play", "Check WAD");
    }
    return &game->app;
}
