/*
 * 字符格缓冲区实现：UTF-8 编解码、宽字符占位、框线和两种输出。
 */
#include "screen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIDE_CONT 0xFFFFFFFFu

static int utf8_decode(const unsigned char *p, uint32_t *out) {
    unsigned int c = *p;
    int bytes;
    uint32_t cp;
    if (c < 0x80) {
        *out = c;
        return 1;
    } else if ((c & 0xE0) == 0xC0) {
        cp = c & 0x1F;
        bytes = 2;
    } else if ((c & 0xF0) == 0xE0) {
        cp = c & 0x0F;
        bytes = 3;
    } else if ((c & 0xF8) == 0xF0) {
        cp = c & 0x07;
        bytes = 4;
    } else {
        *out = 0xFFFD;
        return 1;
    }
    for (int i = 1; i < bytes; i++) {
        if ((p[i] & 0xC0) != 0x80) {
            *out = 0xFFFD;
            return 1;
        }
        cp = (cp << 6) | (p[i] & 0x3F);
    }
    *out = cp;
    return bytes;
}

static int codepoint_width(uint32_t cp) {
    if (cp == 0) return 0;
    if (cp < 32) return 0;
    if (cp < 0x7F) return 1;
    if ((cp >= 0x1100 && cp <= 0x115F) ||
        (cp >= 0x2E80 && cp <= 0xA4CF) ||
        (cp >= 0xAC00 && cp <= 0xD7A3) ||
        (cp >= 0xF900 && cp <= 0xFAFF) ||
        (cp >= 0xFE30 && cp <= 0xFE4F) ||
        (cp >= 0xFF00 && cp <= 0xFF60) ||
        (cp >= 0xFFE0 && cp <= 0xFFE6) ||
        (cp >= 0x1F300 && cp <= 0x1FAFF) ||
        (cp >= 0x20000 && cp <= 0x3FFFD)) {
        return 2;
    }
    if ((cp >= 0x0300 && cp <= 0x036F) ||
        (cp >= 0x1AB0 && cp <= 0x1AFF) ||
        (cp >= 0x20D0 && cp <= 0x20FF)) {
        return 0;
    }
    return 1;
}

int screen_text_width(const char *text) {
    if (!text) return 0;
    const unsigned char *p = (const unsigned char *)text;
    int width = 0;
    while (*p) {
        uint32_t cp = 0;
        int n = utf8_decode(p, &cp);
        width += codepoint_width(cp);
        p += n;
    }
    return width;
}

void screen_init(Screen *s, int w, int h, ScreenColor fg, ScreenColor bg) {
    if (!s) return;
    if (w < 0) w = 0;
    if (h < 0) h = 0;
    s->w = w;
    s->h = h;
    s->cells = calloc((size_t)w * (size_t)h + 1, sizeof(ScreenCell));
    if (!s->cells) {
        fputs("aether-browser: out of memory\n", stderr);
        exit(1);
    }
    screen_clear(s, fg, bg);
}

void screen_free(Screen *s) {
    if (!s) return;
    free(s->cells);
    s->cells = NULL;
    s->w = s->h = 0;
}

void screen_clear(Screen *s, ScreenColor fg, ScreenColor bg) {
    if (!s || !s->cells) return;
    for (int i = 0; i < s->w * s->h; i++) {
        s->cells[i].cp = ' ';
        s->cells[i].fg = fg;
        s->cells[i].bg = bg;
        s->cells[i].bold = 0;
    }
}

void screen_put(Screen *s, int x, int y, uint32_t cp, ScreenColor fg,
                ScreenColor bg, int bold) {
    if (!s || x < 0 || y < 0 || x >= s->w || y >= s->h) return;
    ScreenCell *c = &s->cells[y * s->w + x];
    c->cp = cp;
    c->fg = fg;
    c->bg = bg;
    c->bold = bold ? 1 : 0;
}

void screen_fill(Screen *s, ScreenRect r, uint32_t cp, ScreenColor fg, ScreenColor bg) {
    if (!s) return;
    int x0 = r.x < 0 ? 0 : r.x;
    int y0 = r.y < 0 ? 0 : r.y;
    int x1 = r.x + r.w;
    int y1 = r.y + r.h;
    if (x1 > s->w) x1 = s->w;
    if (y1 > s->h) y1 = s->h;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            ScreenCell *c = &s->cells[y * s->w + x];
            c->cp = cp;
            c->fg = fg;
            c->bg = bg;
            c->bold = 0;
        }
    }
}

void screen_box(Screen *s, ScreenRect r, ScreenColor fg, ScreenColor bg) {
    if (!s || r.w < 2 || r.h < 2) return;
    int left = r.x;
    int right = r.x + r.w - 1;
    int top = r.y;
    int bottom = r.y + r.h - 1;
    screen_put(s, left, top, 0x250C, fg, bg, 0);       /* ┌ */
    screen_put(s, right, top, 0x2510, fg, bg, 0);      /* ┐ */
    screen_put(s, left, bottom, 0x2514, fg, bg, 0);    /* └ */
    screen_put(s, right, bottom, 0x2518, fg, bg, 0);   /* ┘ */
    for (int x = left + 1; x < right; x++) {
        screen_put(s, x, top, 0x2500, fg, bg, 0);      /* ─ */
        screen_put(s, x, bottom, 0x2500, fg, bg, 0);
    }
    for (int y = top + 1; y < bottom; y++) {
        screen_put(s, left, y, 0x2502, fg, bg, 0);     /* │ */
        screen_put(s, right, y, 0x2502, fg, bg, 0);
    }
}

void screen_text(Screen *s, int x, int y, int maxw, const char *text,
                 ScreenColor fg, ScreenColor bg, int bold, int align) {
    if (!s || !text || maxw <= 0) return;
    int width = screen_text_width(text);
    int start = x;
    if (align == 1) start = x + maxw - width;      /* right */
    else if (align == 2) start = x + (maxw - width) / 2; /* center */
    if (start < x) start = x;

    const unsigned char *p = (const unsigned char *)text;
    int cx = start;
    while (*p) {
        uint32_t cp = 0;
        int n = utf8_decode(p, &cp);
        int w = codepoint_width(cp);
        if (cx + w > x + maxw) break;
        if (cx + w > s->w) break;
        if (w > 0) {
            screen_put(s, cx, y, cp, fg, bg, bold);
            if (w == 2) screen_put(s, cx + 1, y, WIDE_CONT, fg, bg, bold);
        }
        cx += w;
        p += n;
    }
}

static void append_utf8(char **buf, size_t *len, size_t *cap, uint32_t cp) {
    unsigned char tmp[4];
    int n = 0;
    if (cp < 0x80) {
        tmp[n++] = (unsigned char)cp;
    } else if (cp < 0x800) {
        tmp[n++] = (unsigned char)(0xC0 | (cp >> 6));
        tmp[n++] = (unsigned char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        tmp[n++] = (unsigned char)(0xE0 | (cp >> 12));
        tmp[n++] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[n++] = (unsigned char)(0x80 | (cp & 0x3F));
    } else {
        tmp[n++] = (unsigned char)(0xF0 | (cp >> 18));
        tmp[n++] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[n++] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[n++] = (unsigned char)(0x80 | (cp & 0x3F));
    }
    if (*len + (size_t)n + 1 > *cap) {
        while (*len + (size_t)n + 1 > *cap) *cap *= 2;
        *buf = realloc(*buf, *cap);
        if (!*buf) {
            fputs("aether-browser: out of memory\n", stderr);
            exit(1);
        }
    }
    memcpy(*buf + *len, tmp, (size_t)n);
    *len += (size_t)n;
}

char *screen_to_plain(const Screen *s) {
    if (!s) return NULL;
    size_t cap = (size_t)s->w * (size_t)s->h * 4 + (size_t)s->h + 8;
    char *out = malloc(cap);
    if (!out) return NULL;
    size_t len = 0;
    for (int y = 0; y < s->h; y++) {
        int end = s->w;
        while (end > 0) {
            uint32_t cp = s->cells[y * s->w + end - 1].cp;
            if (cp != ' ' && cp != WIDE_CONT) break;
            end--;
        }
        for (int x = 0; x < end; x++) {
            uint32_t cp = s->cells[y * s->w + x].cp;
            if (cp == WIDE_CONT) continue;
            append_utf8(&out, &len, &cap, cp);
        }
        if (len + 1 > cap) {
            cap = len + 16;
            out = realloc(out, cap);
            if (!out) return NULL;
        }
        out[len++] = '\n';
    }
    out[len] = '\0';
    return out;
}

static void ansi_color(char **out, size_t *len, size_t *cap, ScreenColor color, int bg) {
    int r = (int)((color >> 16) & 0xFF);
    int g = (int)((color >> 8) & 0xFF);
    int b = (int)(color & 0xFF);
    char tmp[48];
    int n = snprintf(tmp, sizeof(tmp), "\033[%d;2;%d;%d;%dm", bg ? 48 : 38, r, g, b);
    if (*len + (size_t)n + 1 > *cap) {
        while (*len + (size_t)n + 1 > *cap) *cap *= 2;
        *out = realloc(*out, *cap);
        if (!*out) exit(1);
    }
    memcpy(*out + *len, tmp, (size_t)n);
    *len += (size_t)n;
}

char *screen_to_ansi(const Screen *s) {
    if (!s) return NULL;
    size_t cap = (size_t)s->w * (size_t)s->h * 24 + 64;
    char *out = malloc(cap);
    if (!out) return NULL;
    size_t len = 0;
    ScreenColor cur_fg = 0xFFFFFFFF, cur_bg = 0xFFFFFFFF;
    int cur_bold = -1;
    for (int y = 0; y < s->h; y++) {
        for (int x = 0; x < s->w; x++) {
            ScreenCell *c = &s->cells[y * s->w + x];
            if (c->cp == WIDE_CONT) continue;
            if (c->fg != cur_fg) {
                ansi_color(&out, &len, &cap, c->fg, 0);
                cur_fg = c->fg;
            }
            if (c->bg != cur_bg) {
                ansi_color(&out, &len, &cap, c->bg, 1);
                cur_bg = c->bg;
            }
            if ((int)c->bold != cur_bold) {
                const char *seq = c->bold ? "\033[1m" : "\033[22m";
                size_t n = strlen(seq);
                if (len + n + 1 > cap) {
                    cap *= 2;
                    out = realloc(out, cap);
                    if (!out) return NULL;
                }
                memcpy(out + len, seq, n);
                len += n;
                cur_bold = c->bold;
            }
            uint32_t cp = c->cp == 0 ? ' ' : c->cp;
            append_utf8(&out, &len, &cap, cp);
        }
        const char *reset = "\033[0m\n";
        size_t n = strlen(reset);
        if (len + n + 1 > cap) {
            cap *= 2;
            out = realloc(out, cap);
            if (!out) return NULL;
        }
        memcpy(out + len, reset, n);
        len += n;
        cur_fg = cur_bg = 0xFFFFFFFF;
        cur_bold = -1;
    }
    out[len] = '\0';
    return out;
}
