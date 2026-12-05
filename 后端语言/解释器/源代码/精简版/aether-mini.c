/*
 * Aether 精简版解释器（教学用）。
 *
 * 这个文件把 Aether 的核心缩到一次能读完的规模：词法、语法、求值、
 * SplitMix64、五个分布、五种统计和直方图。适合对照《从零学会 Aether》
 * 阅读，也适合改造成自己的小语言。
 *
 * 与完整版的差别：
 *   - 没有 REPL、命令、文件搜索和嵌入接口，只有 run / eval / stdin；
 *   - AST 和值不释放，进程退出时交还操作系统；一次运行一次进程；
 *   - 错误处理只有一条全局错误，够用但不追求完整版的精细恢复；
 *   - 数字统一用 %.6g 输出，示例范围内与完整版一致。
 *
 * 构建：
 *     cc -std=c11 -O2 -o aether-mini aether-mini.c -lm
 * 运行：
 *     ./aether-mini run examples/coin.aet
 *     ./aether-mini eval 'sample 5 { tally bernoulli(0.5) } show count'
 */
#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define MINI_VERSION "1.0"
#define MAX_COUNT 1000000L
#define MAX_BINS 256

/* ===================================================================== */
/* 错误与内存                                                            */
/* ===================================================================== */

static int g_line = 1;
static char g_error[256];

static void *mem(size_t n) {
    void *p = calloc(1, n ? n : 1);
    if (!p) {
        fputs("aether-mini: out of memory\n", stderr);
        exit(1);
    }
    return p;
}

static char *dupstr(const char *s, size_t n) {
    char *p = mem(n + 1);
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

static void fail(int line, const char *fmt, ...) {
    if (g_error[0]) return;
    g_line = line;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_error, sizeof(g_error), fmt, ap);
    va_end(ap);
}

/* ===================================================================== */
/* 词法                                                                  */
/* ===================================================================== */

typedef enum {
    T_EOF,
    T_NUM,
    T_STR,
    T_IDENT,
    T_SYM,
    T_NL
} TokKind;

typedef struct {
    TokKind kind;
    double num;
    char *text;
    char sym[3];
    int line;
} Token;

typedef struct {
    Token *items;
    int count;
    int cap;
} Tokens;

static void tok_push(Tokens *v, Token t) {
    if (v->count == v->cap) {
        v->cap = v->cap ? v->cap * 2 : 128;
        v->items = realloc(v->items, (size_t)v->cap * sizeof(Token));
        if (!v->items) exit(1);
    }
    v->items[v->count++] = t;
}

static int ident_start(unsigned char c) {
    return isalpha(c) || c == '_' || c >= 0x80;
}

static int ident_cont(unsigned char c) {
    return ident_start(c) || isdigit(c);
}

static int lex(const char *src, Tokens *out) {
    int line = 1;
    const char *p = src;
    while (*p) {
        unsigned char c = (unsigned char)*p;
        if (c == ' ' || c == '\t' || c == '\r') {
            p++;
            continue;
        }
        if (c == '\n') {
            tok_push(out, (Token){T_NL, 0, NULL, {0}, line});
            line++;
            p++;
            continue;
        }
        if (c == '#') {
            while (*p && *p != '\n') p++;
            continue;
        }
        if (isdigit(c)) {
            char *end = NULL;
            double n = strtod(p, &end);
            if (end == p) {
                fail(line, "数字格式错误");
                return 0;
            }
            tok_push(out, (Token){T_NUM, n, NULL, {0}, line});
            p = end;
            continue;
        }
        if (c == '"') {
            p++;
            char buf[1024];
            int n = 0;
            while (*p && *p != '"') {
                char ch = *p++;
                if (ch == '\\' && *p) {
                    char e = *p++;
                    if (e == 'n') ch = '\n';
                    else if (e == 't') ch = '\t';
                    else if (e == '"') ch = '"';
                    else if (e == '\\') ch = '\\';
                    else {
                        fail(line, "未知转义 \\%c", e);
                        return 0;
                    }
                }
                if (n < (int)sizeof(buf) - 1) buf[n++] = ch;
            }
            if (*p != '"') {
                fail(line, "字符串没有结尾的双引号");
                return 0;
            }
            p++;
            buf[n] = '\0';
            tok_push(out, (Token){T_STR, 0, dupstr(buf, (size_t)n), {0}, line});
            continue;
        }
        if (ident_start(c)) {
            const char *start = p;
            while (*p && ident_cont((unsigned char)*p)) p++;
            tok_push(out, (Token){T_IDENT, 0, dupstr(start, (size_t)(p - start)), {0}, line});
            continue;
        }
        /* 双字符运算符优先 */
        if ((c == '=' && p[1] == '=') || (c == '!' && p[1] == '=') ||
            (c == '<' && p[1] == '=') || (c == '>' && p[1] == '=') ||
            (c == '&' && p[1] == '&') || (c == '|' && p[1] == '|')) {
            char s[3] = {(char)c, p[1], 0};
            tok_push(out, (Token){T_SYM, 0, NULL, {s[0], s[1], 0}, line});
            p += 2;
            continue;
        }
        const char *single = "+-*/%^<>=!()[]{},;";
        if (strchr(single, c)) {
            tok_push(out, (Token){T_SYM, 0, NULL, {(char)c, 0, 0}, line});
            p++;
            continue;
        }
        fail(line, "无法识别的字符 '%c'", c);
        return 0;
    }
    tok_push(out, (Token){T_EOF, 0, NULL, {0}, line});
    return 1;
}

/* ===================================================================== */
/* 语法树                                                                */
/* ===================================================================== */

typedef enum {
    E_NUM, E_STR, E_BOOL, E_VAR, E_LIST, E_STAT,
    E_UNARY, E_BINARY, E_CALL
} ExprKind;

typedef enum {
    OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_POW,
    OP_EQ, OP_NE, OP_LT, OP_LE, OP_GT, OP_GE,
    OP_AND, OP_OR, OP_NEG, OP_NOT
} Op;

typedef enum { ST_MEAN, ST_STDDEV, ST_MIN, ST_MAX, ST_COUNT } Stat;

typedef struct Expr Expr;
struct Expr {
    ExprKind kind;
    int line;
    double num;
    int boolean;
    char *text;
    Stat stat;
    Op op;
    Expr *a;
    Expr *b;
    Expr **items;
    int n;
};

typedef enum {
    S_SEED, S_SAMPLE, S_TALLY, S_SHOW, S_LET, S_ASSIGN, S_IF, S_REPEAT
} StmtKind;

typedef struct Stmt Stmt;
struct Stmt {
    StmtKind kind;
    int line;
    char *name;
    Expr *expr;
    Stat stat;
    Stmt **body;
    int nbody;
    Stmt **otherwise;
    int notherwise;
    int bins;
};

typedef struct {
    Token *toks;
    int pos;
    int in_sample;
} Parser;

static Expr *new_expr(ExprKind kind, int line) {
    Expr *e = mem(sizeof(Expr));
    e->kind = kind;
    e->line = line;
    return e;
}

static Stmt *new_stmt(StmtKind kind, int line) {
    Stmt *s = mem(sizeof(Stmt));
    s->kind = kind;
    s->line = line;
    return s;
}

static Token *peek(Parser *p) { return &p->toks[p->pos]; }

static Token *next(Parser *p) {
    Token *t = &p->toks[p->pos];
    if (t->kind != T_EOF) p->pos++;
    return t;
}

static int at_sym(Parser *p, const char *s) {
    Token *t = peek(p);
    return t->kind == T_SYM && strcmp(t->sym, s) == 0;
}

static int at_word(Parser *p, const char *s) {
    Token *t = peek(p);
    return t->kind == T_IDENT && strcmp(t->text, s) == 0;
}

static int eat_sym(Parser *p, const char *s) {
    if (!at_sym(p, s)) return 0;
    next(p);
    return 1;
}

static void skip_sep(Parser *p) {
    while (peek(p)->kind == T_NL || at_sym(p, ";")) next(p);
}

static Expr *parse_expr(Parser *p);
static Expr *parse_unary(Parser *p);
static int parse_block(Parser *p, Stmt ***out, int *n);
static int parse_stmt(Parser *p, Stmt **out);
static int parse_stmts(Parser *p, int in_block, Stmt ***out, int *n);

static Expr *parse_primary(Parser *p) {
    Token *t = peek(p);
    if (t->kind == T_NUM) {
        next(p);
        Expr *e = new_expr(E_NUM, t->line);
        e->num = t->num;
        return e;
    }
    if (t->kind == T_STR) {
        next(p);
        Expr *e = new_expr(E_STR, t->line);
        e->text = t->text;
        return e;
    }
    if (t->kind == T_IDENT) {
        if (strcmp(t->text, "true") == 0 || strcmp(t->text, "false") == 0) {
            next(p);
            Expr *e = new_expr(E_BOOL, t->line);
            e->boolean = strcmp(t->text, "true") == 0;
            return e;
        }
        char *name = t->text;
        next(p);
        if (eat_sym(p, "(")) {
            Expr *call = new_expr(E_CALL, t->line);
            call->text = name;
            int cap = 4;
            call->items = mem((size_t)cap * sizeof(Expr *));
            if (!at_sym(p, ")")) {
                for (;;) {
                    if (call->n == cap) {
                        cap *= 2;
                        Expr **grown = mem((size_t)cap * sizeof(Expr *));
                        memcpy(grown, call->items, (size_t)call->n * sizeof(Expr *));
                        call->items = grown;
                    }
                    Expr *arg = parse_expr(p);
                    if (!arg) return NULL;
                    call->items[call->n++] = arg;
                    if (!eat_sym(p, ",")) break;
                }
            }
            if (!eat_sym(p, ")")) {
                fail(peek(p)->line, "函数调用缺少 ')'");
                return NULL;
            }
            return call;
        }
        if (strcmp(name, "mean") == 0 || strcmp(name, "stddev") == 0 ||
            strcmp(name, "min") == 0 || strcmp(name, "max") == 0 ||
            strcmp(name, "count") == 0) {
            Expr *e = new_expr(E_STAT, t->line);
            if (strcmp(name, "mean") == 0) e->stat = ST_MEAN;
            else if (strcmp(name, "stddev") == 0) e->stat = ST_STDDEV;
            else if (strcmp(name, "min") == 0) e->stat = ST_MIN;
            else if (strcmp(name, "max") == 0) e->stat = ST_MAX;
            else e->stat = ST_COUNT;
            return e;
        }
        Expr *e = new_expr(E_VAR, t->line);
        e->text = name;
        return e;
    }
    if (eat_sym(p, "(")) {
        Expr *e = parse_expr(p);
        if (!e) return NULL;
        if (!eat_sym(p, ")")) {
            fail(peek(p)->line, "缺少 ')'");
            return NULL;
        }
        return e;
    }
    if (eat_sym(p, "[")) {
        Expr *e = new_expr(E_LIST, t->line);
        int cap = 4;
        e->items = mem((size_t)cap * sizeof(Expr *));
        if (!at_sym(p, "]")) {
            for (;;) {
                if (e->n == cap) {
                    cap *= 2;
                    Expr **grown = mem((size_t)cap * sizeof(Expr *));
                    memcpy(grown, e->items, (size_t)e->n * sizeof(Expr *));
                    e->items = grown;
                }
                Expr *item = parse_expr(p);
                if (!item) return NULL;
                e->items[e->n++] = item;
                if (!eat_sym(p, ",")) break;
            }
        }
        if (!eat_sym(p, "]")) {
            fail(peek(p)->line, "缺少 ']'");
            return NULL;
        }
        return e;
    }
    fail(t->line, "这里需要一个表达式");
    return NULL;
}

static Expr *parse_power(Parser *p) {
    Expr *left = parse_primary(p);
    if (!left) return NULL;
    if (eat_sym(p, "^")) {
        Expr *right = parse_unary(p);
        if (!right) return NULL;
        Expr *e = new_expr(E_BINARY, left->line);
        e->op = OP_POW;
        e->a = left;
        e->b = right;
        return e;
    }
    return left;
}

static Expr *parse_unary(Parser *p) {
    if (eat_sym(p, "-")) {
        Expr *a = parse_unary(p);
        if (!a) return NULL;
        Expr *e = new_expr(E_UNARY, a->line);
        e->op = OP_NEG;
        e->a = a;
        return e;
    }
    if (eat_sym(p, "!")) {
        Expr *a = parse_unary(p);
        if (!a) return NULL;
        Expr *e = new_expr(E_UNARY, a->line);
        e->op = OP_NOT;
        e->a = a;
        return e;
    }
    return parse_power(p);
}

static Expr *binary(Parser *p, Expr *(*lower)(Parser *), const char **syms,
                    const Op *ops, int n) {
    Expr *left = lower(p);
    if (!left) return NULL;
    for (;;) {
        int found = -1;
        for (int i = 0; i < n; i++) {
            if (at_sym(p, syms[i])) {
                found = i;
                break;
            }
        }
        if (found < 0) return left;
        int line = peek(p)->line;
        next(p);
        Expr *right = lower(p);
        if (!right) return NULL;
        Expr *e = new_expr(E_BINARY, line);
        e->op = ops[found];
        e->a = left;
        e->b = right;
        left = e;
    }
}

static Expr *parse_mul(Parser *p) {
    const char *s[] = {"*", "/", "%"};
    const Op o[] = {OP_MUL, OP_DIV, OP_MOD};
    return binary(p, parse_unary, s, o, 3);
}

static Expr *parse_add(Parser *p) {
    const char *s[] = {"+", "-"};
    const Op o[] = {OP_ADD, OP_SUB};
    return binary(p, parse_mul, s, o, 2);
}

static Expr *parse_cmp(Parser *p) {
    const char *s[] = {"<", "<=", ">", ">="};
    const Op o[] = {OP_LT, OP_LE, OP_GT, OP_GE};
    return binary(p, parse_add, s, o, 4);
}

static Expr *parse_eq(Parser *p) {
    const char *s[] = {"==", "!="};
    const Op o[] = {OP_EQ, OP_NE};
    return binary(p, parse_cmp, s, o, 2);
}

static Expr *parse_and(Parser *p) {
    const char *s[] = {"&&"};
    const Op o[] = {OP_AND};
    return binary(p, parse_eq, s, o, 1);
}

static Expr *parse_or(Parser *p) {
    const char *s[] = {"||"};
    const Op o[] = {OP_OR};
    return binary(p, parse_and, s, o, 1);
}

static Expr *parse_expr(Parser *p) { return parse_or(p); }

static int stat_name(const char *s, Stat *out) {
    if (strcmp(s, "mean") == 0) { *out = ST_MEAN; return 1; }
    if (strcmp(s, "stddev") == 0) { *out = ST_STDDEV; return 1; }
    if (strcmp(s, "min") == 0) { *out = ST_MIN; return 1; }
    if (strcmp(s, "max") == 0) { *out = ST_MAX; return 1; }
    if (strcmp(s, "count") == 0) { *out = ST_COUNT; return 1; }
    return 0;
}

static int parse_block(Parser *p, Stmt ***out, int *n) {
    if (!eat_sym(p, "{")) {
        fail(peek(p)->line, "这里需要 '{'");
        return 0;
    }
    return parse_stmts(p, 1, out, n);
}

static int parse_stmt(Parser *p, Stmt **out) {
    Token *t = peek(p);
    int line = t->line;
    if (t->kind != T_IDENT) {
        fail(line, "这里需要一条语句");
        return 0;
    }
    if (strcmp(t->text, "seed") == 0) {
        next(p);
        Stmt *s = new_stmt(S_SEED, line);
        s->expr = parse_expr(p);
        if (!s->expr) return 0;
        *out = s;
        return 1;
    }
    if (strcmp(t->text, "sample") == 0) {
        if (p->in_sample) {
            fail(line, "sample 不能嵌套");
            return 0;
        }
        next(p);
        Stmt *s = new_stmt(S_SAMPLE, line);
        s->expr = parse_expr(p);
        if (!s->expr) return 0;
        int outer = p->in_sample;
        p->in_sample = 1;
        int ok = parse_block(p, &s->body, &s->nbody);
        p->in_sample = outer;
        if (!ok) return 0;
        *out = s;
        return 1;
    }
    if (strcmp(t->text, "tally") == 0) {
        if (!p->in_sample) {
            fail(line, "tally 只能出现在 sample 块内");
            return 0;
        }
        next(p);
        Stmt *s = new_stmt(S_TALLY, line);
        s->expr = parse_expr(p);
        if (!s->expr) return 0;
        *out = s;
        return 1;
    }
    if (strcmp(t->text, "show") == 0) {
        if (p->in_sample) {
            fail(line, "show 不能出现在 sample 块内");
            return 0;
        }
        next(p);
        Stmt *s = new_stmt(S_SHOW, line);
        Token *name = peek(p);
        if (name->kind != T_IDENT) {
            fail(name->line, "show 后面需要统计名");
            return 0;
        }
        if (strcmp(name->text, "histogram") == 0) {
            next(p);
            if (!eat_sym(p, "(")) {
                fail(name->line, "histogram 缺少 '('");
                return 0;
            }
            s->expr = parse_expr(p);
            if (!s->expr) return 0;
            if (!eat_sym(p, ")")) {
                fail(name->line, "histogram 缺少 ')'");
                return 0;
            }
        } else if (!stat_name(name->text, &s->stat)) {
            fail(name->line, "未知统计量 '%s'", name->text);
            return 0;
        } else {
            next(p);
        }
        *out = s;
        return 1;
    }
    if (strcmp(t->text, "let") == 0) {
        next(p);
        Token *name = peek(p);
        if (name->kind != T_IDENT) {
            fail(name->line, "let 后面需要变量名");
            return 0;
        }
        next(p);
        if (!eat_sym(p, "=")) {
            fail(name->line, "let 缺少 '='");
            return 0;
        }
        Stmt *s = new_stmt(S_LET, line);
        s->name = name->text;
        s->expr = parse_expr(p);
        if (!s->expr) return 0;
        *out = s;
        return 1;
    }
    if (strcmp(t->text, "if") == 0) {
        next(p);
        Stmt *s = new_stmt(S_IF, line);
        s->expr = parse_expr(p);
        if (!s->expr) return 0;
        if (!parse_block(p, &s->body, &s->nbody)) return 0;
        skip_sep(p);
        if (at_word(p, "else")) {
            next(p);
            if (at_word(p, "if")) {
                Stmt *nested = NULL;
                if (!parse_stmt(p, &nested)) return 0;
                s->otherwise = mem(sizeof(Stmt *));
                s->otherwise[0] = nested;
                s->notherwise = 1;
            } else if (!parse_block(p, &s->otherwise, &s->notherwise)) {
                return 0;
            }
        }
        *out = s;
        return 1;
    }
    if (strcmp(t->text, "repeat") == 0) {
        next(p);
        Stmt *s = new_stmt(S_REPEAT, line);
        s->expr = parse_expr(p);
        if (!s->expr) return 0;
        if (!parse_block(p, &s->body, &s->nbody)) return 0;
        *out = s;
        return 1;
    }

    /* 赋值：ident = expr */
    char *name = t->text;
    next(p);
    if (!eat_sym(p, "=")) {
        fail(line, "未知语句 '%s'", name);
        return 0;
    }
    Stmt *s = new_stmt(S_ASSIGN, line);
    s->name = name;
    s->expr = parse_expr(p);
    if (!s->expr) return 0;
    *out = s;
    return 1;
}

static int parse_stmts(Parser *p, int in_block, Stmt ***out, int *n) {
    int cap = 8;
    *out = mem((size_t)cap * sizeof(Stmt *));
    *n = 0;
    for (;;) {
        skip_sep(p);
        if (peek(p)->kind == T_EOF) break;
        if (in_block && at_sym(p, "}")) break;
        if (*n == cap) {
            cap *= 2;
            Stmt **grown = mem((size_t)cap * sizeof(Stmt *));
            memcpy(grown, *out, (size_t)*n * sizeof(Stmt *));
            *out = grown;
        }
        Stmt *s = NULL;
        if (!parse_stmt(p, &s)) return 0;
        (*out)[(*n)++] = s;
        if (peek(p)->kind != T_NL && !at_sym(p, ";") && !at_sym(p, "}") &&
            peek(p)->kind != T_EOF) {
            fail(peek(p)->line, "语句之间需要换行或 ';'");
            return 0;
        }
    }
    if (in_block && !eat_sym(p, "}")) {
        fail(peek(p)->line, "块缺少 '}'");
        return 0;
    }
    return 1;
}

static Stmt **parse_program(const char *src, int *n) {
    Tokens toks = {0};
    if (!lex(src, &toks)) return NULL;
    Parser p = {toks.items, 0, 0};
    Stmt **program = NULL;
    if (!parse_stmts(&p, 0, &program, n)) return NULL;
    if (g_error[0]) return NULL;
    return program;
}

/* ===================================================================== */
/* 值                                                                    */
/* ===================================================================== */

typedef enum { V_NUM, V_BOOL, V_STR, V_LIST } VKind;

typedef struct Value Value;
struct Value {
    VKind kind;
    double num;
    int boolean;
    char *text;
    Value *items;
    int n;
};

static Value vnum(double n) { Value v = {V_NUM, n, 0, NULL, NULL, 0}; return v; }
static Value vbool(int b) { Value v = {V_BOOL, 0, b, NULL, NULL, 0}; return v; }
static Value vstr(const char *s) { Value v = {V_STR, 0, 0, dupstr(s, strlen(s)), NULL, 0}; return v; }

static Value copy_value(Value v) {
    if (v.kind == V_STR) return vstr(v.text);
    if (v.kind == V_LIST) {
        Value out = {V_LIST, 0, 0, NULL, mem((size_t)v.n * sizeof(Value)), v.n};
        for (int i = 0; i < v.n; i++) out.items[i] = copy_value(v.items[i]);
        return out;
    }
    return v;
}

static int truthy_ok(Value v) {
    if (v.kind != V_BOOL) {
        fail(g_line, "条件必须是布尔值");
        return -1;
    }
    return v.boolean;
}

static int as_num(Value v, double *out) {
    if (v.kind != V_NUM) {
        fail(g_line, "这里需要数字");
        return 0;
    }
    *out = v.num;
    return 1;
}

static void print_number(double x) {
    if (x == 0) {
        fputs("0", stdout);
        return;
    }
    printf("%.6g", x);
}

static void print_value(Value v) {
    switch (v.kind) {
    case V_NUM: print_number(v.num); break;
    case V_BOOL: fputs(v.boolean ? "true" : "false", stdout); break;
    case V_STR: fputs(v.text, stdout); break;
    case V_LIST:
        putchar('[');
        for (int i = 0; i < v.n; i++) {
            if (i) fputs(", ", stdout);
            print_value(v.items[i]);
        }
        putchar(']');
        break;
    }
}

static int value_equal(Value a, Value b) {
    if (a.kind != b.kind) return 0;
    switch (a.kind) {
    case V_NUM: return a.num == b.num;
    case V_BOOL: return a.boolean == b.boolean;
    case V_STR: return strcmp(a.text, b.text) == 0;
    case V_LIST:
        if (a.n != b.n) return 0;
        for (int i = 0; i < a.n; i++) {
            if (!value_equal(a.items[i], b.items[i])) return 0;
        }
        return 1;
    }
    return 0;
}

/* ===================================================================== */
/* 随机数与状态                                                          */
/* ===================================================================== */

typedef struct {
    uint64_t state;
    double spare;
    int has_spare;
} Rng;

static void rng_seed(Rng *r, uint64_t seed) {
    r->state = seed;
    r->has_spare = 0;
}

static uint64_t rng_next(Rng *r) {
    uint64_t z = (r->state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

static double rng_unit(Rng *r) {
    return (double)(rng_next(r) >> 11) * (1.0 / 9007199254740992.0);
}

static double rng_bernoulli(Rng *r, double p) {
    return rng_unit(r) < p ? 1.0 : 0.0;
}

static double rng_uniform(Rng *r, double lo, double hi) {
    return lo + (hi - lo) * rng_unit(r);
}

static double rng_normal(Rng *r, double mu, double sigma) {
    if (r->has_spare) {
        r->has_spare = 0;
        return mu + sigma * r->spare;
    }
    double u1, u2, radius;
    do {
        u1 = rng_unit(r);
    } while (u1 <= 0.0);
    u2 = rng_unit(r);
    radius = sqrt(-2.0 * log(u1));
    r->spare = radius * cos(2.0 * M_PI * u2);
    r->has_spare = 1;
    return mu + sigma * radius * sin(2.0 * M_PI * u2);
}

static double rng_exponential(Rng *r, double lambda) {
    double u;
    do {
        u = rng_unit(r);
    } while (u >= 1.0);
    return -log(1.0 - u) / lambda;
}

typedef struct {
    char *name;
    Value value;
} Var;

typedef struct {
    Var *vars;
    int nvars;
    int vcap;
    Value *tally;
    int ntally;
    int tcap;
    Rng rng;
    int in_sample;
} State;

static Var *var_find(State *st, const char *name) {
    for (int i = 0; i < st->nvars; i++) {
        if (strcmp(st->vars[i].name, name) == 0) return &st->vars[i];
    }
    return NULL;
}

static void var_set(State *st, const char *name, Value v) {
    Var *found = var_find(st, name);
    if (found) {
        found->value = v;
        return;
    }
    if (st->nvars == st->vcap) {
        st->vcap = st->vcap ? st->vcap * 2 : 16;
        st->vars = realloc(st->vars, (size_t)st->vcap * sizeof(Var));
        if (!st->vars) exit(1);
    }
    st->vars[st->nvars].name = dupstr(name, strlen(name));
    st->vars[st->nvars].value = v;
    st->nvars++;
}

static void tally_push(State *st, Value v) {
    if (st->ntally == st->tcap) {
        st->tcap = st->tcap ? st->tcap * 2 : 1024;
        st->tally = realloc(st->tally, (size_t)st->tcap * sizeof(Value));
        if (!st->tally) exit(1);
    }
    st->tally[st->ntally++] = copy_value(v);
}

/* ===================================================================== */
/* 求值                                                                  */
/* ===================================================================== */

static Value eval_expr(State *st, Expr *e);
static int exec_stmts(State *st, Stmt **body, int n);

static int stat_values(State *st, Stat stat, Value *out) {
    if (st->ntally == 0) {
        fail(g_line, "tally 为空，无法计算统计量");
        return 0;
    }
    if (stat == ST_COUNT) {
        *out = vnum((double)st->ntally);
        return 1;
    }
    double sum = 0, lo = 0, hi = 0;
    for (int i = 0; i < st->ntally; i++) {
        if (st->tally[i].kind != V_NUM) {
            fail(g_line, "统计量需要数字");
            return 0;
        }
        double x = st->tally[i].num;
        if (!isfinite(x)) {
            fail(g_line, "统计量遇到非有限值");
            return 0;
        }
        if (i == 0) {
            lo = hi = x;
        } else {
            if (x < lo) lo = x;
            if (x > hi) hi = x;
        }
        sum += x;
    }
    if (stat == ST_MEAN) {
        *out = vnum(sum / st->ntally);
        return 1;
    }
    if (stat == ST_MIN) {
        *out = vnum(lo);
        return 1;
    }
    if (stat == ST_MAX) {
        *out = vnum(hi);
        return 1;
    }
    double mean = sum / st->ntally;
    double sq = 0;
    for (int i = 0; i < st->ntally; i++) {
        double d = st->tally[i].num - mean;
        sq += d * d;
    }
    *out = vnum(sqrt(sq / st->ntally));
    return 1;
}

static Value call_builtin(State *st, Expr *call) {
    Value none = vnum(0);
    const char *name = call->text;
    int n = call->n;
    Value *args = mem((size_t)n * sizeof(Value));
    for (int i = 0; i < n; i++) {
        args[i] = eval_expr(st, call->items[i]);
        if (g_error[0]) return none;
    }

    if (strcmp(name, "bernoulli") == 0) {
        if (n != 1) { fail(call->line, "bernoulli(p) 需要一个参数"); return none; }
        double p;
        if (!as_num(args[0], &p)) return none;
        if (!(p >= 0 && p <= 1)) { fail(call->line, "bernoulli(p) 要求 0 <= p <= 1"); return none; }
        return vnum(rng_bernoulli(&st->rng, p));
    }
    if (strcmp(name, "uniform") == 0) {
        if (n != 2) { fail(call->line, "uniform(lo, hi) 需要两个参数"); return none; }
        double lo, hi;
        if (!as_num(args[0], &lo) || !as_num(args[1], &hi)) return none;
        if (!(lo <= hi)) { fail(call->line, "uniform(lo, hi) 要求 lo <= hi"); return none; }
        return vnum(rng_uniform(&st->rng, lo, hi));
    }
    if (strcmp(name, "normal") == 0) {
        if (n != 2) { fail(call->line, "normal(mu, sigma) 需要两个参数"); return none; }
        double mu, sigma;
        if (!as_num(args[0], &mu) || !as_num(args[1], &sigma)) return none;
        if (!(sigma > 0)) { fail(call->line, "normal(mu, sigma) 要求 sigma > 0"); return none; }
        return vnum(rng_normal(&st->rng, mu, sigma));
    }
    if (strcmp(name, "exponential") == 0) {
        if (n != 1) { fail(call->line, "exponential(lambda) 需要一个参数"); return none; }
        double lambda;
        if (!as_num(args[0], &lambda)) return none;
        if (!(lambda > 0)) { fail(call->line, "exponential(lambda) 要求 lambda > 0"); return none; }
        return vnum(rng_exponential(&st->rng, lambda));
    }
    if (strcmp(name, "choice") == 0) {
        if (n != 1 || args[0].kind != V_LIST || args[0].n == 0) {
            fail(call->line, "choice(list) 需要一个非空列表");
            return none;
        }
        int idx = (int)(rng_unit(&st->rng) * args[0].n);
        if (idx >= args[0].n) idx = args[0].n - 1;
        return copy_value(args[0].items[idx]);
    }
    /* 列表统计：mean(xs)、stddev(xs) 等 */
    Stat stat;
    if (n == 1 && stat_name(name, &stat) && args[0].kind == V_LIST) {
        State temp = *st;
        temp.tally = args[0].items;
        temp.ntally = args[0].n;
        Value out;
        if (!stat_values(&temp, stat, &out)) return none;
        return out;
    }
    fail(call->line, "未知函数 '%s'", name);
    return none;
}

static Value eval_expr(State *st, Expr *e) {
    Value none = vnum(0);
    if (!e || g_error[0]) return none;
    g_line = e->line;
    switch (e->kind) {
    case E_NUM: return vnum(e->num);
    case E_STR: return vstr(e->text);
    case E_BOOL: return vbool(e->boolean);
    case E_VAR: {
        Var *v = var_find(st, e->text);
        if (!v) {
            fail(e->line, "未定义的变量 '%s'", e->text);
            return none;
        }
        return copy_value(v->value);
    }
    case E_LIST: {
        Value v = {V_LIST, 0, 0, NULL, mem((size_t)e->n * sizeof(Value)), e->n};
        for (int i = 0; i < e->n; i++) {
            v.items[i] = eval_expr(st, e->items[i]);
            if (g_error[0]) return none;
        }
        return v;
    }
    case E_STAT: {
        Value out;
        if (!stat_values(st, e->stat, &out)) return none;
        return out;
    }
    case E_CALL: return call_builtin(st, e);
    case E_UNARY: {
        Value a = eval_expr(st, e->a);
        if (g_error[0]) return none;
        if (e->op == OP_NOT) {
            int b = truthy_ok(a);
            if (b < 0) return none;
            return vbool(!b);
        }
        double x;
        if (!as_num(a, &x)) return none;
        return vnum(-x);
    }
    case E_BINARY: {
        Value a = eval_expr(st, e->a);
        if (g_error[0]) return none;
        Value b = eval_expr(st, e->b);
        if (g_error[0]) return none;
        switch (e->op) {
        case OP_ADD:
            if (a.kind == V_NUM && b.kind == V_NUM) {
                double x = a.num + b.num;
                if (!isfinite(x)) { fail(e->line, "结果不是有限数"); return none; }
                return vnum(x);
            }
            if (a.kind == V_STR && b.kind == V_STR) {
                size_t n = strlen(a.text) + strlen(b.text);
                char *s = mem(n + 1);
                strcpy(s, a.text);
                strcat(s, b.text);
                Value v = {V_STR, 0, 0, s, NULL, 0};
                return v;
            }
            fail(e->line, "加法需要两个数字或两个字符串");
            return none;
        case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD: case OP_POW: {
            double x, y;
            if (!as_num(a, &x) || !as_num(b, &y)) return none;
            double r;
            if (e->op == OP_SUB) r = x - y;
            else if (e->op == OP_MUL) r = x * y;
            else if (e->op == OP_DIV) {
                if (y == 0) { fail(e->line, "除以零"); return none; }
                r = x / y;
            } else if (e->op == OP_MOD) {
                if (y == 0) { fail(e->line, "对零取余"); return none; }
                r = fmod(x, y);
            } else r = pow(x, y);
            if (!isfinite(r)) { fail(e->line, "结果不是有限数"); return none; }
            return vnum(r);
        }
        case OP_EQ: return vbool(value_equal(a, b));
        case OP_NE: return vbool(!value_equal(a, b));
        case OP_LT: case OP_LE: case OP_GT: case OP_GE: {
            int cmp;
            if (a.kind == V_NUM && b.kind == V_NUM) {
                cmp = a.num < b.num ? -1 : a.num > b.num ? 1 : 0;
            } else if (a.kind == V_STR && b.kind == V_STR) {
                cmp = strcmp(a.text, b.text);
            } else {
                fail(e->line, "比较需要两个数字或两个字符串");
                return none;
            }
            if (e->op == OP_LT) return vbool(cmp < 0);
            if (e->op == OP_LE) return vbool(cmp <= 0);
            if (e->op == OP_GT) return vbool(cmp > 0);
            return vbool(cmp >= 0);
        }
        case OP_AND: case OP_OR: {
            int x = truthy_ok(a);
            int y = truthy_ok(b);
            if (x < 0 || y < 0) return none;
            return vbool(e->op == OP_AND ? (x && y) : (x || y));
        }
        default: return none;
        }
    }
    }
    return none;
}

static int count_value(State *st, Expr *e, long *out) {
    Value v = eval_expr(st, e);
    if (g_error[0]) return 0;
    double x;
    if (!as_num(v, &x)) return 0;
    if (x < 0 || x > (double)MAX_COUNT || x != floor(x)) {
        fail(e->line, "次数需要 0..1000000 的整数");
        return 0;
    }
    *out = (long)x;
    return 1;
}

static void show_histogram(State *st, int bins, int line) {
    if (st->ntally == 0) {
        fail(line, "tally 为空，无法画直方图");
        return;
    }
    if (bins < 1 || bins > MAX_BINS) {
        fail(line, "分箱数需要 1..256");
        return;
    }
    double lo = 0, hi = 0;
    for (int i = 0; i < st->ntally; i++) {
        if (st->tally[i].kind != V_NUM) {
            fail(line, "直方图需要数字");
            return;
        }
        double x = st->tally[i].num;
        if (i == 0) lo = hi = x;
        else {
            if (x < lo) lo = x;
            if (x > hi) hi = x;
        }
    }
    if (lo == hi) {
        double pad = fabs(lo) * 0.01;
        if (pad < 0.5) pad = 0.5;
        lo -= pad;
        hi += pad;
    }
    double width = (hi - lo) / bins;
    if (!(width > 0) || !isfinite(width)) {
        fail(line, "无法分箱");
        return;
    }
    long *counts = mem((size_t)bins * sizeof(long));
    for (int i = 0; i < st->ntally; i++) {
        int idx = (int)floor((st->tally[i].num - lo) / width);
        if (idx < 0) idx = 0;
        if (idx >= bins) idx = bins - 1;
        counts[idx]++;
    }
    for (int i = 0; i < bins; i++) {
        print_number(lo + width * i);
        fputs("..", stdout);
        print_number(lo + width * (i + 1));
        putchar(' ');
        printf("%ld\n", counts[i]);
    }
}

static int exec_stmt(State *st, Stmt *s) {
    if (g_error[0]) return 0;
    g_line = s->line;
    switch (s->kind) {
    case S_SEED: {
        Value v = eval_expr(st, s->expr);
        if (g_error[0]) return 0;
        double x;
        if (!as_num(v, &x)) return 0;
        if (x < 0 || x > 9007199254740992.0 || x != floor(x)) {
            fail(s->line, "种子需要 0..2^53 的整数");
            return 0;
        }
        rng_seed(&st->rng, (uint64_t)x);
        return 1;
    }
    case S_SAMPLE: {
        long n;
        if (!count_value(st, s->expr, &n)) return 0;
        int old = st->in_sample;
        st->in_sample = 1;
        for (long i = 0; i < n; i++) {
            if (!exec_stmts(st, s->body, s->nbody)) {
                st->in_sample = old;
                return 0;
            }
        }
        st->in_sample = old;
        return 1;
    }
    case S_TALLY: {
        Value v = eval_expr(st, s->expr);
        if (g_error[0]) return 0;
        tally_push(st, v);
        return 1;
    }
    case S_SHOW: {
        if (s->expr) {
            long bins;
            if (!count_value(st, s->expr, &bins)) return 0;
            show_histogram(st, (int)bins, s->line);
            return !g_error[0];
        }
        Value v;
        if (!stat_values(st, s->stat, &v)) return 0;
        const char *name = "mean";
        if (s->stat == ST_STDDEV) name = "stddev";
        else if (s->stat == ST_MIN) name = "min";
        else if (s->stat == ST_MAX) name = "max";
        else if (s->stat == ST_COUNT) name = "count";
        printf("%s = ", name);
        print_value(v);
        putchar('\n');
        return 1;
    }
    case S_LET: case S_ASSIGN: {
        if (s->kind == S_ASSIGN && !var_find(st, s->name)) {
            fail(s->line, "未定义的变量 '%s'", s->name);
            return 0;
        }
        Value v = eval_expr(st, s->expr);
        if (g_error[0]) return 0;
        var_set(st, s->name, v);
        return 1;
    }
    case S_IF: {
        Value c = eval_expr(st, s->expr);
        if (g_error[0]) return 0;
        int b = truthy_ok(c);
        if (b < 0) return 0;
        if (b) return exec_stmts(st, s->body, s->nbody);
        return exec_stmts(st, s->otherwise, s->notherwise);
    }
    case S_REPEAT: {
        long n;
        if (!count_value(st, s->expr, &n)) return 0;
        for (long i = 0; i < n; i++) {
            if (!exec_stmts(st, s->body, s->nbody)) return 0;
        }
        return 1;
    }
    }
    return 0;
}

static int exec_stmts(State *st, Stmt **body, int n) {
    for (int i = 0; i < n; i++) {
        if (!exec_stmt(st, body[i])) return 0;
    }
    return 1;
}

/* ===================================================================== */
/* 命令行                                                                */
/* ===================================================================== */

static char *read_all(FILE *f) {
    size_t cap = 4096, len = 0;
    char *buf = mem(cap);
    int c;
    while ((c = fgetc(f)) != EOF) {
        if (len + 1 >= cap) {
            cap *= 2;
            buf = realloc(buf, cap);
            if (!buf) exit(1);
        }
        buf[len++] = (char)c;
    }
    buf[len] = '\0';
    return buf;
}

static int run_source(const char *src) {
    int n = 0;
    Stmt **program = parse_program(src, &n);
    if (!program) {
        if (g_error[0]) fprintf(stderr, "Aether error [line %d]: %s\n", g_line, g_error);
        return 1;
    }
    State st;
    memset(&st, 0, sizeof(st));
    rng_seed(&st.rng, 1);
    int ok = exec_stmts(&st, program, n);
    if (!ok) {
        fprintf(stderr, "Aether error [line %d]: %s\n", g_line,
                g_error[0] ? g_error : "运行失败");
        return 1;
    }
    return 0;
}

static void usage(void) {
    printf("Aether 精简版 %s（教学实现）\n", MINI_VERSION);
    puts("用法:");
    puts("  aether-mini run <文件.aet>   执行文件");
    puts("  aether-mini eval '<源码>'    执行一段源码");
    puts("  aether-mini -                从标准输入读取");
}

int main(int argc, char **argv) {
    if (argc < 2) {
        usage();
        return 2;
    }
    if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
        usage();
        return 0;
    }
    if (strcmp(argv[1], "--version") == 0) {
        printf("Aether 精简版 %s\n", MINI_VERSION);
        return 0;
    }
    if (strcmp(argv[1], "run") == 0) {
        if (argc < 3) {
            fputs("aether-mini: run 需要文件路径\n", stderr);
            return 2;
        }
        FILE *f = fopen(argv[2], "rb");
        if (!f) {
            fprintf(stderr, "aether-mini: 打不开 %s\n", argv[2]);
            return 1;
        }
        char *src = read_all(f);
        fclose(f);
        int rc = run_source(src);
        free(src);
        return rc;
    }
    if (strcmp(argv[1], "eval") == 0) {
        if (argc < 3) {
            fputs("aether-mini: eval 需要源码\n", stderr);
            return 2;
        }
        return run_source(argv[2]);
    }
    if (strcmp(argv[1], "-") == 0) {
        char *src = read_all(stdin);
        int rc = run_source(src);
        free(src);
        return rc;
    }
    usage();
    return 2;
}
