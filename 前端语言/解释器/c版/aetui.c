/*
 * AetherUI 文档解析器实现。
 *
 * 解析器刻意保持行导向：一条节点占一行，属性与值用空白分隔，字符串用双引号。
 * 这样错误信息能直接指到行号，浏览器也能把同一份文件原样显示出来。
 */
#define _POSIX_C_SOURCE 200809L

#include "aetui.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------- */
/* 小工具：内存、字符串、错误                                                  */
/* ------------------------------------------------------------------------- */

static void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) {
        fputs("aetui: out of memory\n", stderr);
        exit(1);
    }
    return p;
}

static void *xrealloc(void *p, size_t n) {
    void *q = realloc(p, n ? n : 1);
    if (!q) {
        fputs("aetui: out of memory\n", stderr);
        exit(1);
    }
    return q;
}

static char *xstrdup(const char *s) {
    size_t n = strlen(s);
    char *p = xmalloc(n + 1);
    memcpy(p, s, n + 1);
    return p;
}

static char *xstrndup(const char *s, size_t n) {
    char *p = xmalloc(n + 1);
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

static void set_error(AetuiError *err, int line, const char *fmt, ...) {
    va_list ap;
    if (!err) return;
    err->line = line;
    va_start(ap, fmt);
    vsnprintf(err->message, sizeof(err->message), fmt, ap);
    va_end(ap);
}

/* ------------------------------------------------------------------------- */
/* 词法                                                                       */
/* ------------------------------------------------------------------------- */

typedef enum {
    T_WORD,
    T_STRING,
    T_LBRACE,
    T_RBRACE,
    T_NEWLINE,
    T_EOF,
    T_BAD
} TokKind;

typedef struct {
    TokKind kind;
    char *text;
    int line;
} Tok;

typedef struct {
    Tok *items;
    int count;
    int cap;
} TokVec;

static void tok_push(TokVec *v, TokKind kind, const char *text, int line) {
    if (v->count == v->cap) {
        v->cap = v->cap ? v->cap * 2 : 128;
        v->items = xrealloc(v->items, (size_t)v->cap * sizeof(Tok));
    }
    v->items[v->count].kind = kind;
    v->items[v->count].text = text ? xstrdup(text) : NULL;
    v->items[v->count].line = line;
    v->count++;
}

static void tok_free(TokVec *v) {
    for (int i = 0; i < v->count; i++) free(v->items[i].text);
    free(v->items);
    v->items = NULL;
    v->count = v->cap = 0;
}

/* 读取一个带转义的字符串，返回新的堆字符串。调用方已确认开头的双引号。 */
static char *scan_string(const char *s, size_t *used, int *bad) {
    size_t cap = 32;
    size_t len = 0;
    char *out = xmalloc(cap);
    size_t i = 1;
    while (s[i] && s[i] != '"') {
        char c = s[i++];
        if (c == '\\' && s[i]) {
            char e = s[i++];
            switch (e) {
            case 'n': c = '\n'; break;
            case 't': c = '\t'; break;
            case '"': c = '"'; break;
            case '\\': c = '\\'; break;
            default: c = e; break;
            }
        }
        if (len + 1 >= cap) {
            cap *= 2;
            out = xrealloc(out, cap);
        }
        out[len++] = c;
    }
    if (!s[i]) {
        *bad = 1;
        free(out);
        return NULL;
    }
    out[len] = '\0';
    *used = i + 1;
    return out;
}

static int lex(const char *src, TokVec *out, AetuiError *err) {
    int line = 1;
    size_t i = 0;
    while (src[i]) {
        char c = src[i];
        if (c == ' ' || c == '\t' || c == '\r') {
            i++;
            continue;
        }
        if (c == '\n') {
            tok_push(out, T_NEWLINE, NULL, line);
            line++;
            i++;
            continue;
        }
        if (c == '/' && src[i + 1] == '/') {
            while (src[i] && src[i] != '\n') i++;
            continue;
        }
        if (c == '{') {
            tok_push(out, T_LBRACE, NULL, line);
            i++;
            continue;
        }
        if (c == '}') {
            tok_push(out, T_RBRACE, NULL, line);
            i++;
            continue;
        }
        if (c == '"') {
            size_t used = 0;
            int bad = 0;
            char *text = scan_string(src + i, &used, &bad);
            if (bad) {
                set_error(err, line, "字符串缺少结尾的双引号");
                free(text);
                return 0;
            }
            tok_push(out, T_STRING, text, line);
            free(text);
            i += used;
            continue;
        }
        /* 普通单词：遇到空白、花括号、引号或行注释结束 */
        size_t start = i;
        while (src[i]) {
            char d = src[i];
            if (isspace((unsigned char)d) || d == '{' || d == '}' || d == '"') break;
            if (d == '/' && src[i + 1] == '/') break;
            i++;
        }
        if (i == start) {
            set_error(err, line, "无法识别的字符 '%c'", c);
            return 0;
        }
        char *word = xstrndup(src + start, i - start);
        tok_push(out, T_WORD, word, line);
        free(word);
    }
    tok_push(out, T_EOF, NULL, line);
    return 1;
}

/* ------------------------------------------------------------------------- */
/* 语法                                                                       */
/* ------------------------------------------------------------------------- */

#define MAX_NODES_PER_LIST 512

static const char *const KNOWN_KINDS[] = {
    "column", "row", "frame", "label", "button", "nav", "rule", "spacer",
    "list", "editor", "chart", "chips", "output", "bins", "dsl",
    "lights", "tabs", "address", "lamp", NULL
};

static const char *const KNOWN_PROPS[] = {
    "size", "grow", "pad", "gap", "w", "h", "bg", "border", "radius",
    "color", "font", "family", "tracking", "lh", "text", "dyn",
    "action", "tone", "align", "upper", NULL
};

static int contains(const char *const *list, const char *word) {
    for (int i = 0; list[i]; i++) {
        if (strcmp(list[i], word) == 0) return 1;
    }
    return 0;
}

static int is_integer_word(const char *s) {
    if (!s || !*s) return 0;
    if (*s == '-' || *s == '+') s++;
    if (!*s) return 0;
    for (; *s; s++) {
        if (!isdigit((unsigned char)*s)) return 0;
    }
    return 1;
}


typedef struct {
    Tok *toks;
    int count;
    int pos;
    AetuiError *err;
    int failed;
} Parser;

static Tok *peek(Parser *p) { return &p->toks[p->pos]; }

static Tok *advance(Parser *p) {
    Tok *t = &p->toks[p->pos];
    if (t->kind != T_EOF) p->pos++;
    return t;
}

static int at(Parser *p, TokKind kind) { return peek(p)->kind == kind; }

static int at_word(Parser *p, const char *word) {
    return peek(p)->kind == T_WORD && strcmp(peek(p)->text, word) == 0;
}

static int fail(Parser *p, const char *fmt, ...) {
    va_list ap;
    if (p->failed) return 0;
    p->failed = 1;
    p->err->line = peek(p)->line;
    va_start(ap, fmt);
    vsnprintf(p->err->message, sizeof(p->err->message), fmt, ap);
    va_end(ap);
    return 0;
}

static void skip_newlines(Parser *p) {
    while (at(p, T_NEWLINE)) advance(p);
}

static int expect_kind(Parser *p, TokKind kind, const char *what) {
    if (!at(p, kind)) return fail(p, "这里需要%s", what);
    advance(p);
    return 1;
}

static int expect_word(Parser *p, const char *word) {
    if (!at_word(p, word)) {
        return fail(p, "这里需要 '%s'，读到的是 '%s'",
                    word, peek(p)->text ? peek(p)->text : "行尾");
    }
    advance(p);
    return 1;
}

static int expect_line_end(Parser *p) {
    if (at(p, T_NEWLINE)) {
        advance(p);
        return 1;
    }
    if (at(p, T_EOF)) return 1;
    return fail(p, "这一行还有多余内容 '%s'",
                peek(p)->text ? peek(p)->text : "?");
}

static char *take_string(Parser *p, const char *what) {
    if (at(p, T_STRING) || at(p, T_WORD)) {
        char *s = xstrdup(advance(p)->text);
        return s;
    }
    fail(p, "这里需要%s", what);
    return NULL;
}

static int parse_node_list(Parser *p, AetuiNode **out_nodes, int *out_count);

/* 解析一行节点。pad 可以跟 1、2 或 4 个数字，其余属性只取一个值。 */
static int parse_node(Parser *p, AetuiNode *node) {
    memset(node, 0, sizeof(*node));
    Tok *kind = peek(p);
    if (kind->kind != T_WORD) return fail(p, "这里需要节点名");
    if (!contains(KNOWN_KINDS, kind->text)) return fail(p, "未知节点 '%s'", kind->text);
    snprintf(node->kind, sizeof(node->kind), "%s", kind->text);
    advance(p);

    while (!at(p, T_NEWLINE) && !at(p, T_RBRACE) && !at(p, T_LBRACE) && !at(p, T_EOF)) {
        Tok *key = peek(p);
        if (key->kind != T_WORD) return fail(p, "节点属性名必须是单词");
        if (!contains(KNOWN_PROPS, key->text)) {
            return fail(p, "节点 '%s' 不支持属性 '%s'", node->kind, key->text);
        }
        if (node->nprops >= AETUI_PROP_MAX) return fail(p, "节点属性太多");
        const char *prop = key->text;
        advance(p);

        char value[256];
        value[0] = '\0';
        if (strcmp(prop, "pad") == 0) {
            int n = 0;
            while (!at(p, T_NEWLINE) && !at(p, T_RBRACE) && !at(p, T_LBRACE) && !at(p, T_EOF)) {
                Tok *v = peek(p);
                if (v->kind != T_WORD || !is_integer_word(v->text)) break;
                if (n >= 4) break;
                if (n > 0) strncat(value, " ", sizeof(value) - strlen(value) - 1);
                strncat(value, v->text, sizeof(value) - strlen(value) - 1);
                n++;
                advance(p);
            }
            if (n == 0) return fail(p, "属性 'pad' 需要一个数字");
            if (n == 3) return fail(p, "属性 'pad' 需要 1、2 或 4 个数字");
        } else {
            Tok *v = peek(p);
            if (v->kind != T_WORD && v->kind != T_STRING) {
                return fail(p, "属性 '%s' 缺少值", prop);
            }
            snprintf(value, sizeof(value), "%s", v->text);
            advance(p);
        }

        node->props[node->nprops].key = xstrdup(prop);
        node->props[node->nprops].value = xstrdup(value);
        node->nprops++;
    }

    if (at(p, T_LBRACE)) {
        int is_container = strcmp(node->kind, "column") == 0 ||
                           strcmp(node->kind, "row") == 0 ||
                           strcmp(node->kind, "frame") == 0;
        if (!is_container) {
            return fail(p, "节点 '%s' 不能包含子节点", node->kind);
        }
        advance(p); /* { */
        if (!parse_node_list(p, &node->children, &node->nchildren)) return 0;
    }

    if (!expect_line_end(p)) return 0;
    return 1;
}

static int parse_node_list(Parser *p, AetuiNode **out_nodes, int *out_count) {
    int count = 0;
    skip_newlines(p);
    while (!at(p, T_RBRACE)) {
        if (at(p, T_EOF)) return fail(p, "块没有闭合的 '}'");
        if (count >= MAX_NODES_PER_LIST) return fail(p, "一个块里的节点超过 %d 个", MAX_NODES_PER_LIST);
        *out_nodes = xrealloc(*out_nodes, (size_t)(count + 1) * sizeof(AetuiNode));
        memset(&(*out_nodes)[count], 0, sizeof(AetuiNode));
        if (!parse_node(p, &(*out_nodes)[count])) return 0;
        count++;
        skip_newlines(p);
    }
    advance(p); /* } */
    *out_count = count;
    return 1;
}

static AetuiDoc *parse_document(const char *src, const char *origin,
                                AetuiError *err) {
    TokVec toks = {0};
    if (!lex(src, &toks, err)) {
        tok_free(&toks);
        return NULL;
    }

    Parser parser = {toks.items, toks.count, 0, err, 0};
    Parser *p = &parser;
    AetuiDoc *doc = xmalloc(sizeof(*doc));
    memset(doc, 0, sizeof(*doc));
    doc->source = xstrdup(src);
    doc->origin = xstrdup(origin ? origin : "<text>");

    int views_cap = 0, theme_cap = 0;
    int ok = 0;

    skip_newlines(p);
    if (!at_word(p, "aether-ui")) {
        fail(p, "文件必须以 'aether-ui 1' 开头");
        goto done;
    }
    advance(p);
    if (!at_word(p, "1")) {
        fail(p, "只支持 AetherUI 版本 1");
        goto done;
    }
    advance(p);
    if (!expect_line_end(p)) goto done;

    for (;;) {
        skip_newlines(p);
        if (at(p, T_EOF)) break;

        if (at_word(p, "meta")) {
            advance(p);
            char *title = take_string(p, "窗口标题");
            if (!title) goto done;
            if (!at(p, T_WORD) || !is_integer_word(peek(p)->text)) {
                free(title);
                fail(p, "meta 需要整数列数");
                goto done;
            }
            doc->cols = atoi(advance(p)->text);
            if (!at(p, T_WORD) || !is_integer_word(peek(p)->text)) {
                free(title);
                fail(p, "meta 需要整数行数");
                goto done;
            }
            doc->rows = atoi(advance(p)->text);
            if (doc->cols <= 0 || doc->rows <= 0 || doc->cols > 400 || doc->rows > 200) {
                free(title);
                fail(p, "meta 尺寸需要在 1..400 列、1..200 行之间");
                goto done;
            }
            free(doc->title);
            doc->title = title;
            if (!expect_line_end(p)) goto done;
        } else if (at_word(p, "theme")) {
            advance(p);
            if (!expect_kind(p, T_LBRACE, " '{'")) goto done;
            skip_newlines(p);
            while (!at(p, T_RBRACE)) {
                if (at(p, T_EOF)) {
                    fail(p, "theme 块没有闭合");
                    goto done;
                }
                if (!at(p, T_WORD)) {
                    fail(p, "theme 里需要颜色名");
                    goto done;
                }
                char *key = xstrdup(advance(p)->text);
                Tok *v = peek(p);
                if (v->kind != T_WORD && v->kind != T_STRING) {
                    free(key);
                    fail(p, "颜色 '%s' 缺少值", key);
                    goto done;
                }
                char *val = xstrdup(advance(p)->text);
                if (doc->ntheme == theme_cap) {
                    theme_cap = theme_cap ? theme_cap * 2 : 32;
                    doc->theme = xrealloc(doc->theme,
                                          (size_t)theme_cap * sizeof(AetuiThemeEntry));
                }
                doc->theme[doc->ntheme].key = key;
                doc->theme[doc->ntheme].value = val;
                doc->ntheme++;
                if (!expect_line_end(p)) goto done;
                skip_newlines(p);
            }
            advance(p);
            if (!expect_line_end(p)) goto done;
        } else if (at_word(p, "chrome")) {
            advance(p);
            if (!expect_kind(p, T_LBRACE, " '{'")) goto done;
            if (!parse_node_list(p, &doc->chrome, &doc->nchrome)) goto done;
            if (!expect_line_end(p)) goto done;
        } else if (at_word(p, "sample")) {
            advance(p);
            if (!expect_word(p, "view")) goto done;
            if (!at(p, T_WORD)) {
                fail(p, "view 需要标识符");
                goto done;
            }
            char *id = xstrdup(advance(p)->text);
            if (!expect_word(p, "title")) {
                free(id);
                goto done;
            }
            char *title = take_string(p, "视图标题");
            if (!title) {
                free(id);
                goto done;
            }
            if (!expect_kind(p, T_LBRACE, " '{'")) {
                free(id);
                free(title);
                goto done;
            }
            if (doc->nviews == views_cap) {
                views_cap = views_cap ? views_cap * 2 : 8;
                doc->views = xrealloc(doc->views, (size_t)views_cap * sizeof(AetuiView));
            }
            AetuiView *view = &doc->views[doc->nviews];
            memset(view, 0, sizeof(*view));
            view->id = id;
            view->title = title;
            if (!parse_node_list(p, &view->nodes, &view->nnodes)) {
                free(id);
                free(title);
                goto done;
            }
            if (!expect_line_end(p)) {
                free(id);
                free(title);
                goto done;
            }
            doc->nviews++;
        } else {
            fail(p, "无法识别的顶层语句 '%s'", peek(p)->text ? peek(p)->text : "?");
            goto done;
        }
    }

    if (!doc->title) doc->title = xstrdup("Aether");
    if (doc->cols <= 0) doc->cols = 100;
    if (doc->rows <= 0) doc->rows = 32;
    if (doc->nviews == 0) {
        fail(p, "至少需要一个 sample view");
        goto done;
    }
    ok = 1;

done:
    if (!ok) {
        aetui_free(doc);
        doc = NULL;
    }
    tok_free(&toks);
    return doc;
}

/* ------------------------------------------------------------------------- */
/* 对外接口                                                                   */
/* ------------------------------------------------------------------------- */

AetuiDoc *aetui_parse(const char *text, const char *origin, AetuiError *err) {
    if (err) {
        err->line = 0;
        err->message[0] = '\0';
    }
    if (!text) {
        set_error(err, 1, "没有可解析的文本");
        return NULL;
    }
    return parse_document(text, origin, err);
}

AetuiDoc *aetui_load(const char *path, AetuiError *err) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        set_error(err, 0, "打不开 '%s': %s", path, strerror(errno));
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        set_error(err, 0, "无法读取 '%s'", path);
        return NULL;
    }
    long size = ftell(f);
    if (size < 0 || size > 8 * 1024 * 1024) {
        fclose(f);
        set_error(err, 0, "'%s' 太大或无法定位", path);
        return NULL;
    }
    rewind(f);
    char *buf = xmalloc((size_t)size + 1);
    size_t got = fread(buf, 1, (size_t)size, f);
    fclose(f);
    if (got != (size_t)size) {
        free(buf);
        set_error(err, 0, "读取 '%s' 失败", path);
        return NULL;
    }
    buf[size] = '\0';
    AetuiDoc *doc = aetui_parse(buf, path, err);
    free(buf);
    return doc;
}

static void free_nodes(AetuiNode *nodes, int count) {
    for (int i = 0; i < count; i++) {
        AetuiNode *n = &nodes[i];
        for (int j = 0; j < n->nprops; j++) {
            free(n->props[j].key);
            free(n->props[j].value);
        }
        free_nodes(n->children, n->nchildren);
    }
    free(nodes);
}

void aetui_free(AetuiDoc *doc) {
    if (!doc) return;
    free(doc->title);
    free(doc->source);
    free(doc->origin);
    for (int i = 0; i < doc->ntheme; i++) {
        free(doc->theme[i].key);
        free(doc->theme[i].value);
    }
    free(doc->theme);
    free_nodes(doc->chrome, doc->nchrome);
    for (int v = 0; v < doc->nviews; v++) {
        AetuiView *view = &doc->views[v];
        free(view->id);
        free(view->title);
        free_nodes(view->nodes, view->nnodes);
    }
    free(doc->views);
    free(doc);
}

const char *aetui_prop(const AetuiNode *node, const char *key) {
    if (!node) return NULL;
    for (int i = 0; i < node->nprops; i++) {
        if (strcmp(node->props[i].key, key) == 0) return node->props[i].value;
    }
    return NULL;
}

static int count_nodes(const AetuiNode *nodes, int n) {
    int total = n;
    for (int i = 0; i < n; i++) total += count_nodes(nodes[i].children, nodes[i].nchildren);
    return total;
}

int aetui_count_doc_nodes(const AetuiDoc *doc) {
    int total = count_nodes(doc->chrome, doc->nchrome);
    for (int i = 0; i < doc->nviews; i++) total += count_nodes(doc->views[i].nodes, doc->views[i].nnodes);
    return total;
}
