/*
 * 浏览器主程序：状态、示例、输入、命令与终端循环。
 *
 * 界面只由 AetherUI 描述；这里负责把键盘事件和 Aether 解释器的结果送进
 * 渲染器。程序不依赖 ncurses，也不需要任何图形库。
 */
#define _POSIX_C_SOURCE 200809L

#include "app.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#ifndef SIGWINCH
#define SIGWINCH 28
#endif

/* ------------------------------------------------------------------------- */
/* 基础工具                                                                   */
/* ------------------------------------------------------------------------- */

static void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) {
        fputs("aether-browser: out of memory\n", stderr);
        exit(1);
    }
    return p;
}

static char *xstrdup(const char *s) {
    size_t n = strlen(s ? s : "");
    char *p = xmalloc(n + 1);
    if (s) memcpy(p, s, n + 1);
    else p[0] = '\0';
    return p;
}

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long n = ftell(f);
    if (n < 0 || n > 16 * 1024 * 1024) {
        fclose(f);
        return NULL;
    }
    rewind(f);
    char *buf = xmalloc((size_t)n + 1);
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    if (got != (size_t)n) {
        free(buf);
        return NULL;
    }
    buf[n] = '\0';
    return buf;
}

static int file_exists(const char *path) {
    struct stat st;
    return path && stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static void path_join(char *out, size_t cap, const char *a, const char *b) {
    if (!a || !*a) {
        snprintf(out, cap, "%s", b ? b : "");
        return;
    }
    size_t n = strlen(a);
    if (n && a[n - 1] == '/') snprintf(out, cap, "%s%s", a, b ? b : "");
    else snprintf(out, cap, "%s/%s", a, b ? b : "");
}

static void exe_dir(char *out, size_t cap) {
    out[0] = '\0';
#ifdef __APPLE__
    char raw[PATH_MAX];
    uint32_t size = sizeof(raw);
    if (_NSGetExecutablePath(raw, &size) == 0) {
        char resolved[PATH_MAX];
        if (realpath(raw, resolved)) snprintf(raw, sizeof(raw), "%s", resolved);
        char *slash = strrchr(raw, '/');
        if (slash) {
            *slash = '\0';
            snprintf(out, cap, "%s", raw);
        }
    }
#else
    char raw[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", raw, sizeof(raw) - 1);
    if (n > 0) {
        raw[n] = '\0';
        char *slash = strrchr(raw, '/');
        if (slash) {
            *slash = '\0';
            snprintf(out, cap, "%s", raw);
        }
    }
#endif
    if (!out[0]) snprintf(out, cap, ".");
}

/* ------------------------------------------------------------------------- */
/* 文本缓冲区与编辑器                                                          */
/* ------------------------------------------------------------------------- */

static void textbuf_init(TextBuf *tb) {
    memset(tb, 0, sizeof(*tb));
    tb->cap = 8;
    tb->lines = xmalloc((size_t)tb->cap * sizeof(char *));
    for (int i = 0; i < tb->cap; i++) tb->lines[i] = NULL;
    tb->lines[0] = xstrdup("");
    tb->count = 1;
}

static void textbuf_clear(TextBuf *tb) {
    for (int i = 0; i < tb->count; i++) free(tb->lines[i]);
    free(tb->lines);
    textbuf_init(tb);
}

static void textbuf_reserve(TextBuf *tb, int need) {
    if (need <= tb->cap) return;
    int old = tb->cap;
    while (tb->cap < need) tb->cap *= 2;
    tb->lines = realloc(tb->lines, (size_t)tb->cap * sizeof(char *));
    if (!tb->lines) exit(1);
    for (int i = old; i < tb->cap; i++) tb->lines[i] = NULL;
}

static void textbuf_set(TextBuf *tb, const char *text) {
    textbuf_clear(tb);
    if (!text) return;
    int line = 0;
    size_t len = strlen(text);
    char *cur = xmalloc(len + 1);
    size_t used = 0;
    for (size_t i = 0; i <= len; i++) {
        char c = text[i];
        if (c == '\r') continue;
        if (c == '\n' || c == '\0') {
            cur[used] = '\0';
            /* 展开制表符，编辑器按字符格移动光标。 */
            char expanded[4096];
            size_t e = 0;
            for (size_t k = 0; k < used && e + 5 < sizeof(expanded); k++) {
                if (cur[k] == '\t') {
                    int spaces = 4 - (int)(e % 4);
                    while (spaces-- > 0 && e + 1 < sizeof(expanded)) expanded[e++] = ' ';
                } else {
                    expanded[e++] = cur[k];
                }
            }
            expanded[e] = '\0';
            textbuf_reserve(tb, line + 1);
            free(tb->lines[line]);
            tb->lines[line] = xstrdup(expanded);
            line++;
            tb->count = line;
            used = 0;
            if (c == '\0') break;
        } else {
            if (used < len) cur[used++] = c;
        }
    }
    free(cur);
    if (tb->count == 0) {
        textbuf_reserve(tb, 1);
        tb->lines[0] = xstrdup("");
        tb->count = 1;
    }
}

static char *textbuf_join(const TextBuf *tb) {
    size_t total = 1;
    for (int i = 0; i < tb->count; i++) total += strlen(tb->lines[i]) + 1;
    char *out = xmalloc(total);
    size_t used = 0;
    for (int i = 0; i < tb->count; i++) {
        size_t n = strlen(tb->lines[i]);
        memcpy(out + used, tb->lines[i], n);
        used += n;
        out[used++] = '\n';
    }
    out[used] = '\0';
    return out;
}

static int utf8_prev(const char *s, int pos) {
    if (pos <= 0) return 0;
    pos--;
    while (pos > 0 && ((unsigned char)s[pos] & 0xC0) == 0x80) pos--;
    return pos;
}

static int utf8_next(const char *s, int len, int pos) {
    if (pos >= len) return len;
    pos++;
    while (pos < len && ((unsigned char)s[pos] & 0xC0) == 0x80) pos++;
    return pos;
}

static void editor_clamp(App *app) {
    if (app->cur_line < 0) app->cur_line = 0;
    if (app->cur_line >= app->src.count) app->cur_line = app->src.count - 1;
    if (app->cur_line < 0) app->cur_line = 0;
    int len = (int)strlen(app->src.lines[app->cur_line]);
    if (app->cur_col < 0) app->cur_col = 0;
    if (app->cur_col > len) app->cur_col = len;
}

static void editor_insert_char(App *app, uint32_t cp) {
    char enc[5] = {0};
    int n = 0;
    if (cp < 0x80) {
        enc[n++] = (char)cp;
    } else if (cp < 0x800) {
        enc[n++] = (char)(0xC0 | (cp >> 6));
        enc[n++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        enc[n++] = (char)(0xE0 | (cp >> 12));
        enc[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        enc[n++] = (char)(0x80 | (cp & 0x3F));
    } else {
        enc[n++] = (char)(0xF0 | (cp >> 18));
        enc[n++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        enc[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        enc[n++] = (char)(0x80 | (cp & 0x3F));
    }
    char *line = app->src.lines[app->cur_line];
    int len = (int)strlen(line);
    char *next = xmalloc((size_t)len + (size_t)n + 1);
    memcpy(next, line, (size_t)app->cur_col);
    memcpy(next + app->cur_col, enc, (size_t)n);
    memcpy(next + app->cur_col + n, line + app->cur_col, (size_t)(len - app->cur_col) + 1);
    free(line);
    app->src.lines[app->cur_line] = next;
    app->cur_col += n;
}

static void editor_newline(App *app) {
    char *line = app->src.lines[app->cur_line];
    int len = (int)strlen(line);
    char *before = xmalloc((size_t)app->cur_col + 1);
    memcpy(before, line, (size_t)app->cur_col);
    before[app->cur_col] = '\0';
    char *after = xstrdup(line + app->cur_col);
    textbuf_reserve(&app->src, app->src.count + 1);
    for (int i = app->src.count; i > app->cur_line + 1; i--) {
        app->src.lines[i] = app->src.lines[i - 1];
    }
    app->src.lines[app->cur_line] = before;
    app->src.lines[app->cur_line + 1] = after;
    app->src.count++;
    app->cur_line++;
    app->cur_col = 0;
    (void)len;
}

static void editor_backspace(App *app) {
    if (app->cur_col > 0) {
        char *line = app->src.lines[app->cur_line];
        int prev = utf8_prev(line, app->cur_col);
        memmove(line + prev, line + app->cur_col, strlen(line + app->cur_col) + 1);
        app->cur_col = prev;
    } else if (app->cur_line > 0) {
        char *prev = app->src.lines[app->cur_line - 1];
        char *cur = app->src.lines[app->cur_line];
        int plen = (int)strlen(prev);
        char *joined = xmalloc((size_t)plen + strlen(cur) + 1);
        strcpy(joined, prev);
        strcat(joined, cur);
        free(prev);
        free(cur);
        app->src.lines[app->cur_line - 1] = joined;
        for (int i = app->cur_line; i < app->src.count - 1; i++) {
            app->src.lines[i] = app->src.lines[i + 1];
        }
        app->src.count--;
        app->cur_line--;
        app->cur_col = plen;
    }
}

static void editor_delete(App *app) {
    char *line = app->src.lines[app->cur_line];
    int len = (int)strlen(line);
    if (app->cur_col < len) {
        int next = utf8_next(line, len, app->cur_col);
        memmove(line + app->cur_col, line + next, strlen(line + next) + 1);
    }
}

void app_set_source(App *app, const char *text) {
    textbuf_set(&app->src, text);
    app->cur_line = 0;
    app->cur_col = 0;
    app->src_scroll = 0;
    app->example = -1;
}

/* ------------------------------------------------------------------------- */
/* 示例                                                                       */
/* ------------------------------------------------------------------------- */

typedef struct {
    const char *file;
    const char *name;
    const char *source;
} BuiltinExample;

static const BuiltinExample BUILTINS[] = {
    {"coin.aet", "抛硬币",
     "# 1000 次公平抛硬币\n"
     "seed 42\n\n"
     "sample 1000 {\n"
     "  tally bernoulli(0.5)\n"
     "}\n\n"
     "show mean\n"
     "show stddev\n"
     "show count\n"
     "show histogram(2)\n"},
    {"normal.aet", "正态抽样",
     "# 标准正态 2000 次\n"
     "seed 7\n\n"
     "sample 2000 {\n"
     "  let x = normal(0, 1)\n"
     "  tally x\n"
     "}\n\n"
     "show mean\n"
     "show stddev\n"
     "show min\n"
     "show max\n"
     "show histogram(10)\n"},
    {"exponential.aet", "指数分布",
     "# 到达间隔，lambda = 1.5\n"
     "seed 2024\n\n"
     "sample 4000 {\n"
     "  tally exponential(1.5)\n"
     "}\n\n"
     "show mean\n"
     "show stddev\n"
     "show histogram(12)\n"},
    {"conditional.aet", "条件筛选",
     "# 只保留小于 0.3 的均匀抽样\n"
     "seed 11\n\n"
     "sample 800 {\n"
     "  let x = uniform(0, 1)\n"
     "  if x < 0.3 {\n"
     "    tally x\n"
     "  }\n"
     "}\n\n"
     "show mean\n"
     "show histogram(8)\n"},
    {"choice.aet", "类别抽样",
     "# 从列表里等概率取一个\n"
     "seed 3\n\n"
     "let outcomes = [\"晴\", \"雨\", \"雪\"]\n\n"
     "sample 500 {\n"
     "  tally choice(outcomes)\n"
     "}\n\n"
     "show count\n"},
};

static int count_builtins(void) {
    return (int)(sizeof(BUILTINS) / sizeof(BUILTINS[0]));
}

static char *find_example_dir(void) {
    char dir[PATH_MAX], cand[PATH_MAX];
    exe_dir(dir, sizeof(dir));
    const char *rels[] = {
        "../../../后端语言/示例",
        "../../后端语言/示例",
        "../../../../后端语言/示例",
        "../示例",
        "示例",
        NULL
    };
    for (int i = 0; rels[i]; i++) {
        path_join(cand, sizeof(cand), dir, rels[i]);
        DIR *d = opendir(cand);
        if (d) {
            closedir(d);
            return xstrdup(cand);
        }
    }
    const char *cwds[] = {"后端语言/示例", "示例", "examples", NULL};
    for (int i = 0; cwds[i]; i++) {
        DIR *d = opendir(cwds[i]);
        if (d) {
            closedir(d);
            return xstrdup(cwds[i]);
        }
    }
    return NULL;
}

static void load_examples(App *app) {
    char *dir = find_example_dir();
    int n = count_builtins();
    for (int i = 0; i < n && app->nexamples < APP_MAX_EXAMPLES; i++) {
        Example *e = &app->examples[app->nexamples];
        memset(e, 0, sizeof(*e));
        e->name = xstrdup(BUILTINS[i].name);
        char path[PATH_MAX];
        path[0] = '\0';
        if (dir) path_join(path, sizeof(path), dir, BUILTINS[i].file);
        if (dir && file_exists(path)) {
            e->source = read_file(path);
            e->path = xstrdup(path);
        }
        if (!e->source) e->source = xstrdup(BUILTINS[i].source);
        app->nexamples++;
    }
    free(dir);
}

void app_parse_output(App *app) {
    memset(&app->stats, 0, sizeof(app->stats));
    app->nbins = 0;
    if (!app->output) return;

    char *copy = xstrdup(app->output);
    char *save = NULL;
    for (char *line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        double v = 0;
        if (sscanf(line, "mean = %lf", &v) == 1) {
            app->stats.mean = v;
            app->stats.has_mean = 1;
        } else if (sscanf(line, "stddev = %lf", &v) == 1) {
            app->stats.stddev = v;
            app->stats.has_stddev = 1;
        } else if (sscanf(line, "min = %lf", &v) == 1) {
            app->stats.min = v;
            app->stats.has_min = 1;
        } else if (sscanf(line, "max = %lf", &v) == 1) {
            app->stats.max = v;
            app->stats.has_max = 1;
        } else if (sscanf(line, "count = %ld", &app->stats.count) == 1) {
            app->stats.has_count = 1;
        } else {
            char *dots = strstr(line, "..");
            if (dots && app->nbins < APP_MAX_BINS) {
                char *end = NULL;
                double lo = strtod(line, &end);
                if (end && end != line) {
                    double hi = strtod(dots + 2, &end);
                    if (end && end != dots + 2) {
                        char *sp = strrchr(line, ' ');
                        if (sp) {
                            long c = strtol(sp + 1, NULL, 10);
                            app->bins[app->nbins].low = lo;
                            app->bins[app->nbins].high = hi;
                            app->bins[app->nbins].count = c;
                            app->nbins++;
                        }
                    }
                }
            }
        }
    }
    free(copy);
}

void app_run_source(App *app) {
    char *source = textbuf_join(&app->src);
    app->running = 1;
    AetherResult r = aether_run_source(source);
    app->running = 0;
    free(source);

    free(app->output);
    free(app->error);
    app->output = xstrdup(r.output ? r.output : "");
    app->error = xstrdup(r.error ? r.error : "");
    app->err_line = r.line;
    app->status = r.ok ? 1 : -1;
    app->out_scroll = 0;
    app->bins_scroll = 0;
    aether_result_free(&r);

    app_parse_output(app);
    if (app->status > 0) {
        int lines = 0;
        for (const char *p = app->output; *p; p++) if (*p == '\n') lines++;
        snprintf(app->message, sizeof(app->message), "运行完成：%d 行输出，%d 个分箱",
                 lines, app->nbins);
    } else {
        snprintf(app->message, sizeof(app->message), "第 %d 行：%s", app->err_line,
                 app->error && app->error[0] ? app->error : "运行失败");
    }
}

void app_status_text(App *app, char *buf, size_t cap) {
    if (app->message[0]) {
        snprintf(buf, cap, "%s", app->message);
        return;
    }
    if (app->edit) {
        snprintf(buf, cap, "编辑中 · Ctrl-R 运行 · Esc 返回 · Ctrl-O 切换焦点 · Ctrl-C 中断");
    } else {
        snprintf(buf, cap, "就绪 · Ctrl-R 运行 · Ctrl-E 编辑 · Tab 切视图 · ↑↓ 选示例 · : 命令 · q 退出");
    }
}

/* ------------------------------------------------------------------------- */
/* 命令                                                                       */
/* ------------------------------------------------------------------------- */

static char *trim(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\n')) s[--n] = '\0';
    return s;
}

static void set_example(App *app, int index) {
    if (index < 0 || index >= app->nexamples) return;
    app->example = index;
    app_set_source(app, app->examples[index].source);
    app->example = index;
    snprintf(app->message, sizeof(app->message), "示例：%s", app->examples[index].name);
    app_run_source(app);
}

static void open_program(App *app, const char *path) {
    char *text = read_file(path);
    if (!text) {
        snprintf(app->message, sizeof(app->message), "打不开 %s", path);
        return;
    }
    app_set_source(app, text);
    free(text);
    if (app->nexamples < APP_MAX_EXAMPLES) {
        Example *e = &app->examples[app->nexamples];
        memset(e, 0, sizeof(*e));
        const char *base = strrchr(path, '/');
        e->name = xstrdup(base ? base + 1 : path);
        e->path = xstrdup(path);
        e->source = textbuf_join(&app->src);
        app->example = app->nexamples;
        app->nexamples++;
    }
    snprintf(app->message, sizeof(app->message), "已打开 %s", path);
    app_run_source(app);
}

static int load_ui(App *app, const char *path, char *errbuf, size_t errcap) {
    AetuiError err;
    AetuiDoc *doc = aetui_load(path, &err);
    if (!doc) {
        if (err.line > 0) snprintf(errbuf, errcap, "%s:%d: %s", path, err.line, err.message);
        else snprintf(errbuf, errcap, "%s: %s", path, err.message);
        return 0;
    }
    aetui_free(app->doc);
    app->doc = doc;
    free(app->ui_path);
    app->ui_path = xstrdup(path);
    if (app->view >= doc->nviews) app->view = 0;
    app->dsl_scroll = 0;
    return 1;
}

static void run_command(App *app, const char *raw) {
    char *copy = xstrdup(raw);
    char *cmd = trim(copy);
    if (!*cmd) {
        free(copy);
        return;
    }
    if (strcmp(cmd, "run") == 0) {
        app_run_source(app);
    } else if (strncmp(cmd, "open ", 5) == 0) {
        open_program(app, trim(cmd + 5));
    } else if (strncmp(cmd, "ui ", 3) == 0) {
        char err[300];
        if (!load_ui(app, trim(cmd + 3), err, sizeof(err))) {
            snprintf(app->message, sizeof(app->message), "%s", err);
        } else {
            snprintf(app->message, sizeof(app->message), "界面已切换");
        }
    } else if (strncmp(cmd, "view ", 5) == 0) {
        char *arg = trim(cmd + 5);
        int idx = atoi(arg) - 1;
        if (idx >= 0 && idx < app->doc->nviews) {
            app->view = idx;
        } else {
            for (int i = 0; i < app->doc->nviews; i++) {
                if (strcmp(app->doc->views[i].id, arg) == 0) app->view = i;
            }
        }
    } else if (strncmp(cmd, "example ", 8) == 0) {
        int idx = atoi(trim(cmd + 8)) - 1;
        set_example(app, idx);
    } else if (strcmp(cmd, "clear") == 0) {
        free(app->output);
        app->output = xstrdup("");
        free(app->error);
        app->error = xstrdup("");
        app->status = 0;
        app->nbins = 0;
        app->message[0] = '\0';
    } else if (strcmp(cmd, "keys") == 0) {
        app->view = 3 < app->doc->nviews ? 3 : app->doc->nviews - 1;
    } else if (strcmp(cmd, "quit") == 0 || strcmp(cmd, "q") == 0) {
        app->force_quit = 1;
    } else {
        snprintf(app->message, sizeof(app->message), "未知命令：%s", cmd);
    }
    free(copy);
}

/* ------------------------------------------------------------------------- */
/* 终端与按键                                                                  */
/* ------------------------------------------------------------------------- */

typedef enum {
    K_NONE = 0,
    K_CHAR,
    K_UP,
    K_DOWN,
    K_LEFT,
    K_RIGHT,
    K_HOME,
    K_END,
    K_PGUP,
    K_PGDN,
    K_DELETE,
    K_TAB,
    K_BACKTAB,
    K_ENTER,
    K_BACKSPACE,
    K_ESC,
    K_CTRL_C,
    K_CTRL_L,
    K_CTRL_O,
    K_CTRL_R,
    K_CTRL_E
} KeyKind;

typedef struct {
    KeyKind kind;
    uint32_t ch;
} Key;

static volatile sig_atomic_t g_resized = 0;
static volatile sig_atomic_t g_stop = 0;

static void on_winch(int sig) {
    (void)sig;
    g_resized = 1;
}

static void on_interrupt(int sig) {
    (void)sig;
    aether_interrupt();
}

static int read_byte(int fd) {
    unsigned char c;
    for (;;) {
        ssize_t n = read(fd, &c, 1);
        if (n == 1) return c;
        if (n < 0 && errno == EINTR) {
            if (g_resized) return -2;
            continue;
        }
        return -1;
    }
}

static Key decode_key(int fd) {
    Key k = {K_NONE, 0};
    int c = read_byte(fd);
    if (c < 0) return k;

    if (c == 27) {
        /* 可能是单独的 Esc，也可能是 CSI/SS3 序列。等 40ms 判断。 */
        struct pollfd pfd = {fd, POLLIN, 0};
        if (poll(&pfd, 1, 40) <= 0) {
            k.kind = K_ESC;
            return k;
        }
        unsigned char next;
        ssize_t n = read(fd, &next, 1);
        if (n != 1) {
            k.kind = K_ESC;
            return k;
        }
        if (next == '[') {
            unsigned char buf[8];
            int len = 0;
            while (len < (int)sizeof(buf) - 1) {
                unsigned char b;
                if (read(fd, &b, 1) != 1) break;
                buf[len++] = b;
                if (b >= 0x40 && b <= 0x7e) break;
            }
            buf[len] = '\0';
            if (len == 1) {
                switch (buf[0]) {
                case 'A': k.kind = K_UP; break;
                case 'B': k.kind = K_DOWN; break;
                case 'C': k.kind = K_RIGHT; break;
                case 'D': k.kind = K_LEFT; break;
                case 'H': k.kind = K_HOME; break;
                case 'F': k.kind = K_END; break;
                case 'Z': k.kind = K_BACKTAB; break;
                default: k.kind = K_NONE; break;
                }
            } else if (buf[len - 1] == '~') {
                int num = atoi((char *)buf);
                if (num == 1 || num == 7) k.kind = K_HOME;
                else if (num == 4 || num == 8) k.kind = K_END;
                else if (num == 3) k.kind = K_DELETE;
                else if (num == 5) k.kind = K_PGUP;
                else if (num == 6) k.kind = K_PGDN;
            }
            return k;
        }
        if (next == 'O') {
            unsigned char b;
            if (read(fd, &b, 1) == 1) {
                if (b == 'H') k.kind = K_HOME;
                else if (b == 'F') k.kind = K_END;
            }
            return k;
        }
        k.kind = K_ESC;
        return k;
    }

    if (c == 3) {
        k.kind = K_CTRL_C;
        return k;
    }
    if (c == 12) {
        k.kind = K_CTRL_L;
        return k;
    }
    if (c == 15) {
        k.kind = K_CTRL_O;
        return k;
    }
    if (c == 18) {
        k.kind = K_CTRL_R;
        return k;
    }
    if (c == 5) {
        k.kind = K_CTRL_E;
        return k;
    }
    if (c == 9) {
        k.kind = K_TAB;
        return k;
    }
    if (c == 13 || c == 10) {
        k.kind = K_ENTER;
        return k;
    }
    if (c == 127 || c == 8) {
        k.kind = K_BACKSPACE;
        return k;
    }
    if (c < 32) return k;

    if (c < 0x80) {
        k.kind = K_CHAR;
        k.ch = (uint32_t)c;
        return k;
    }

    unsigned char seq[4] = {(unsigned char)c, 0, 0, 0};
    int need = (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : 3;
    for (int i = 1; i <= need; i++) {
        int b = read_byte(fd);
        if (b < 0) return k;
        seq[i] = (unsigned char)b;
    }
    uint32_t cp = seq[0] & (need == 1 ? 0x1F : need == 2 ? 0x0F : 0x07);
    for (int i = 1; i <= need; i++) cp = (cp << 6) | (seq[i] & 0x3F);
    k.kind = K_CHAR;
    k.ch = cp;
    return k;
}

static int term_size(int *cols, int *rows) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        *cols = ws.ws_col;
        *rows = ws.ws_row;
        return 0;
    }
    *cols = 100;
    *rows = 36;
    return -1;
}

/* ------------------------------------------------------------------------- */
/* 输入处理                                                                   */
/* ------------------------------------------------------------------------- */

static void scroll_active(App *app, int delta) {
    if (app->focus == FOCUS_OUTPUT) {
        app->out_scroll += delta;
        if (app->out_scroll < 0) app->out_scroll = 0;
        return;
    }
    if (app->edit) {
        app->cur_line += delta;
        editor_clamp(app);
        return;
    }
    if (app->view >= 0 && app->view < app->doc->nviews) {
        const char *id = app->doc->views[app->view].id;
        if (strcmp(id, "dsl") == 0) {
            app->dsl_scroll += delta;
            if (app->dsl_scroll < 0) app->dsl_scroll = 0;
        } else {
            app->bins_scroll += delta;
            if (app->bins_scroll < 0) app->bins_scroll = 0;
        }
    }
}

static void handle_key(App *app, Key k) {
    app->message[0] = '\0';

    if (app->cmd_mode) {
        if (k.kind == K_ENTER) {
            run_command(app, app->command);
            app->cmd_mode = 0;
            app->command[0] = '\0';
        } else if (k.kind == K_ESC || k.kind == K_CTRL_C) {
            app->cmd_mode = 0;
            app->command[0] = '\0';
        } else if (k.kind == K_BACKSPACE) {
            size_t n = strlen(app->command);
            if (n > 0) app->command[n - 1] = '\0';
        } else if (k.kind == K_CHAR) {
            size_t n = strlen(app->command);
            char enc[5] = {0};
            int m = 0;
            uint32_t cp = k.ch;
            if (cp < 0x80) enc[m++] = (char)cp;
            else if (cp < 0x800) {
                enc[m++] = (char)(0xC0 | (cp >> 6));
                enc[m++] = (char)(0x80 | (cp & 0x3F));
            } else if (cp < 0x10000) {
                enc[m++] = (char)(0xE0 | (cp >> 12));
                enc[m++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                enc[m++] = (char)(0x80 | (cp & 0x3F));
            } else {
                enc[m++] = (char)(0xF0 | (cp >> 18));
                enc[m++] = (char)(0x80 | ((cp >> 12) & 0x3F));
                enc[m++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                enc[m++] = (char)(0x80 | (cp & 0x3F));
            }
            if (n + (size_t)m < sizeof(app->command) - 1) {
                memcpy(app->command + n, enc, (size_t)m);
                app->command[n + m] = '\0';
            }
        }
        return;
    }

    if (k.kind == K_CTRL_C) {
        snprintf(app->message, sizeof(app->message), "已请求中断");
        aether_interrupt();
        return;
    }
    if (k.kind == K_CTRL_L) return;
    if (k.kind == K_CTRL_R) {
        app_run_source(app);
        return;
    }
    if (k.kind == K_CTRL_E) {
        app->edit = !app->edit;
        app->focus = FOCUS_EDITOR;
        snprintf(app->message, sizeof(app->message), app->edit ? "编辑模式" : "浏览模式");
        return;
    }
    if (k.kind == K_CTRL_O) {
        app->focus = app->focus == FOCUS_EDITOR ? FOCUS_OUTPUT : FOCUS_EDITOR;
        snprintf(app->message, sizeof(app->message),
                 app->focus == FOCUS_EDITOR ? "焦点：编辑器" : "焦点：输出");
        return;
    }

    if (app->edit) {
        switch (k.kind) {
        case K_ESC:
            app->edit = 0;
            snprintf(app->message, sizeof(app->message), "浏览模式");
            return;
        case K_LEFT:
            app->cur_col = utf8_prev(app->src.lines[app->cur_line], app->cur_col);
            return;
        case K_RIGHT:
            app->cur_col = utf8_next(app->src.lines[app->cur_line],
                                     (int)strlen(app->src.lines[app->cur_line]), app->cur_col);
            return;
        case K_HOME:
            app->cur_col = 0;
            return;
        case K_END:
            app->cur_col = (int)strlen(app->src.lines[app->cur_line]);
            return;
        case K_UP:
            if (app->cur_line > 0) {
                app->cur_line--;
                editor_clamp(app);
            }
            return;
        case K_DOWN:
            if (app->cur_line < app->src.count - 1) {
                app->cur_line++;
                editor_clamp(app);
            }
            return;
        case K_PGUP:
            app->cur_line -= 10;
            editor_clamp(app);
            return;
        case K_PGDN:
            app->cur_line += 10;
            editor_clamp(app);
            return;
        case K_BACKSPACE:
            editor_backspace(app);
            return;
        case K_DELETE:
            editor_delete(app);
            return;
        case K_ENTER:
            editor_newline(app);
            return;
        case K_TAB:
            editor_insert_char(app, ' ');
            editor_insert_char(app, ' ');
            return;
        case K_CHAR:
            editor_insert_char(app, k.ch);
            return;
        default:
            return;
        }
    }

    /* 浏览模式 */
    switch (k.kind) {
    case K_ESC:
        return;
    case K_TAB:
        app->view = (app->view + 1) % app->doc->nviews;
        return;
    case K_BACKTAB:
        app->view = (app->view + app->doc->nviews - 1) % app->doc->nviews;
        return;
    case K_LEFT:
        app->view = (app->view + app->doc->nviews - 1) % app->doc->nviews;
        return;
    case K_RIGHT:
        app->view = (app->view + 1) % app->doc->nviews;
        return;
    case K_UP:
        if (app->nexamples > 0) set_example(app, (app->example <= 0 ? app->nexamples : app->example) - 1);
        return;
    case K_DOWN:
        if (app->nexamples > 0) set_example(app, (app->example + 1) % app->nexamples);
        return;
    case K_PGUP:
        scroll_active(app, -5);
        return;
    case K_PGDN:
        scroll_active(app, 5);
        return;
    case K_ENTER:
        app->edit = 1;
        app->focus = FOCUS_EDITOR;
        snprintf(app->message, sizeof(app->message), "编辑模式");
        return;
    case K_CHAR:
        switch (k.ch) {
        case 'q':
            app->force_quit = 1;
            return;
        case 'e':
            app->edit = 1;
            app->focus = FOCUS_EDITOR;
            return;
        case 'r':
            app_run_source(app);
            return;
        case 'c':
            free(app->output); app->output = xstrdup("");
            free(app->error); app->error = xstrdup("");
            app->nbins = 0;
            app->status = 0;
            return;
        case 'h':
        case '?':
            app->view = 3 < app->doc->nviews ? 3 : app->doc->nviews - 1;
            return;
        case ':':
            app->cmd_mode = 1;
            app->command[0] = '\0';
            return;
        case '[':
            if (app->nexamples > 0) set_example(app, (app->example + app->nexamples - 1) % app->nexamples);
            return;
        case ']':
            if (app->nexamples > 0) set_example(app, (app->example + 1) % app->nexamples);
            return;
        case 'n':
            if (app->nexamples > 0) set_example(app, (app->example + 1) % app->nexamples);
            return;
        case 'p':
            if (app->nexamples > 0) set_example(app, (app->example + app->nexamples - 1) % app->nexamples);
            return;
        default:
            if (k.ch >= '1' && k.ch <= '9') {
                int idx = (int)(k.ch - '1');
                if (idx < app->doc->nviews) app->view = idx;
            }
            return;
        }
    default:
        return;
    }
}

/* ------------------------------------------------------------------------- */
/* 运行                                                                       */
/* ------------------------------------------------------------------------- */

static char *default_ui_path(void) {
    char dir[PATH_MAX], cand[PATH_MAX];
    exe_dir(dir, sizeof(dir));
    const char *rels[] = {
        "../界面/aether-observatory.aetui",
        "界面/aether-observatory.aetui",
        "../../前端语言/浏览器/界面/aether-observatory.aetui",
        "../../../前端语言/浏览器/界面/aether-observatory.aetui",
        NULL
    };
    for (int i = 0; rels[i]; i++) {
        path_join(cand, sizeof(cand), dir, rels[i]);
        if (file_exists(cand)) return xstrdup(cand);
    }
    const char *cwds[] = {
        "前端语言/浏览器/界面/aether-observatory.aetui",
        "aether-observatory.aetui",
        "界面/aether-observatory.aetui",
        NULL
    };
    for (int i = 0; cwds[i]; i++) {
        if (file_exists(cwds[i])) return xstrdup(cwds[i]);
    }
    return NULL;
}

static int node_contains_kind(const AetuiNode *node, const char *kind) {
    if (strcmp(node->kind, kind) == 0) return 1;
    for (int i = 0; i < node->nchildren; i++) {
        if (node_contains_kind(&node->children[i], kind)) return 1;
    }
    return 0;
}

static int doc_has_data_widget(const AetuiDoc *doc) {
    static const char *kinds[] = {"editor", "output", "chart", "bins", NULL};
    for (int v = 0; v < doc->nviews; v++) {
        for (int i = 0; i < doc->views[v].nnodes; i++) {
            for (int k = 0; kinds[k]; k++) {
                if (node_contains_kind(&doc->views[v].nodes[i], kinds[k])) return 1;
            }
        }
    }
    return 0;
}

int app_run(const AppOptions *opt) {
    App app;
    memset(&app, 0, sizeof(app));
    textbuf_init(&app.src);
    app.view = 0;
    app.example = -1;
    app.focus = FOCUS_EDITOR;

    char err[300];
    char *ui_path = opt->ui_path ? xstrdup(opt->ui_path) : default_ui_path();
    if (!ui_path) {
        fputs("aether-browser: 找不到界面文件 aether-observatory.aetui\n", stderr);
        fputs("用 --ui <文件> 指定一份 AetherUI 文档。\n", stderr);
        return 2;
    }
    if (!load_ui(&app, ui_path, err, sizeof(err))) {
        fprintf(stderr, "aether-browser: %s\n", err);
        free(ui_path);
        return 2;
    }
    app.ui_path = xstrdup(ui_path);
    free(ui_path);
    if (opt->view > 0 && opt->view < app.doc->nviews) app.view = opt->view;

    load_examples(&app);
    if (app.nexamples > 0) {
        app.example = 0;
        app_set_source(&app, app.examples[0].source);
        app.example = 0;
    } else {
        app_set_source(&app, BUILTINS[0].source);
    }
    if (opt->program_path) open_program(&app, opt->program_path);
    if (doc_has_data_widget(app.doc) || opt->program_path) app_run_source(&app);
    else snprintf(app.message, sizeof(app.message), "就绪");

    if (opt->dump) {
        int w = opt->width > 0 ? opt->width : app.doc->cols;
        int h = opt->height > 0 ? opt->height : app.doc->rows;
        if (w < 40) w = 40;
        if (h < 12) h = 12;
        Screen screen;
        screen_init(&screen, w, h, 0xEEEEEE, 0x06051A);
        app.cols = w;
        app.rows = h;
        app_render(&app, &screen);
        char *plain = screen_to_plain(&screen);
        if (plain) {
            fputs(plain, stdout);
            free(plain);
        }
        screen_free(&screen);
        /* 释放资源和交互模式共用。 */
        for (int i = 0; i < app.nexamples; i++) {
            free(app.examples[i].path);
            free(app.examples[i].name);
            free(app.examples[i].source);
        }
        free(app.output);
        free(app.error);
        free(app.ui_path);
        textbuf_clear(&app.src);
        aetui_free(app.doc);
        return 0;
    }

    int tty = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    if (!tty) {
        fputs("aether-browser: 标准输入或输出不是终端；用 --dump 输出一帧。\n", stderr);
        return 2;
    }

    struct termios saved, raw;
    if (tcgetattr(STDIN_FILENO, &saved) != 0) {
        perror("tcgetattr");
        return 2;
    }
    raw = saved;
    raw.c_lflag &= (tcflag_t)~(ICANON | ECHO);
    raw.c_iflag &= (tcflag_t)~(IXON | ICRNL);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_winch;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGWINCH, &sa, NULL);
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_interrupt;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);

    fputs("\033[?1049h\033[?25l\033[2J", stdout);
    fflush(stdout);

    int cols = 100, rows = 36;
    term_size(&cols, &rows);
    Screen screen;
    screen_init(&screen, cols, rows, 0xEEEEEE, 0x06051A);

    while (!app.force_quit && !g_stop) {
        if (g_resized) {
            g_resized = 0;
            term_size(&cols, &rows);
            screen_free(&screen);
            screen_init(&screen, cols, rows, 0xEEEEEE, 0x06051A);
        }
        app.cols = screen.w;
        app.rows = screen.h;
        app_render(&app, &screen);
        char *frame = screen_to_ansi(&screen);
        if (frame) {
            fputs("\033[H", stdout);
            fputs(frame, stdout);
            fflush(stdout);
            free(frame);
        }
        Key k = decode_key(STDIN_FILENO);
        if (k.kind == K_NONE) {
            if (g_resized) continue;
            continue;
        }
        handle_key(&app, k);
    }

    fputs("\033[0m\033[?25h\033[?1049l", stdout);
    fflush(stdout);
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved);

    screen_free(&screen);
    for (int i = 0; i < app.nexamples; i++) {
        free(app.examples[i].path);
        free(app.examples[i].name);
        free(app.examples[i].source);
    }
    free(app.output);
    free(app.error);
    free(app.ui_path);
    textbuf_clear(&app.src);
    aetui_free(app.doc);
    return 0;
}
