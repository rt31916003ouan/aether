/*
 * AetherUI 渲染器：把 LayoutNode 画进 Screen。
 *
 * 每个组件的画法都在这里，版式计算在 layout.c，输入与状态在 app.c。
 */
#include "app.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static ScreenColor rgb(unsigned int v) { return (ScreenColor)v; }

static int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static ScreenColor parse_hex(const char *s) {
    if (!s || s[0] != '#' || strlen(s) != 7) return 0;
    int r1 = hexval(s[1]), r2 = hexval(s[2]);
    int g1 = hexval(s[3]), g2 = hexval(s[4]);
    int b1 = hexval(s[5]), b2 = hexval(s[6]);
    if (r1 < 0 || r2 < 0 || g1 < 0 || g2 < 0 || b1 < 0 || b2 < 0) return 0;
    return rgb((unsigned)((r1 << 4 | r2) << 16 | (g1 << 4 | g2) << 8 | (b1 << 4 | b2)));
}

static ScreenColor color_of(App *app, const char *key, ScreenColor fallback) {
    if (!key || !*key) return fallback;
    if (key[0] == '#') {
        ScreenColor c = parse_hex(key);
        return c ? c : fallback;
    }
    for (int i = 0; i < app->doc->ntheme; i++) {
        if (strcmp(app->doc->theme[i].key, key) == 0) {
            ScreenColor c = parse_hex(app->doc->theme[i].value);
            if (c) return c;
        }
    }
    return fallback;
}

static ScreenColor prop_color(App *app, const AetuiNode *n, const char *key,
                              ScreenColor fallback) {
    return color_of(app, aetui_prop(n, key), fallback);
}

static ScreenColor bg_at(Screen *s, int x, int y, ScreenColor fallback) {
    if (!s || x < 0 || y < 0 || x >= s->w || y >= s->h) return fallback;
    return s->cells[y * s->w + x].bg;
}

static int prop_align(const AetuiNode *n) {
    const char *a = aetui_prop(n, "align");
    if (a && strcmp(a, "right") == 0) return 1;
    if (a && strcmp(a, "center") == 0) return 2;
    return 0;
}

static void uppercase_ascii(char *s) {
    for (; *s; s++) {
        if (*s >= 'a' && *s <= 'z') *s = (char)(*s - 'a' + 'A');
    }
}

static void draw_text(Screen *s, int x, int y, int w, const char *text,
                      ScreenColor fg, ScreenColor bg, int bold, int align) {
    if (!text || w <= 0) return;
    screen_text(s, x, y, w, text, fg, bg, bold, align);
}

static void draw_label(App *app, Screen *s, LayoutNode *ln) {
    const AetuiNode *n = ln->node;
    const char *text = aetui_prop(n, "text");
    char dyn[256];
    if (!text) {
        const char *key = aetui_prop(n, "dyn");
        if (key) {
            dyn[0] = '\0';
            if (strcmp(key, "winstate") == 0) {
                snprintf(dyn, sizeof(dyn), "%s", app->running ? "运行中" :
                         app->status < 0 ? "错误" : app->status > 0 ? "完成" : "就绪");
            } else if (strcmp(key, "lines") == 0) {
                snprintf(dyn, sizeof(dyn), "%d 行", app->src.count);
            } else if (strcmp(key, "outputmeta") == 0) {
                if (app->error && app->error[0]) {
                    snprintf(dyn, sizeof(dyn), "错误");
                } else {
                    int lines = 0;
                    for (const char *q = app->output; q && *q; q++) if (*q == '\n') lines++;
                    snprintf(dyn, sizeof(dyn), "%d 行", lines);
                }
            } else if (strcmp(key, "chartmeta") == 0) {
                snprintf(dyn, sizeof(dyn), "%d 箱", app->nbins);
            } else if (strcmp(key, "seed") == 0) {
                long seed = 1;
                for (int i = 0; i < app->src.count; i++) {
                    const char *line = app->src.lines[i];
                    while (*line == ' ') line++;
                    if (strncmp(line, "seed ", 5) == 0) {
                        seed = strtol(line + 5, NULL, 10);
                    }
                }
                snprintf(dyn, sizeof(dyn), "种子 %ld", seed);
            } else if (strcmp(key, "example") == 0) {
                const char *name = "自定义";
                if (app->example >= 0 && app->example < app->nexamples) {
                    name = app->examples[app->example].name;
                }
                snprintf(dyn, sizeof(dyn), "示例 %s", name);
            } else if (strcmp(key, "mode") == 0) {
                snprintf(dyn, sizeof(dyn), "%s", app->edit ? "编辑" : "浏览");
            } else if (strcmp(key, "health") == 0) {
                snprintf(dyn, sizeof(dyn), "%s", app->status < 0 ? "有错误" : "正常");
            } else if (strcmp(key, "dslmeta") == 0) {
                int lines = 1;
                if (app->doc->source) {
                    for (const char *p = app->doc->source; *p; p++) {
                        if (*p == '\n') lines++;
                    }
                }
                snprintf(dyn, sizeof(dyn), "%d 行", lines);
            } else if (strcmp(key, "uipath") == 0) {
                const char *path = app->ui_path ? app->ui_path : "内置";
                const char *base = strrchr(path, '/');
                snprintf(dyn, sizeof(dyn), "%s", base ? base + 1 : path);
            }
            text = dyn;
        }
    }
    if (!text) return;
    char upper[512];
    if (aetui_prop(n, "upper")) {
        snprintf(upper, sizeof(upper), "%s", text);
        uppercase_ascii(upper);
        text = upper;
    }
    ScreenColor fg = prop_color(app, n, "color", color_of(app, "star", 0xEEEEEE));
    ScreenColor bg = prop_color(app, n, "bg", bg_at(s, ln->rect.x, ln->rect.y, color_of(app, "void", 0x000000)));
    draw_text(s, ln->rect.x, ln->rect.y, ln->rect.w, text, fg, bg, 0, prop_align(n));
}

static void fill_bg(App *app, Screen *s, LayoutNode *ln) {
    const char *bgkey = aetui_prop(ln->node, "bg");
    if (!bgkey) return;
    ScreenColor bg = prop_color(app, ln->node, "bg", 0);
    ScreenRect r = {ln->rect.x, ln->rect.y, ln->rect.w, ln->rect.h};
    screen_fill(s, r, ' ', bg_at(s, ln->rect.x, ln->rect.y, 0), bg);
}

static void draw_frame(App *app, Screen *s, LayoutNode *ln) {
    fill_bg(app, s, ln);
    if (aetui_prop(ln->node, "border")) {
        ScreenColor fg = prop_color(app, ln->node, "border", color_of(app, "line", 0x444444));
        ScreenColor bg = bg_at(s, ln->rect.x, ln->rect.y, color_of(app, "panel", 0x111111));
        ScreenRect r = {ln->rect.x, ln->rect.y, ln->rect.w, ln->rect.h};
        screen_box(s, r, fg, bg);
    }
}

static void draw_rule(App *app, Screen *s, LayoutNode *ln) {
    ScreenColor fg = prop_color(app, ln->node, "color", color_of(app, "line", 0x444444));
    ScreenColor bg = bg_at(s, ln->rect.x, ln->rect.y, 0);
    int w = ln->rect.w;
    if (w > 0) {
        for (int i = 0; i < w; i++) screen_put(s, ln->rect.x + i, ln->rect.y, 0x2500, fg, bg, 0);
    }
}

static void draw_button(App *app, Screen *s, LayoutNode *ln) {
    const AetuiNode *n = ln->node;
    const char *text = aetui_prop(n, "text");
    if (!text) return;
    const char *tone = aetui_prop(n, "tone");
    int primary = tone && strcmp(tone, "primary") == 0;
    ScreenColor bg = primary ? color_of(app, "magenta", 0xFF3FBF)
                            : color_of(app, "panel3", 0x1B1744);
    ScreenColor fg = primary ? color_of(app, "void", 0x06051A)
                            : color_of(app, "star", 0xEEEEEE);
    ScreenRect r = {ln->rect.x, ln->rect.y, ln->rect.w, ln->rect.h};
    screen_fill(s, r, ' ', fg, bg);
    char label[256];
    snprintf(label, sizeof(label), " %s ", text);
    int y = ln->rect.y + ln->rect.h / 2;
    draw_text(s, ln->rect.x, y, ln->rect.w, label, fg, bg, 0, 2);
}

static void draw_nav(App *app, Screen *s, LayoutNode *ln) {
    const AetuiNode *n = ln->node;
    const char *text = aetui_prop(n, "text");
    if (!text) return;
    ScreenColor bg = color_of(app, "chrome2", 0x0D0B28);
    ScreenColor fg = color_of(app, "muted", 0x8D87C9);
    ScreenRect r = {ln->rect.x, ln->rect.y, ln->rect.w, ln->rect.h};
    screen_fill(s, r, ' ', fg, bg);
    draw_text(s, ln->rect.x, ln->rect.y, ln->rect.w, text, fg, bg, 0, 2);
}

static void draw_lights(App *app, Screen *s, LayoutNode *ln) {
    ScreenColor bg = bg_at(s, ln->rect.x, ln->rect.y, 0);
    int x = ln->rect.x;
    ScreenColor cols[3] = {
        color_of(app, "danger", 0xFF5470),
        color_of(app, "amber", 0xFFC857),
        color_of(app, "mint", 0x5EF2C2)
    };
    for (int i = 0; i < 3 && x + i < ln->rect.x + ln->rect.w; i++) {
        screen_put(s, x + i, ln->rect.y, 0x25CF, cols[i], bg, 0);
    }
}

static void draw_lamp(App *app, Screen *s, LayoutNode *ln) {
    ScreenColor bg = bg_at(s, ln->rect.x, ln->rect.y, 0);
    ScreenColor c = app->running ? color_of(app, "amber", 0xFFC857) :
                    app->status < 0 ? color_of(app, "danger", 0xFF5470) :
                    app->status > 0 ? color_of(app, "mint", 0x5EF2C2) :
                    color_of(app, "dim", 0x625C9B);
    screen_put(s, ln->rect.x, ln->rect.y, 0x25CF, c, bg, 0);
}

static void draw_tabs(App *app, Screen *s, LayoutNode *ln) {
    ScreenColor bg = bg_at(s, ln->rect.x, ln->rect.y, color_of(app, "chrome2", 0x0D0B28));
    int x = ln->rect.x;
    int limit = ln->rect.x + ln->rect.w;
    for (int i = 0; i < app->doc->nviews && x < limit; i++) {
        char label[64];
        snprintf(label, sizeof(label), " %d %s ", i + 1, app->doc->views[i].title);
        int w = screen_text_width(label);
        int active = i == app->view;
        ScreenColor fg = active ? color_of(app, "star", 0xEEEEEE) : color_of(app, "dim", 0x625C9B);
        ScreenColor b = active ? color_of(app, "panel3", 0x1B1744) : bg;
        ScreenRect r = {x, ln->rect.y, w, 1};
        screen_fill(s, r, ' ', fg, b);
        draw_text(s, x, ln->rect.y, w, label, fg, b, active ? 1 : 0, 0);
        x += w;
        if (x < limit) x++;
    }
}

static void draw_address(App *app, Screen *s, LayoutNode *ln) {
    char text[512];
    const char *id = app->view >= 0 && app->view < app->doc->nviews
                         ? app->doc->views[app->view].id : "?";
    snprintf(text, sizeof(text), "aether://%s%s", id, app->edit ? "  [编辑]" : "");
    ScreenColor bg = bg_at(s, ln->rect.x, ln->rect.y, color_of(app, "chrome", 0x14113A));
    ScreenColor fg = color_of(app, "mint", 0x5EF2C2);
    ScreenRect r = {ln->rect.x, ln->rect.y, ln->rect.w, 1};
    screen_fill(s, r, ' ', fg, bg);
    draw_text(s, ln->rect.x + 1, ln->rect.y, ln->rect.w - 1, text, fg, bg, 0, 0);
}

static void draw_list(App *app, Screen *s, LayoutNode *ln) {
    ScreenColor bg = bg_at(s, ln->rect.x, ln->rect.y, color_of(app, "panel", 0x0F0D2E));
    int y = ln->rect.y;
    int h = ln->rect.h;
    int first = 0;
    if (app->example >= h) first = app->example - h + 1;
    for (int i = first; i < app->nexamples && i < first + h; i++) {
        int sel = i == app->example;
        char label[160];
        snprintf(label, sizeof(label), "%s %s", sel ? "▸" : " ", app->examples[i].name);
        ScreenColor fg = sel ? color_of(app, "amber", 0xFFC857) : color_of(app, "muted", 0x8D87C9);
        draw_text(s, ln->rect.x, y, ln->rect.w, label, fg, bg, sel, 0);
        y++;
    }
}

static int display_prefix_width(const char *line, int bytes) {
    if (bytes <= 0) return 0;
    char tmp[512];
    if (bytes >= (int)sizeof(tmp)) bytes = (int)sizeof(tmp) - 1;
    memcpy(tmp, line, (size_t)bytes);
    tmp[bytes] = '\0';
    return screen_text_width(tmp);
}

static const char *skip_display_columns(const char *s, int cols) {
    const unsigned char *p = (const unsigned char *)s;
    int left = cols;
    while (*p && left > 0) {
        int bytes;
        unsigned int cp = *p;
        if (cp < 0x80) bytes = 1;
        else if ((cp & 0xE0) == 0xC0) { cp &= 0x1F; bytes = 2; }
        else if ((cp & 0xF0) == 0xE0) { cp &= 0x0F; bytes = 3; }
        else if ((cp & 0xF8) == 0xF0) { cp &= 0x07; bytes = 4; }
        else { p++; left--; continue; }
        for (int i = 1; i < bytes; i++) {
            if (!p[i]) { bytes = i; break; }
            cp = (cp << 6) | (p[i] & 0x3F);
        }
        int w = 1;
        if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF) ||
            (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
            (cp >= 0xFE30 && cp <= 0xFE4F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
            (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1FAFF) ||
            (cp >= 0x20000 && cp <= 0x3FFFD)) {
            w = 2;
        } else if ((cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x1AB0 && cp <= 0x1AFF) ||
                   (cp >= 0x20D0 && cp <= 0x20FF)) {
            w = 0;
        }
        if (w > left) break;
        left -= w;
        p += bytes;
    }
    return (const char *)p;
}

static void draw_editor(App *app, Screen *s, LayoutNode *ln) {
    ScreenColor bg = bg_at(s, ln->rect.x, ln->rect.y, color_of(app, "panel", 0x0F0D2E));
    int x = ln->rect.x;
    int y = ln->rect.y;
    int w = ln->rect.w;
    int h = ln->rect.h;
    if (w <= 0 || h <= 0) return;
    ScreenRect all = {x, y, w, h};
    screen_fill(s, all, ' ', color_of(app, "star", 0xEEEEEE), bg);

    int gutter = w >= 24 ? 5 : 0;
    int textw = w - gutter;
    if (textw < 1) textw = w;

    if (app->cur_line < app->src_scroll) app->src_scroll = app->cur_line;
    if (app->cur_line >= app->src_scroll + h) app->src_scroll = app->cur_line - h + 1;
    if (app->src_scroll > app->src.count - 1 && app->src.count > 0) {
        app->src_scroll = app->src.count - 1;
    }
    if (app->src_scroll < 0) app->src_scroll = 0;

    int hscroll = 0;
    if (app->edit && app->cur_line >= 0 && app->cur_line < app->src.count) {
        int cw = display_prefix_width(app->src.lines[app->cur_line], app->cur_col);
        if (cw >= textw) hscroll = cw - textw + 1;
    }

    for (int row = 0; row < h; row++) {
        int idx = app->src_scroll + row;
        if (idx >= app->src.count) break;
        if (gutter) {
            char num[8];
            snprintf(num, sizeof(num), "%3d", idx + 1);
            draw_text(s, x, y + row, gutter - 1, num,
                      color_of(app, "dim", 0x625C9B), bg, 0, 1);
        }
        const char *line = app->src.lines[idx];
        const char *p = skip_display_columns(line, hscroll);
        draw_text(s, x + gutter, y + row, textw, p,
                  color_of(app, "star", 0xEEEEEE), bg, 0, 0);
    }

    if (app->edit && app->focus == FOCUS_EDITOR &&
        app->cur_line >= app->src_scroll && app->cur_line < app->src_scroll + h &&
        app->cur_line < app->src.count && app->cur_line >= 0) {
        int prow = app->cur_line - app->src_scroll;
        int cw = display_prefix_width(app->src.lines[app->cur_line], app->cur_col);
        int cx = x + gutter + cw - hscroll;
        int cy = y + prow;
        if (cx >= x + gutter && cx < x + w && cy >= y && cy < y + h &&
            cx >= 0 && cx < s->w && cy >= 0 && cy < s->h) {
            ScreenCell *cell = &s->cells[cy * s->w + cx];
            ScreenColor fg = cell->bg;
            ScreenColor b = cell->fg;
            uint32_t ch = cell->cp == 0xFFFFFFFFu ? ' ' : cell->cp;
            screen_put(s, cx, cy, ch, fg, b, 1);
            if (cell->cp == 0xFFFFFFFFu && cx + 1 < x + w && cx + 1 < s->w) {
                screen_put(s, cx + 1, cy, ' ', fg, b, 1);
            }
        }
    }
}

static int count_output_lines(const char *s) {
    if (!s || !*s) return 0;
    int n = 1;
    for (; *s; s++) if (*s == '\n') n++;
    return n;
}

static void draw_output(App *app, Screen *s, LayoutNode *ln) {
    ScreenColor bg = bg_at(s, ln->rect.x, ln->rect.y, color_of(app, "panel", 0x0F0D2E));
    ScreenRect all = {ln->rect.x, ln->rect.y, ln->rect.w, ln->rect.h};
    screen_fill(s, all, ' ', color_of(app, "star", 0xEEEEEE), bg);
    if (ln->rect.w <= 0 || ln->rect.h <= 0) return;

    char *combined = NULL;
    if (app->error && app->error[0]) {
        size_t n = strlen(app->output ? app->output : "") + strlen(app->error) + 64;
        combined = malloc(n);
        if (combined) {
            snprintf(combined, n, "%sAether error [行 %d]: %s\n",
                     app->output ? app->output : "", app->err_line, app->error);
        }
    } else {
        combined = strdup(app->output ? app->output : "");
    }
    if (!combined) return;

    int total = count_output_lines(combined);
    if (app->out_scroll > total - 1) app->out_scroll = total > 0 ? total - 1 : 0;
    if (app->out_scroll < 0) app->out_scroll = 0;

    if (total == 0 || (total == 1 && combined[0] == '\0')) {
        draw_text(s, ln->rect.x, ln->rect.y, ln->rect.w, "Ctrl-R 运行当前程序",
                  color_of(app, "dim", 0x625C9B), bg, 0, 0);
        free(combined);
        return;
    }

    const char *p = combined;
    int idx = 0;
    int row = 0;
    while (*p && row < ln->rect.h) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (idx >= app->out_scroll) {
            char line[512];
            if (len >= sizeof(line)) len = sizeof(line) - 1;
            memcpy(line, p, len);
            line[len] = '\0';
            int is_err = strstr(line, "Aether error") != NULL;
            ScreenColor fg = is_err ? color_of(app, "danger", 0xFF5470)
                                    : color_of(app, "star", 0xEEEEEE);
            draw_text(s, ln->rect.x, ln->rect.y + row, ln->rect.w, line, fg, bg, 0, 0);
            row++;
        }
        idx++;
        if (!nl) break;
        p = nl + 1;
    }
    free(combined);
}

static void draw_chart(App *app, Screen *s, LayoutNode *ln) {
    ScreenColor bg = bg_at(s, ln->rect.x, ln->rect.y, color_of(app, "panel", 0x0F0D2E));
    ScreenRect all = {ln->rect.x, ln->rect.y, ln->rect.w, ln->rect.h};
    screen_fill(s, all, ' ', color_of(app, "star", 0xEEEEEE), bg);
    if (ln->rect.w < 8 || ln->rect.h < 1) return;

    if (app->nbins == 0) {
        draw_text(s, ln->rect.x, ln->rect.y, ln->rect.w,
                  app->running ? "正在抽样…" : "运行 show histogram(n) 显示图形",
                  color_of(app, "dim", 0x625C9B), bg, 0, 0);
        return;
    }

    long max = 1;
    for (int i = 0; i < app->nbins; i++) {
        if (app->bins[i].count > max) max = app->bins[i].count;
    }
    int labelw = ln->rect.w >= 44 ? 17 : 9;
    int barw = ln->rect.w - labelw - 7;
    if (barw < 1) barw = 1;

    int rows = ln->rect.h;
    int step = 1;
    if (app->nbins > rows && rows > 0) step = (app->nbins + rows - 1) / rows;

    int row = 0;
    for (int i = 0; i < app->nbins && row < rows; i += step, row++) {
        char label[64];
        if (labelw > 12) {
            snprintf(label, sizeof(label), "%.3f..%.3f", app->bins[i].low, app->bins[i].high);
        } else {
            snprintf(label, sizeof(label), "%.2f", app->bins[i].low);
        }
        draw_text(s, ln->rect.x, ln->rect.y + row, labelw, label,
                  color_of(app, "dim", 0x625C9B), bg, 0, 0);
        int n = (int)((long)barw * app->bins[i].count / max);
        if (n < 1 && app->bins[i].count > 0) n = 1;
        for (int k = 0; k < n; k++) {
            screen_put(s, ln->rect.x + labelw + k, ln->rect.y + row, 0x2588,
                       color_of(app, "magenta", 0xFF3FBF), bg, 0);
        }
        char num[32];
        snprintf(num, sizeof(num), "%ld", app->bins[i].count);
        draw_text(s, ln->rect.x + ln->rect.w - 6, ln->rect.y + row, 6, num,
                  color_of(app, "muted", 0x8D87C9), bg, 0, 1);
    }
}

static void draw_bins(App *app, Screen *s, LayoutNode *ln) {
    ScreenColor bg = bg_at(s, ln->rect.x, ln->rect.y, color_of(app, "panel", 0x0F0D2E));
    ScreenRect all = {ln->rect.x, ln->rect.y, ln->rect.w, ln->rect.h};
    screen_fill(s, all, ' ', color_of(app, "star", 0xEEEEEE), bg);
    if (app->nbins == 0) return;
    if (app->bins_scroll > app->nbins - 1) app->bins_scroll = app->nbins > 0 ? app->nbins - 1 : 0;
    if (app->bins_scroll < 0) app->bins_scroll = 0;
    for (int row = 0; row < ln->rect.h; row++) {
        int i = app->bins_scroll + row;
        if (i >= app->nbins) break;
        char text[96];
        if (ln->rect.w >= 30) {
            snprintf(text, sizeof(text), "%8.3f..%-8.3f %5ld",
                     app->bins[i].low, app->bins[i].high, app->bins[i].count);
        } else {
            snprintf(text, sizeof(text), "%5.2f..%-5.2f %4ld",
                     app->bins[i].low, app->bins[i].high, app->bins[i].count);
        }
        draw_text(s, ln->rect.x, ln->rect.y + row, ln->rect.w, text,
                  color_of(app, "muted", 0x8D87C9), bg, 0, 0);
    }
}

static void draw_chips(App *app, Screen *s, LayoutNode *ln) {
    ScreenColor bg = bg_at(s, ln->rect.x, ln->rect.y, color_of(app, "panel", 0x0F0D2E));
    ScreenRect all = {ln->rect.x, ln->rect.y, ln->rect.w, ln->rect.h};
    screen_fill(s, all, ' ', color_of(app, "star", 0xEEEEEE), bg);
    char line[128];
    int row = 0;
    if (app->stats.has_mean && row < ln->rect.h) {
        snprintf(line, sizeof(line), "均值   %.5g", app->stats.mean);
        draw_text(s, ln->rect.x, ln->rect.y + row++, ln->rect.w, line,
                  color_of(app, "star", 0xEEEEEE), bg, 0, 0);
    }
    if (app->stats.has_stddev && row < ln->rect.h) {
        snprintf(line, sizeof(line), "标准差 %.5g", app->stats.stddev);
        draw_text(s, ln->rect.x, ln->rect.y + row++, ln->rect.w, line,
                  color_of(app, "mint", 0x5EF2C2), bg, 0, 0);
    }
    if (app->stats.has_count && row < ln->rect.h) {
        snprintf(line, sizeof(line), "样本数 %ld", app->stats.count);
        draw_text(s, ln->rect.x, ln->rect.y + row++, ln->rect.w, line,
                  color_of(app, "amber", 0xFFC857), bg, 0, 0);
    }
    if (!app->stats.has_mean && !app->stats.has_stddev && !app->stats.has_count) {
        draw_text(s, ln->rect.x, ln->rect.y, ln->rect.w, "运行后显示统计量",
                  color_of(app, "dim", 0x625C9B), bg, 0, 0);
    }
}

static void draw_dsl(App *app, Screen *s, LayoutNode *ln) {
    ScreenColor bg = bg_at(s, ln->rect.x, ln->rect.y, color_of(app, "panel", 0x0F0D2E));
    ScreenRect all = {ln->rect.x, ln->rect.y, ln->rect.w, ln->rect.h};
    screen_fill(s, all, ' ', color_of(app, "star", 0xEEEEEE), bg);
    if (!app->doc->source || ln->rect.h <= 0) return;

    /* 数行数，便于裁剪滚动。 */
    int total = 1;
    for (const char *p = app->doc->source; *p; p++) if (*p == '\n') total++;
    if (app->dsl_scroll > total - 1) app->dsl_scroll = total > 0 ? total - 1 : 0;
    if (app->dsl_scroll < 0) app->dsl_scroll = 0;

    const char *p = app->doc->source;
    int idx = 0, row = 0;
    while (*p && row < ln->rect.h) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (idx >= app->dsl_scroll) {
            char line[512];
            if (len >= sizeof(line)) len = sizeof(line) - 1;
            memcpy(line, p, len);
            line[len] = '\0';
            ScreenColor fg = color_of(app, "dim", 0x625C9B);
            if (line[0] == 's' && strncmp(line, "sample", 6) == 0) fg = color_of(app, "pink", 0xFF8AD9);
            else if (line[0] == 'a' && strncmp(line, "aether-ui", 9) == 0) fg = color_of(app, "magenta", 0xFF3FBF);
            draw_text(s, ln->rect.x, ln->rect.y + row, ln->rect.w, line, fg, bg, 0, 0);
            row++;
        }
        idx++;
        if (!nl) break;
        p = nl + 1;
    }
}

static void draw_spacer(App *app, Screen *s, LayoutNode *ln) {
    (void)app;
    const char *bgkey = aetui_prop(ln->node, "bg");
    if (!bgkey) return;
    ScreenColor bg = prop_color(app, ln->node, "bg", 0);
    ScreenRect r = {ln->rect.x, ln->rect.y, ln->rect.w, ln->rect.h};
    screen_fill(s, r, ' ', bg, bg);
}

static void render_node(App *app, Screen *s, LayoutNode *ln) {
    if (!ln || !ln->node) return;
    if (ln->rect.w <= 0 || ln->rect.h <= 0) return;
    const AetuiNode *n = ln->node;
    const char *kind = n->kind;

    if (strcmp(kind, "frame") == 0) draw_frame(app, s, ln);
    else fill_bg(app, s, ln);

    if (strcmp(kind, "label") == 0) draw_label(app, s, ln);
    else if (strcmp(kind, "button") == 0) draw_button(app, s, ln);
    else if (strcmp(kind, "nav") == 0) draw_nav(app, s, ln);
    else if (strcmp(kind, "rule") == 0) draw_rule(app, s, ln);
    else if (strcmp(kind, "spacer") == 0) draw_spacer(app, s, ln);
    else if (strcmp(kind, "lights") == 0) draw_lights(app, s, ln);
    else if (strcmp(kind, "lamp") == 0) draw_lamp(app, s, ln);
    else if (strcmp(kind, "tabs") == 0) draw_tabs(app, s, ln);
    else if (strcmp(kind, "address") == 0) draw_address(app, s, ln);
    else if (strcmp(kind, "list") == 0) draw_list(app, s, ln);
    else if (strcmp(kind, "editor") == 0) draw_editor(app, s, ln);
    else if (strcmp(kind, "output") == 0) draw_output(app, s, ln);
    else if (strcmp(kind, "chart") == 0) draw_chart(app, s, ln);
    else if (strcmp(kind, "bins") == 0) draw_bins(app, s, ln);
    else if (strcmp(kind, "chips") == 0) draw_chips(app, s, ln);
    else if (strcmp(kind, "dsl") == 0) draw_dsl(app, s, ln);

    for (int i = 0; i < ln->nchildren; i++) render_node(app, s, &ln->children[i]);
}

void app_render(App *app, Screen *screen) {
    ScreenColor bg = color_of(app, "void", 0x06051A);
    ScreenColor fg = color_of(app, "star", 0xEEEEEE);
    screen_clear(screen, fg, bg);

    if (screen->w < 60 || screen->h < 18) {
        const char *msg = "终端太小，至少需要 60 列 x 18 行";
        draw_text(screen, 0, screen->h / 2, screen->w, msg,
                  color_of(app, "danger", 0xFF5470), bg, 1, 2);
        return;
    }

    app->cols = screen->w;
    app->rows = screen->h;

    int chrome_h = layout_measure_height(app->doc->chrome, app->doc->nchrome, 0);
    if (chrome_h > screen->h - 6) chrome_h = screen->h > 6 ? screen->h - 6 : 0;
    if (chrome_h < 0) chrome_h = 0;

    LayoutRect top = {0, 0, screen->w, chrome_h};
    LayoutNode *chrome = layout_children(app->doc->chrome, app->doc->nchrome, top, 0, 0);
    if (chrome) {
        for (int i = 0; i < chrome->nchildren; i++) render_node(app, screen, &chrome->children[i]);
        layout_free(chrome);
    }

    int status_h = 1;
    int view_y = chrome_h;
    int view_h = screen->h - chrome_h - status_h;
    if (view_h < 0) view_h = 0;

    AetuiView *view = &app->doc->views[app->view];
    LayoutRect area = {0, view_y, screen->w, view_h};
    LayoutNode *root = layout_children(view->nodes, view->nnodes, area, 0, 0);
    if (root) {
        for (int i = 0; i < root->nchildren; i++) render_node(app, screen, &root->children[i]);
        layout_free(root);
    }

    /* 状态栏 */
    int sy = screen->h - 1;
    ScreenColor sfg = color_of(app, "muted", 0x8D87C9);
    ScreenColor sbg = color_of(app, "chrome2", 0x0D0B28);
    ScreenRect sr = {0, sy, screen->w, 1};
    screen_fill(screen, sr, ' ', sfg, sbg);
    if (app->cmd_mode) {
        char line[300];
        snprintf(line, sizeof(line), ":%s", app->command);
        draw_text(screen, 1, sy, screen->w - 2, line,
                  color_of(app, "amber", 0xFFC857), sbg, 0, 0);
    } else {
        char text[400];
        app_status_text(app, text, sizeof(text));
        draw_text(screen, 1, sy, screen->w - 2, text, sfg, sbg, 0, 0);
        char right[96];
        snprintf(right, sizeof(right), "Aether %s  C11", aether_version());
        draw_text(screen, screen->w - (int)strlen(right) - 2, sy, (int)strlen(right) + 1,
                  right, color_of(app, "dim", 0x625C9B), sbg, 0, 1);
    }
}
