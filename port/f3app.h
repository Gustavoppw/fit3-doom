/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Binary interface subset used by the Fit3 engine and launcher. */
#ifndef FITDOOM_APP_INTERFACE
#define FITDOOM_APP_INTERFACE
#define F3_W 256
#define F3_H 402

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

typedef struct {
    u32 version;
    u16 *fb;
    int width, height;
    void *(*malloc)(u32);
    void (*free)(void *);
    u32 (*ticks)(void);
    void (*vibrate)(int);
    void (*rect)(u16 *, int, int, int, int, u16);
    void (*rrect)(u16 *, int, int, int, int, int, u16);
    void (*disc)(u16 *, int, int, int, u16);
    void (*text)(u16 *, int, int, const char *, int, u16);
    void (*ctext)(u16 *, int, int, const char *, int, u16);
    void (*num)(u16 *, int, int, int, int, u16);
    int (*fopen)(const char *, const char *);
    int (*fread)(int, void *, u32);
    int (*fwrite)(int, const void *, u32);
    int (*fclose)(int);
} F3Api;

typedef struct F3App {
    int (*tick)(struct F3App *, int, int, int, int);
    void (*close)(struct F3App *);
} F3App;

#define RGB(r, g, b) ((u16)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
#endif
