/*
 * 终端字符格缓冲区。
 *
 * 每个格子保存一个 Unicode 码点、前景色、背景色和粗体标记。渲染器只写这个
 * 缓冲区，最后由 screen_to_ansi / screen_to_plain 一次性输出。没有 ncurses。
 */
#ifndef AETHER_SCREEN_H
#define AETHER_SCREEN_H

#include <stdint.h>

typedef uint32_t ScreenColor; /* 0xRRGGBB */

typedef struct {
    uint32_t cp;
    ScreenColor fg;
    ScreenColor bg;
    unsigned char bold;
} ScreenCell;

typedef struct {
    int w;
    int h;
    ScreenCell *cells;
} Screen;

typedef struct {
    int x;
    int y;
    int w;
    int h;
} ScreenRect;

void screen_init(Screen *s, int w, int h, ScreenColor fg, ScreenColor bg);
void screen_free(Screen *s);
void screen_clear(Screen *s, ScreenColor fg, ScreenColor bg);
void screen_fill(Screen *s, ScreenRect r, uint32_t cp, ScreenColor fg, ScreenColor bg);
void screen_put(Screen *s, int x, int y, uint32_t cp, ScreenColor fg, ScreenColor bg, int bold);
void screen_box(Screen *s, ScreenRect r, ScreenColor fg, ScreenColor bg);
void screen_text(Screen *s, int x, int y, int maxw, const char *text,
                 ScreenColor fg, ScreenColor bg, int bold, int align);

/* 返回 malloc 分配的字符串；调用方 free。 */
char *screen_to_plain(const Screen *s);
char *screen_to_ansi(const Screen *s);

int screen_text_width(const char *text);

#endif /* AETHER_SCREEN_H */
