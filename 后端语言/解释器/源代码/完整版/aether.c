/*
 * Aether — a probabilistic sampling language.
 *
 * Single-file C11 implementation: lexer, recursive-descent parser, deterministic
 * statistical evaluator, command-line interface and an interactive REPL.
 *
 * Dependencies: the C standard library and libm only.  There are no host files,
 * no host scripts, no embedded browser assets and no third-party packages.
 *
 * Build:
 *     cc -std=c11 -O2 -Wall -Wextra -o aether aether.c -lm
 *
 * Run:
 *     ./aether                  interactive REPL (also works when double-clicked)
 *     ./aether run file.aet
 *     ./aether eval 'sample 5 { tally 1 }'
 */

#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#define AETHER_VERSION "2.0"
#define MAX_ITERATIONS 1000000u
#define MAX_BINS 256u
#define ERROR_MSG_MAX 512

/* ========================================================================== */
/* Utilities                                                                  */
/* ========================================================================== */

static void die_oom(void) {
    fputs("Aether error [line 1]: out of memory\n", stderr);
    exit(1);
}

static void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) die_oom();
    return p;
}

static void *xrealloc(void *p, size_t n) {
    void *q = realloc(p, n ? n : 1);
    if (!q) die_oom();
    return q;
}

static char *xstrdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = xmalloc(n);
    memcpy(p, s, n);
    return p;
}

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} StrBuf;

static void sb_init(StrBuf *sb) {
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

static void sb_reserve(StrBuf *sb, size_t extra) {
    if (extra > SIZE_MAX - sb->len - 1) die_oom();
    size_t need = sb->len + extra + 1;
    if (need <= sb->cap) return;
    size_t cap = sb->cap ? sb->cap : 64;
    while (cap < need) {
        if (cap > SIZE_MAX / 2) {
            cap = need;
            break;
        }
        cap *= 2;
    }
    sb->data = xrealloc(sb->data, cap);
    sb->cap = cap;
}

static void sb_putc(StrBuf *sb, char c) {
    sb_reserve(sb, 1);
    sb->data[sb->len++] = c;
    sb->data[sb->len] = '\0';
}

static void sb_appendn(StrBuf *sb, const char *s, size_t n) {
    sb_reserve(sb, n);
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
}

static void sb_append(StrBuf *sb, const char *s) {
    sb_appendn(sb, s, strlen(s));
}

static void sb_appendf(StrBuf *sb, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list copy;
    va_copy(copy, ap);
    int n = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (n < 0) {
        va_end(ap);
        return;
    }
    sb_reserve(sb, (size_t)n);
    vsnprintf(sb->data + sb->len, (size_t)n + 1, fmt, ap);
    va_end(ap);
    sb->len += (size_t)n;
}

#ifndef AETHER_LIB
static void sb_clear(StrBuf *sb) {
    sb->len = 0;
    if (sb->data) sb->data[0] = '\0';
}
#endif

static void sb_free(StrBuf *sb) {
    free(sb->data);
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

/* -------------------------------------------------------------------------- */
/* Arena: parse trees and lexer strings are released in one operation.        */
/* -------------------------------------------------------------------------- */

typedef struct ArenaBlock {
    struct ArenaBlock *next;
    size_t used;
    size_t cap;
    unsigned char data[];
} ArenaBlock;

typedef struct {
    ArenaBlock *head;
} Arena;

static void arena_init(Arena *a) { a->head = NULL; }

static void *arena_alloc(Arena *a, size_t n) {
    n = (n + 15u) & ~(size_t)15u;
    if (n == 0) n = 16;
    ArenaBlock *b = a->head;
    if (!b || b->used + n > b->cap) {
        size_t cap = n > 16384u ? n : 16384u;
        b = xmalloc(sizeof(ArenaBlock) + cap);
        b->next = a->head;
        b->used = 0;
        b->cap = cap;
        a->head = b;
    }
    void *p = b->data + b->used;
    b->used += n;
    return p;
}

static char *arena_strndup(Arena *a, const char *s, size_t n) {
    char *p = arena_alloc(a, n + 1);
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

static char *arena_strdup(Arena *a, const char *s) {
    return arena_strndup(a, s, strlen(s));
}

static void arena_free(Arena *a) {
    ArenaBlock *b = a->head;
    while (b) {
        ArenaBlock *next = b->next;
        free(b);
        b = next;
    }
    a->head = NULL;
}

static void *arena_vec_grow(Arena *a, const void *old, size_t old_n,
                            size_t new_n, size_t elem) {
    void *p = arena_alloc(a, new_n * elem);
    if (old && old_n) memcpy(p, old, old_n * elem);
    return p;
}

/* -------------------------------------------------------------------------- */
/* Errors                                                                     */
/* -------------------------------------------------------------------------- */

typedef struct {
    int line;
    char msg[ERROR_MSG_MAX];
} AError;

static void aerr_set(AError *err, int line, const char *fmt, ...) {
    err->line = line;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err->msg, sizeof(err->msg), fmt, ap);
    va_end(ap);
}

#ifndef AETHER_LIB
static void print_error(const AError *err) {
    fprintf(stderr, "Aether error [line %d]: %s\n", err->line, err->msg);
}
#endif

/* ========================================================================== */
/* Values                                                                     */
/* ========================================================================== */

typedef enum {
    V_NUM,
    V_STR,
    V_BOOL,
    V_LIST
} ValueKind;

typedef struct Value Value;

struct Value {
    ValueKind kind;
    union {
        double num;
        char *str;
        int boolean;
        struct {
            Value *items;
            size_t len;
        } list;
    } as;
};

static const char *value_type_name(const Value *v) {
    switch (v->kind) {
    case V_NUM: return "number";
    case V_STR: return "string";
    case V_BOOL: return "boolean";
    case V_LIST: return "list";
    }
    return "value";
}

static Value value_num(double n) {
    Value v;
    v.kind = V_NUM;
    v.as.num = n;
    return v;
}

static Value value_bool(int b) {
    Value v;
    v.kind = V_BOOL;
    v.as.boolean = b ? 1 : 0;
    return v;
}

static Value value_string(const char *s) {
    Value v;
    v.kind = V_STR;
    v.as.str = xstrdup(s);
    return v;
}

static Value value_list(Value *items, size_t len) {
    Value v;
    v.kind = V_LIST;
    v.as.list.items = items;
    v.as.list.len = len;
    return v;
}

static void value_free(Value *v) {
    switch (v->kind) {
    case V_STR:
        free(v->as.str);
        break;
    case V_LIST:
        for (size_t i = 0; i < v->as.list.len; i++) value_free(&v->as.list.items[i]);
        free(v->as.list.items);
        break;
    default:
        break;
    }
    v->kind = V_NUM;
    v->as.num = 0.0;
}

static void value_clone(Value *dst, const Value *src) {
    switch (src->kind) {
    case V_NUM:
        *dst = value_num(src->as.num);
        break;
    case V_STR:
        *dst = value_string(src->as.str);
        break;
    case V_BOOL:
        *dst = value_bool(src->as.boolean);
        break;
    case V_LIST: {
        size_t n = src->as.list.len;
        Value *items = n ? xmalloc(n * sizeof(Value)) : NULL;
        for (size_t i = 0; i < n; i++) value_clone(&items[i], &src->as.list.items[i]);
        *dst = value_list(items, n);
        break;
    }
    }
}

static bool value_equal(const Value *a, const Value *b) {
    if (a->kind != b->kind) return false;
    switch (a->kind) {
    case V_NUM:
        return a->as.num == b->as.num;
    case V_STR:
        return strcmp(a->as.str, b->as.str) == 0;
    case V_BOOL:
        return a->as.boolean == b->as.boolean;
    case V_LIST:
        if (a->as.list.len != b->as.list.len) return false;
        for (size_t i = 0; i < a->as.list.len; i++) {
            if (!value_equal(&a->as.list.items[i], &b->as.list.items[i])) return false;
        }
        return true;
    }
    return false;
}

/* Number formatting: six significant digits, scientific notation outside
 * [1e-4, 1e6), trailing zeros removed — the reference language format. */
static void fmt_num(double value, char *out, size_t cap) {
    if (value == 0.0) {
        snprintf(out, cap, "0");
        return;
    }
    if (!isfinite(value)) {
        if (isnan(value)) snprintf(out, cap, "nan");
        else snprintf(out, cap, value > 0.0 ? "inf" : "-inf");
        return;
    }

    double abs_value = fabs(value);
    int exp = (int)floor(log10(abs_value));

    if (exp >= 6 || exp <= -5) {
        char tmp[128];
        snprintf(tmp, sizeof(tmp), "%.5e", value);
        char *epos = strchr(tmp, 'e');
        if (!epos) {
            snprintf(out, cap, "%s", tmp);
            return;
        }
        int exponent = atoi(epos + 1);
        *epos = '\0';
        char *dot = strchr(tmp, '.');
        if (dot) {
            char *end = tmp + strlen(tmp);
            while (end > dot + 1 && end[-1] == '0') end--;
            if (end > dot && end[-1] == '.') end--;
            *end = '\0';
        }
        snprintf(out, cap, "%se%d", tmp, exponent);
        return;
    }

    int decimals = 5 - exp;
    if (decimals < 0) decimals = 0;
    char tmp[128];
    snprintf(tmp, sizeof(tmp), "%.*f", decimals, value);
    char *dot = strchr(tmp, '.');
    if (dot) {
        char *end = tmp + strlen(tmp);
        while (end > dot + 1 && end[-1] == '0') end--;
        if (end > dot && end[-1] == '.') end--;
        *end = '\0';
    }
    if (strcmp(tmp, "-0") == 0) snprintf(out, cap, "0");
    else snprintf(out, cap, "%s", tmp);
}

static void value_text(StrBuf *sb, const Value *v) {
    switch (v->kind) {
    case V_NUM: {
        char buf[128];
        fmt_num(v->as.num, buf, sizeof(buf));
        sb_append(sb, buf);
        break;
    }
    case V_STR:
        sb_append(sb, v->as.str);
        break;
    case V_BOOL:
        sb_append(sb, v->as.boolean ? "true" : "false");
        break;
    case V_LIST:
        sb_putc(sb, '[');
        for (size_t i = 0; i < v->as.list.len; i++) {
            if (i) sb_append(sb, ", ");
            value_text(sb, &v->as.list.items[i]);
        }
        sb_putc(sb, ']');
        break;
    }
}

/* ========================================================================== */
/* Lexer                                                                      */
/* ========================================================================== */

typedef enum {
    S_PLUS,
    S_MINUS,
    S_STAR,
    S_SLASH,
    S_PERCENT,
    S_CARET,
    S_BANG,
    S_LT,
    S_LE,
    S_GT,
    S_GE,
    S_EQ,
    S_EQEQ,
    S_NE,
    S_ANDAND,
    S_OROR,
    S_LPAREN,
    S_RPAREN,
    S_LBRACE,
    S_RBRACE,
    S_LBRACKET,
    S_RBRACKET,
    S_COMMA,
    S_SEMI
} Sym;

typedef enum {
    T_NUM,
    T_STR,
    T_IDENT,
    T_SYM,
    T_NEWLINE,
    T_EOF
} TokKind;

typedef struct {
    TokKind kind;
    int line;
    double num;
    char *text;
    Sym sym;
} Token;

static const char *sym_text(Sym sym) {
    switch (sym) {
    case S_PLUS: return "+";
    case S_MINUS: return "-";
    case S_STAR: return "*";
    case S_SLASH: return "/";
    case S_PERCENT: return "%";
    case S_CARET: return "^";
    case S_BANG: return "!";
    case S_LT: return "<";
    case S_LE: return "<=";
    case S_GT: return ">";
    case S_GE: return ">=";
    case S_EQ: return "=";
    case S_EQEQ: return "==";
    case S_NE: return "!=";
    case S_ANDAND: return "&&";
    case S_OROR: return "||";
    case S_LPAREN: return "(";
    case S_RPAREN: return ")";
    case S_LBRACE: return "{";
    case S_RBRACE: return "}";
    case S_LBRACKET: return "[";
    case S_RBRACKET: return "]";
    case S_COMMA: return ",";
    case S_SEMI: return ";";
    }
    return "?";
}

static bool ident_start(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c >= 0x80;
}

static bool ident_cont(unsigned char c) {
    return ident_start(c) || (c >= '0' && c <= '9');
}

typedef struct {
    Token *items;
    size_t len;
    size_t cap;
} TokenVec;

static void token_push(TokenVec *v, Token tok) {
    if (v->len == v->cap) {
        size_t cap = v->cap ? v->cap * 2 : 64;
        v->items = xrealloc(v->items, cap * sizeof(Token));
        v->cap = cap;
    }
    v->items[v->len++] = tok;
}

static bool lex(Arena *arena, const char *src, TokenVec *out, AError *err) {
    size_t n = strlen(src);
    size_t i = 0;
    int line = 1;

    while (i < n) {
        unsigned char c = (unsigned char)src[i];

        if (c == ' ' || c == '\t' || c == '\r') {
            i++;
            continue;
        }
        if (c == '\n') {
            Token tok = {T_NEWLINE, line, 0.0, NULL, S_PLUS};
            token_push(out, tok);
            line++;
            i++;
            continue;
        }
        if (c == '#') {
            while (i < n && src[i] != '\n') i++;
            continue;
        }
        if (c == '"') {
            int start_line = line;
            i++;
            size_t max = n - i + 1;
            char *buf = arena_alloc(arena, max);
            size_t blen = 0;
            bool closed = false;
            while (i < n) {
                char ch = src[i];
                if (ch == '\\') {
                    i++;
                    if (i >= n) break;
                    char esc = src[i];
                    if (esc == 'n') buf[blen++] = '\n';
                    else if (esc == 't') buf[blen++] = '\t';
                    else if (esc == '"') buf[blen++] = '"';
                    else if (esc == '\\') buf[blen++] = '\\';
                    else {
                        aerr_set(err, line, "unknown string escape '\\%c'", esc);
                        free(out->items);
                        out->items = NULL;
                        out->len = out->cap = 0;
                        return false;
                    }
                    i++;
                } else if (ch == '"') {
                    i++;
                    closed = true;
                    break;
                } else if (ch == '\n') {
                    aerr_set(err, start_line, "unterminated string literal");
                    free(out->items);
                    out->items = NULL;
                    out->len = out->cap = 0;
                    return false;
                } else {
                    buf[blen++] = ch;
                    i++;
                }
            }
            if (!closed) {
                aerr_set(err, start_line, "unterminated string literal");
                free(out->items);
                out->items = NULL;
                out->len = out->cap = 0;
                return false;
            }
            buf[blen] = '\0';
            Token tok = {T_STR, start_line, 0.0, buf, S_PLUS};
            token_push(out, tok);
            continue;
        }
        if (c >= '0' && c <= '9') {
            size_t start = i;
            while (i < n && src[i] >= '0' && src[i] <= '9') i++;
            if (i + 1 < n && src[i] == '.' && src[i + 1] >= '0' && src[i + 1] <= '9') {
                i++;
                while (i < n && src[i] >= '0' && src[i] <= '9') i++;
            }
            if (i < n && (src[i] == 'e' || src[i] == 'E')) {
                size_t save = i;
                i++;
                if (i < n && (src[i] == '+' || src[i] == '-')) i++;
                if (i < n && src[i] >= '0' && src[i] <= '9') {
                    while (i < n && src[i] >= '0' && src[i] <= '9') i++;
                } else {
                    i = save;
                }
            }
            size_t len = i - start;
            char *text = arena_strndup(arena, src + start, len);
            char *endp = NULL;
            errno = 0;
            double value = strtod(text, &endp);
            if (endp != text + len) {
                aerr_set(err, line, "invalid numeric literal '%s'", text);
                free(out->items);
                out->items = NULL;
                out->len = out->cap = 0;
                return false;
            }
            Token tok = {T_NUM, line, value, NULL, S_PLUS};
            token_push(out, tok);
            continue;
        }
        if (ident_start(c)) {
            size_t start = i;
            i++;
            while (i < n && ident_cont((unsigned char)src[i])) i++;
            char *text = arena_strndup(arena, src + start, i - start);
            Token tok = {T_IDENT, line, 0.0, text, S_PLUS};
            token_push(out, tok);
            continue;
        }

        Sym sym;
        size_t width = 1;
        bool matched = true;
        if (i + 1 < n && src[i] == '=' && src[i + 1] == '=') { sym = S_EQEQ; width = 2; }
        else if (i + 1 < n && src[i] == '!' && src[i + 1] == '=') { sym = S_NE; width = 2; }
        else if (i + 1 < n && src[i] == '<' && src[i + 1] == '=') { sym = S_LE; width = 2; }
        else if (i + 1 < n && src[i] == '>' && src[i + 1] == '=') { sym = S_GE; width = 2; }
        else if (i + 1 < n && src[i] == '&' && src[i + 1] == '&') { sym = S_ANDAND; width = 2; }
        else if (i + 1 < n && src[i] == '|' && src[i + 1] == '|') { sym = S_OROR; width = 2; }
        else {
            switch (c) {
            case '+': sym = S_PLUS; break;
            case '-': sym = S_MINUS; break;
            case '*': sym = S_STAR; break;
            case '/': sym = S_SLASH; break;
            case '%': sym = S_PERCENT; break;
            case '^': sym = S_CARET; break;
            case '!': sym = S_BANG; break;
            case '<': sym = S_LT; break;
            case '>': sym = S_GT; break;
            case '=': sym = S_EQ; break;
            case '(': sym = S_LPAREN; break;
            case ')': sym = S_RPAREN; break;
            case '{': sym = S_LBRACE; break;
            case '}': sym = S_RBRACE; break;
            case '[': sym = S_LBRACKET; break;
            case ']': sym = S_RBRACKET; break;
            case ',': sym = S_COMMA; break;
            case ';': sym = S_SEMI; break;
            default: matched = false; break;
            }
        }
        if (!matched) {
            aerr_set(err, line, "unexpected character '%c'", c);
            free(out->items);
            out->items = NULL;
            out->len = out->cap = 0;
            return false;
        }
        Token tok = {T_SYM, line, 0.0, NULL, sym};
        token_push(out, tok);
        i += width;
    }

    Token eof = {T_EOF, line, 0.0, NULL, S_PLUS};
    token_push(out, eof);
    return true;
}

/* ========================================================================== */
/* AST                                                                        */
/* ========================================================================== */

typedef enum {
    STAT_MEAN,
    STAT_STDDEV,
    STAT_MIN,
    STAT_MAX,
    STAT_COUNT
} Stat;

static const char *stat_name(Stat s) {
    switch (s) {
    case STAT_MEAN: return "mean";
    case STAT_STDDEV: return "stddev";
    case STAT_MIN: return "min";
    case STAT_MAX: return "max";
    case STAT_COUNT: return "count";
    }
    return "?";
}

static bool stat_from_name(const char *name, Stat *out) {
    if (strcmp(name, "mean") == 0) *out = STAT_MEAN;
    else if (strcmp(name, "stddev") == 0) *out = STAT_STDDEV;
    else if (strcmp(name, "min") == 0) *out = STAT_MIN;
    else if (strcmp(name, "max") == 0) *out = STAT_MAX;
    else if (strcmp(name, "count") == 0) *out = STAT_COUNT;
    else return false;
    return true;
}

typedef enum {
    UN_NEG,
    UN_NOT
} UnOp;

typedef enum {
    BIN_ADD,
    BIN_SUB,
    BIN_MUL,
    BIN_DIV,
    BIN_REM,
    BIN_POW,
    BIN_EQ,
    BIN_NE,
    BIN_LT,
    BIN_LE,
    BIN_GT,
    BIN_GE,
    BIN_AND,
    BIN_OR
} BinOp;

typedef enum {
    E_NUM,
    E_STR,
    E_BOOL,
    E_LIST,
    E_VAR,
    E_STAT,
    E_CALL,
    E_UNARY,
    E_BINARY
} ExprKind;

typedef struct Expr Expr;

struct Expr {
    ExprKind kind;
    int line;
    union {
        double num;
        char *str;
        int boolean;
        struct {
            Expr **items;
            size_t len;
        } list;
        char *var;
        Stat stat;
        struct {
            char *name;
            Expr **args;
            size_t nargs;
        } call;
        struct {
            UnOp op;
            Expr *operand;
        } unary;
        struct {
            BinOp op;
            Expr *lhs;
            Expr *rhs;
        } binary;
    } as;
};

typedef enum {
    S_SEED,
    S_SAMPLE,
    S_TALLY,
    S_SHOW_STAT,
    S_SHOW_HIST,
    S_LET,
    S_ASSIGN,
    S_IF,
    S_REPEAT
} StmtKind;

typedef struct Stmt Stmt;

struct Stmt {
    StmtKind kind;
    int line;
    union {
        Expr *seed_expr;
        struct {
            Expr *count;
            Stmt **body;
            size_t len;
        } sample;
        Expr *tally_expr;
        Stat show_stat;
        Expr *hist_bins;
        struct {
            char *name;
            Expr *expr;
        } let;
        struct {
            char *name;
            Expr *expr;
        } assign;
        struct {
            Expr *cond;
            Stmt **then_body;
            size_t nthen;
            Stmt **else_body;
            size_t nelse;
        } ifs;
        struct {
            Expr *count;
            Stmt **body;
            size_t len;
        } repeat;
    } as;
};

typedef struct {
    Expr **items;
    size_t len;
    size_t cap;
} ExprVec;

typedef struct {
    Stmt **items;
    size_t len;
    size_t cap;
} StmtVec;

static void exprvec_push(Arena *a, ExprVec *v, Expr *e) {
    if (v->len == v->cap) {
        size_t cap = v->cap ? v->cap * 2 : 4;
        v->items = arena_vec_grow(a, v->items, v->len, cap, sizeof(Expr *));
        v->cap = cap;
    }
    v->items[v->len++] = e;
}

static void stmtvec_push(Arena *a, StmtVec *v, Stmt *s) {
    if (v->len == v->cap) {
        size_t cap = v->cap ? v->cap * 2 : 4;
        v->items = arena_vec_grow(a, v->items, v->len, cap, sizeof(Stmt *));
        v->cap = cap;
    }
    v->items[v->len++] = s;
}

static Expr *expr_new(Arena *a, ExprKind kind, int line) {
    Expr *e = arena_alloc(a, sizeof(Expr));
    memset(e, 0, sizeof(*e));
    e->kind = kind;
    e->line = line;
    return e;
}

static Stmt *stmt_new(Arena *a, StmtKind kind, int line) {
    Stmt *s = arena_alloc(a, sizeof(Stmt));
    memset(s, 0, sizeof(*s));
    s->kind = kind;
    s->line = line;
    return s;
}

/* ========================================================================== */
/* Parser                                                                     */
/* ========================================================================== */

typedef struct {
    Arena *arena;
    Token *toks;
    size_t ntoks;
    size_t pos;
    int sample_depth;
} Parser;

static Token *peek(Parser *p) { return &p->toks[p->pos]; }

static int peek_line(Parser *p) { return p->toks[p->pos].line; }

static Token next_tok(Parser *p) {
    Token tok = p->toks[p->pos];
    if (p->pos + 1 < p->ntoks) p->pos++;
    return tok;
}

static bool peek_sym(Parser *p, Sym sym) {
    Token *t = peek(p);
    return t->kind == T_SYM && t->sym == sym;
}

static bool eat_sym(Parser *p, Sym sym) {
    if (peek_sym(p, sym)) {
        p->pos++;
        return true;
    }
    return false;
}

static bool expect_sym(Parser *p, Sym sym, AError *err) {
    if (eat_sym(p, sym)) return true;
    aerr_set(err, peek_line(p), "expected '%s'", sym_text(sym));
    return false;
}

static void skip_separators(Parser *p) {
    for (;;) {
        Token *t = peek(p);
        if (t->kind == T_NEWLINE || (t->kind == T_SYM && t->sym == S_SEMI)) {
            p->pos++;
        } else {
            break;
        }
    }
}

static bool is_keyword(const char *name) {
    return strcmp(name, "seed") == 0 || strcmp(name, "sample") == 0 ||
           strcmp(name, "tally") == 0 || strcmp(name, "show") == 0 ||
           strcmp(name, "let") == 0 || strcmp(name, "if") == 0 ||
           strcmp(name, "else") == 0 || strcmp(name, "repeat") == 0 ||
           strcmp(name, "true") == 0 || strcmp(name, "false") == 0 ||
           strcmp(name, "histogram") == 0;
}

static bool parse_expr(Parser *p, Expr **out, AError *err);
static bool parse_unary(Parser *p, Expr **out, AError *err);
static bool parse_block(Parser *p, StmtVec *out, AError *err);
static bool parse_stmt(Parser *p, Stmt **out, AError *err);
static bool parse_statements(Parser *p, bool in_block, StmtVec *out, AError *err);

static bool parse_primary(Parser *p, Expr **out, AError *err) {
    Token tok = next_tok(p);
    switch (tok.kind) {
    case T_NUM: {
        Expr *e = expr_new(p->arena, E_NUM, tok.line);
        e->as.num = tok.num;
        *out = e;
        return true;
    }
    case T_STR: {
        Expr *e = expr_new(p->arena, E_STR, tok.line);
        e->as.str = arena_strdup(p->arena, tok.text);
        *out = e;
        return true;
    }
    case T_IDENT: {
        if (strcmp(tok.text, "true") == 0) {
            Expr *e = expr_new(p->arena, E_BOOL, tok.line);
            e->as.boolean = 1;
            *out = e;
            return true;
        }
        if (strcmp(tok.text, "false") == 0) {
            Expr *e = expr_new(p->arena, E_BOOL, tok.line);
            e->as.boolean = 0;
            *out = e;
            return true;
        }
        if (eat_sym(p, S_LPAREN)) {
            ExprVec args = {0};
            if (!eat_sym(p, S_RPAREN)) {
                for (;;) {
                    Expr *arg = NULL;
                    if (!parse_expr(p, &arg, err)) return false;
                    exprvec_push(p->arena, &args, arg);
                    if (eat_sym(p, S_COMMA)) continue;
                    if (!expect_sym(p, S_RPAREN, err)) return false;
                    break;
                }
            }
            Expr *e = expr_new(p->arena, E_CALL, tok.line);
            e->as.call.name = arena_strdup(p->arena, tok.text);
            e->as.call.args = args.items;
            e->as.call.nargs = args.len;
            *out = e;
            return true;
        }
        Stat stat;
        if (stat_from_name(tok.text, &stat)) {
            Expr *e = expr_new(p->arena, E_STAT, tok.line);
            e->as.stat = stat;
            *out = e;
            return true;
        }
        Expr *e = expr_new(p->arena, E_VAR, tok.line);
        e->as.var = arena_strdup(p->arena, tok.text);
        *out = e;
        return true;
    }
    case T_SYM: {
        if (tok.sym == S_LPAREN) {
            Expr *inner = NULL;
            if (!parse_expr(p, &inner, err)) return false;
            if (!expect_sym(p, S_RPAREN, err)) return false;
            *out = inner;
            return true;
        }
        if (tok.sym == S_LBRACKET) {
            ExprVec items = {0};
            if (!eat_sym(p, S_RBRACKET)) {
                for (;;) {
                    Expr *item = NULL;
                    if (!parse_expr(p, &item, err)) return false;
                    exprvec_push(p->arena, &items, item);
                    if (eat_sym(p, S_COMMA)) continue;
                    if (!expect_sym(p, S_RBRACKET, err)) return false;
                    break;
                }
            }
            Expr *e = expr_new(p->arena, E_LIST, tok.line);
            e->as.list.items = items.items;
            e->as.list.len = items.len;
            *out = e;
            return true;
        }
        break;
    }
    default:
        break;
    }
    aerr_set(err, tok.line, "expected an expression");
    return false;
}

static bool parse_power(Parser *p, Expr **out, AError *err) {
    Expr *left = NULL;
    if (!parse_primary(p, &left, err)) return false;
    if (peek_sym(p, S_CARET)) {
        int line = peek_line(p);
        p->pos++;
        Expr *right = NULL;
        /* Right-associative, and `2 ^ -3` is allowed. */
        if (!parse_unary(p, &right, err)) return false;
        Expr *e = expr_new(p->arena, E_BINARY, line);
        e->as.binary.op = BIN_POW;
        e->as.binary.lhs = left;
        e->as.binary.rhs = right;
        left = e;
    }
    *out = left;
    return true;
}

static bool parse_unary(Parser *p, Expr **out, AError *err) {
    if (peek_sym(p, S_MINUS) || peek_sym(p, S_BANG)) {
        Sym sym = peek(p)->sym;
        int line = peek_line(p);
        p->pos++;
        Expr *operand = NULL;
        if (!parse_unary(p, &operand, err)) return false;
        Expr *e = expr_new(p->arena, E_UNARY, line);
        e->as.unary.op = (sym == S_MINUS) ? UN_NEG : UN_NOT;
        e->as.unary.operand = operand;
        *out = e;
        return true;
    }
    return parse_power(p, out, err);
}

static bool parse_multiplicative(Parser *p, Expr **out, AError *err) {
    Expr *left = NULL;
    if (!parse_unary(p, &left, err)) return false;
    for (;;) {
        BinOp op;
        if (peek_sym(p, S_STAR)) op = BIN_MUL;
        else if (peek_sym(p, S_SLASH)) op = BIN_DIV;
        else if (peek_sym(p, S_PERCENT)) op = BIN_REM;
        else break;
        int line = peek_line(p);
        p->pos++;
        Expr *right = NULL;
        if (!parse_unary(p, &right, err)) return false;
        Expr *e = expr_new(p->arena, E_BINARY, line);
        e->as.binary.op = op;
        e->as.binary.lhs = left;
        e->as.binary.rhs = right;
        left = e;
    }
    *out = left;
    return true;
}

static bool parse_additive(Parser *p, Expr **out, AError *err) {
    Expr *left = NULL;
    if (!parse_multiplicative(p, &left, err)) return false;
    for (;;) {
        BinOp op;
        if (peek_sym(p, S_PLUS)) op = BIN_ADD;
        else if (peek_sym(p, S_MINUS)) op = BIN_SUB;
        else break;
        int line = peek_line(p);
        p->pos++;
        Expr *right = NULL;
        if (!parse_multiplicative(p, &right, err)) return false;
        Expr *e = expr_new(p->arena, E_BINARY, line);
        e->as.binary.op = op;
        e->as.binary.lhs = left;
        e->as.binary.rhs = right;
        left = e;
    }
    *out = left;
    return true;
}

static bool parse_comparison(Parser *p, Expr **out, AError *err) {
    Expr *left = NULL;
    if (!parse_additive(p, &left, err)) return false;
    for (;;) {
        BinOp op;
        if (peek_sym(p, S_LT)) op = BIN_LT;
        else if (peek_sym(p, S_LE)) op = BIN_LE;
        else if (peek_sym(p, S_GT)) op = BIN_GT;
        else if (peek_sym(p, S_GE)) op = BIN_GE;
        else break;
        int line = peek_line(p);
        p->pos++;
        Expr *right = NULL;
        if (!parse_additive(p, &right, err)) return false;
        Expr *e = expr_new(p->arena, E_BINARY, line);
        e->as.binary.op = op;
        e->as.binary.lhs = left;
        e->as.binary.rhs = right;
        left = e;
    }
    *out = left;
    return true;
}

static bool parse_equality(Parser *p, Expr **out, AError *err) {
    Expr *left = NULL;
    if (!parse_comparison(p, &left, err)) return false;
    for (;;) {
        BinOp op;
        if (peek_sym(p, S_EQEQ)) op = BIN_EQ;
        else if (peek_sym(p, S_NE)) op = BIN_NE;
        else break;
        int line = peek_line(p);
        p->pos++;
        Expr *right = NULL;
        if (!parse_comparison(p, &right, err)) return false;
        Expr *e = expr_new(p->arena, E_BINARY, line);
        e->as.binary.op = op;
        e->as.binary.lhs = left;
        e->as.binary.rhs = right;
        left = e;
    }
    *out = left;
    return true;
}

static bool parse_and(Parser *p, Expr **out, AError *err) {
    Expr *left = NULL;
    if (!parse_equality(p, &left, err)) return false;
    while (peek_sym(p, S_ANDAND)) {
        int line = peek_line(p);
        p->pos++;
        Expr *right = NULL;
        if (!parse_equality(p, &right, err)) return false;
        Expr *e = expr_new(p->arena, E_BINARY, line);
        e->as.binary.op = BIN_AND;
        e->as.binary.lhs = left;
        e->as.binary.rhs = right;
        left = e;
    }
    *out = left;
    return true;
}

static bool parse_or(Parser *p, Expr **out, AError *err) {
    Expr *left = NULL;
    if (!parse_and(p, &left, err)) return false;
    while (peek_sym(p, S_OROR)) {
        int line = peek_line(p);
        p->pos++;
        Expr *right = NULL;
        if (!parse_and(p, &right, err)) return false;
        Expr *e = expr_new(p->arena, E_BINARY, line);
        e->as.binary.op = BIN_OR;
        e->as.binary.lhs = left;
        e->as.binary.rhs = right;
        left = e;
    }
    *out = left;
    return true;
}

static bool parse_expr(Parser *p, Expr **out, AError *err) {
    return parse_or(p, out, err);
}

static bool parse_show(Parser *p, int line, Stmt **out, AError *err) {
    Token tok = next_tok(p);
    if (tok.kind != T_IDENT) {
        aerr_set(err, tok.line, "show expects a statistic or histogram(bins)");
        return false;
    }
    if (strcmp(tok.text, "histogram") == 0) {
        if (!expect_sym(p, S_LPAREN, err)) return false;
        Expr *bins = NULL;
        if (!parse_expr(p, &bins, err)) return false;
        if (!expect_sym(p, S_RPAREN, err)) return false;
        Stmt *s = stmt_new(p->arena, S_SHOW_HIST, line);
        s->as.hist_bins = bins;
        *out = s;
        return true;
    }
    Stat stat;
    if (!stat_from_name(tok.text, &stat)) {
        aerr_set(err, tok.line,
                 "unknown statistic '%s'; expected mean, stddev, min, max, count, or histogram(n)",
                 tok.text);
        return false;
    }
    Stmt *s = stmt_new(p->arena, S_SHOW_STAT, line);
    s->as.show_stat = stat;
    *out = s;
    return true;
}

static bool parse_optional_else(Parser *p, StmtVec *else_body, AError *err) {
    size_t save = p->pos;
    skip_separators(p);
    Token *t = peek(p);
    if (!(t->kind == T_IDENT && strcmp(t->text, "else") == 0)) {
        p->pos = save;
        return true;
    }
    p->pos++;
    Token *after = peek(p);
    if (after->kind == T_IDENT && strcmp(after->text, "if") == 0) {
        Stmt *stmt = NULL;
        if (!parse_stmt(p, &stmt, err)) return false;
        stmtvec_push(p->arena, else_body, stmt);
        return true;
    }
    return parse_block(p, else_body, err);
}

static bool parse_block(Parser *p, StmtVec *out, AError *err) {
    skip_separators(p);
    if (!expect_sym(p, S_LBRACE, err)) return false;
    return parse_statements(p, true, out, err);
}

static bool parse_stmt(Parser *p, Stmt **out, AError *err) {
    Token tok = next_tok(p);
    if (tok.kind != T_IDENT) {
        aerr_set(err, tok.line, "expected a statement");
        return false;
    }
    const char *name = tok.text;

    if (strcmp(name, "seed") == 0) {
        Expr *expr = NULL;
        if (!parse_expr(p, &expr, err)) return false;
        Stmt *s = stmt_new(p->arena, S_SEED, tok.line);
        s->as.seed_expr = expr;
        *out = s;
        return true;
    }
    if (strcmp(name, "sample") == 0) {
        if (p->sample_depth > 0) {
            aerr_set(err, tok.line, "nested sample is not supported");
            return false;
        }
        Expr *count = NULL;
        if (!parse_expr(p, &count, err)) return false;
        p->sample_depth++;
        StmtVec body = {0};
        bool ok = parse_block(p, &body, err);
        p->sample_depth--;
        if (!ok) return false;
        Stmt *s = stmt_new(p->arena, S_SAMPLE, tok.line);
        s->as.sample.count = count;
        s->as.sample.body = body.items;
        s->as.sample.len = body.len;
        *out = s;
        return true;
    }
    if (strcmp(name, "tally") == 0) {
        if (p->sample_depth == 0) {
            aerr_set(err, tok.line, "tally must appear inside a sample block");
            return false;
        }
        Expr *expr = NULL;
        if (!parse_expr(p, &expr, err)) return false;
        Stmt *s = stmt_new(p->arena, S_TALLY, tok.line);
        s->as.tally_expr = expr;
        *out = s;
        return true;
    }
    if (strcmp(name, "show") == 0) {
        if (p->sample_depth > 0) {
            aerr_set(err, tok.line, "show is only allowed at top level, outside sample");
            return false;
        }
        return parse_show(p, tok.line, out, err);
    }
    if (strcmp(name, "let") == 0) {
        Token target = next_tok(p);
        if (target.kind != T_IDENT) {
            aerr_set(err, target.line, "expected a variable name after 'let'");
            return false;
        }
        Stat ignored;
        if (stat_from_name(target.text, &ignored) || is_keyword(target.text)) {
            aerr_set(err, target.line, "'%s' is a reserved name", target.text);
            return false;
        }
        if (!expect_sym(p, S_EQ, err)) return false;
        Expr *expr = NULL;
        if (!parse_expr(p, &expr, err)) return false;
        Stmt *s = stmt_new(p->arena, S_LET, tok.line);
        s->as.let.name = arena_strdup(p->arena, target.text);
        s->as.let.expr = expr;
        *out = s;
        return true;
    }
    if (strcmp(name, "if") == 0) {
        Expr *cond = NULL;
        if (!parse_expr(p, &cond, err)) return false;
        StmtVec then_body = {0};
        if (!parse_block(p, &then_body, err)) return false;
        StmtVec else_body = {0};
        if (!parse_optional_else(p, &else_body, err)) return false;
        Stmt *s = stmt_new(p->arena, S_IF, tok.line);
        s->as.ifs.cond = cond;
        s->as.ifs.then_body = then_body.items;
        s->as.ifs.nthen = then_body.len;
        s->as.ifs.else_body = else_body.items;
        s->as.ifs.nelse = else_body.len;
        *out = s;
        return true;
    }
    if (strcmp(name, "repeat") == 0) {
        Expr *count = NULL;
        if (!parse_expr(p, &count, err)) return false;
        StmtVec body = {0};
        if (!parse_block(p, &body, err)) return false;
        Stmt *s = stmt_new(p->arena, S_REPEAT, tok.line);
        s->as.repeat.count = count;
        s->as.repeat.body = body.items;
        s->as.repeat.len = body.len;
        *out = s;
        return true;
    }

    if (eat_sym(p, S_EQ)) {
        Stat ignored;
        if (stat_from_name(name, &ignored) || is_keyword(name)) {
            aerr_set(err, tok.line, "'%s' is a reserved name", name);
            return false;
        }
        Expr *expr = NULL;
        if (!parse_expr(p, &expr, err)) return false;
        Stmt *s = stmt_new(p->arena, S_ASSIGN, tok.line);
        s->as.assign.name = arena_strdup(p->arena, name);
        s->as.assign.expr = expr;
        *out = s;
        return true;
    }

    aerr_set(err, tok.line,
             "unknown statement '%s'; expected seed, sample, tally, show, let, if, repeat, or assignment",
             name);
    return false;
}

static bool parse_statements(Parser *p, bool in_block, StmtVec *out, AError *err) {
    for (;;) {
        skip_separators(p);
        if (in_block) {
            if (peek_sym(p, S_RBRACE)) {
                p->pos++;
                return true;
            }
            if (peek(p)->kind == T_EOF) {
                aerr_set(err, peek_line(p), "unterminated block");
                return false;
            }
        } else if (peek(p)->kind == T_EOF) {
            return true;
        }

        Stmt *stmt = NULL;
        if (!parse_stmt(p, &stmt, err)) return false;
        stmtvec_push(p->arena, out, stmt);

        Token *t = peek(p);
        if (t->kind == T_NEWLINE || t->kind == T_EOF ||
            (t->kind == T_SYM && t->sym == S_SEMI)) {
            skip_separators(p);
        } else if (in_block && t->kind == T_SYM && t->sym == S_RBRACE) {
            /* The loop consumes it. */
        } else {
            aerr_set(err, t->line, "expected newline or '}' after statement");
            return false;
        }
    }
}

static bool parse_program(Arena *arena, const char *src, StmtVec *out, AError *err) {
    TokenVec toks = {0};
    if (!lex(arena, src, &toks, err)) return false;
    Parser p = {arena, toks.items, toks.len, 0, 0};
    bool ok = parse_statements(&p, false, out, err);
    free(toks.items);
    return ok;
}

/* ========================================================================== */
/* RNG — SplitMix64, exactly specified                                       */
/* ========================================================================== */

typedef struct {
    uint64_t state;
    int has_spare;
    double spare;
} Rng;

static void rng_reseed(Rng *r, uint64_t seed) {
    r->state = seed;
    r->has_spare = 0;
    r->spare = 0.0;
}

static uint64_t rng_next(Rng *r) {
    r->state += UINT64_C(0x9E3779B97F4A7C15);
    uint64_t z = r->state;
    z = (z ^ (z >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94D049BB133111EB);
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
    double u1 = rng_unit(r);
    if (u1 < DBL_MIN) u1 = DBL_MIN;
    double u2 = rng_unit(r);
    double radius = sqrt(-2.0 * log(u1));
    double theta = 2.0 * M_PI * u2;
    r->spare = radius * sin(theta);
    r->has_spare = 1;
    return mu + sigma * radius * cos(theta);
}

static double rng_exponential(Rng *r, double lambda) {
    return -log(1.0 - rng_unit(r)) / lambda;
}

static size_t rng_index(Rng *r, size_t len) {
    double raw = floor(rng_unit(r) * (double)len);
    size_t index = (size_t)raw;
    if (index >= len) index = len - 1;
    return index;
}

/* ========================================================================== */
/* Interpreter state                                                          */
/* ========================================================================== */

typedef struct {
    char *name;
    Value value;
} Var;

typedef struct {
    Var *vars;
    size_t nvars;
    size_t vcap;
    Value *tally;
    size_t ntally;
    size_t tcap;
    Rng rng;
    StrBuf out;
} State;

static void state_init(State *st) {
    memset(st, 0, sizeof(*st));
    rng_reseed(&st->rng, 1);
    sb_init(&st->out);
}

static void state_free(State *st) {
    for (size_t i = 0; i < st->nvars; i++) {
        free(st->vars[i].name);
        value_free(&st->vars[i].value);
    }
    free(st->vars);
    for (size_t i = 0; i < st->ntally; i++) value_free(&st->tally[i]);
    free(st->tally);
    sb_free(&st->out);
    memset(st, 0, sizeof(*st));
}

#ifndef AETHER_LIB
static void state_clear_tally(State *st) {
    for (size_t i = 0; i < st->ntally; i++) value_free(&st->tally[i]);
    st->ntally = 0;
}
#endif

#ifndef AETHER_LIB
static void state_reset(State *st) {
    state_free(st);
    state_init(st);
}
#endif

static Var *var_find(State *st, const char *name) {
    for (size_t i = 0; i < st->nvars; i++) {
        if (strcmp(st->vars[i].name, name) == 0) return &st->vars[i];
    }
    return NULL;
}

/* Takes ownership of `value`. */
static void var_set(State *st, const char *name, Value value) {
    Var *found = var_find(st, name);
    if (found) {
        value_free(&found->value);
        found->value = value;
        return;
    }
    if (st->nvars == st->vcap) {
        size_t cap = st->vcap ? st->vcap * 2 : 16;
        st->vars = xrealloc(st->vars, cap * sizeof(Var));
        st->vcap = cap;
    }
    st->vars[st->nvars].name = xstrdup(name);
    st->vars[st->nvars].value = value;
    st->nvars++;
}

static void tally_push(State *st, Value value) {
    if (st->ntally == st->tcap) {
        size_t cap = st->tcap ? st->tcap * 2 : 1024;
        st->tally = xrealloc(st->tally, cap * sizeof(Value));
        st->tcap = cap;
    }
    st->tally[st->ntally++] = value;
}

/* ========================================================================== */
/* Semantic helpers                                                           */
/* ========================================================================== */

static volatile sig_atomic_t g_interrupted = 0;

static void on_sigint(int sig) {
    (void)sig;
    g_interrupted = 1;
}

static bool need_num(const Value *v, int line, double *out, AError *err) {
    if (v->kind != V_NUM) {
        aerr_set(err, line, "expected a number, found %s", value_type_name(v));
        return false;
    }
    *out = v->as.num;
    return true;
}

static bool need_bool(const Value *v, int line, bool *out, AError *err) {
    if (v->kind != V_BOOL) {
        aerr_set(err, line, "expected a boolean, found %s", value_type_name(v));
        return false;
    }
    *out = v->as.boolean != 0;
    return true;
}

static bool finite_num(double value, int line, Value *out, AError *err) {
    if (!isfinite(value)) {
        aerr_set(err, line, "numeric result is not finite");
        return false;
    }
    *out = value_num(value);
    return true;
}

static bool count_of(const Value *v, int line, const char *what, size_t max,
                     size_t *out, AError *err) {
    if (v->kind != V_NUM) {
        aerr_set(err, line, "%s must be a number, found %s", what, value_type_name(v));
        return false;
    }
    double n = v->as.num;
    if (!isfinite(n) || n != floor(n) || n < 0.0) {
        aerr_set(err, line, "%s must be a non-negative integer", what);
        return false;
    }
    if (n > (double)max) {
        aerr_set(err, line, "%s is too large (maximum %zu)", what, max);
        return false;
    }
    *out = (size_t)n;
    return true;
}

static bool numeric_values(const Value *values, size_t n, const char *what,
                           int line, double **out, AError *err) {
    double *nums = n ? xmalloc(n * sizeof(double)) : NULL;
    for (size_t i = 0; i < n; i++) {
        if (values[i].kind != V_NUM) {
            aerr_set(err, line, "%s requires numeric values, found %s",
                     what, value_type_name(&values[i]));
            free(nums);
            return false;
        }
        double x = values[i].as.num;
        if (!isfinite(x)) {
            aerr_set(err, line, "%s contains a non-finite number", what);
            free(nums);
            return false;
        }
        nums[i] = x;
    }
    *out = nums;
    return true;
}

static bool compute_stat(Stat stat, const Value *values, size_t n,
                         const char *what, int line, Value *out, AError *err) {
    if (n == 0) {
        aerr_set(err, line, "cannot compute %s of an empty %s", stat_name(stat), what);
        return false;
    }
    if (stat == STAT_COUNT) {
        *out = value_num((double)n);
        return true;
    }
    double *nums = NULL;
    if (!numeric_values(values, n, what, line, &nums, err)) return false;
    double result;
    double count = (double)n;
    if (stat == STAT_MEAN) {
        double sum = 0.0;
        for (size_t i = 0; i < n; i++) sum += nums[i];
        result = sum / count;
    } else if (stat == STAT_STDDEV) {
        double sum = 0.0;
        for (size_t i = 0; i < n; i++) sum += nums[i];
        double mean = sum / count;
        double variance = 0.0;
        for (size_t i = 0; i < n; i++) {
            double d = nums[i] - mean;
            variance += d * d;
        }
        variance /= count;
        result = sqrt(variance);
    } else if (stat == STAT_MIN) {
        result = nums[0];
        for (size_t i = 1; i < n; i++) {
            if (nums[i] < result) result = nums[i];
        }
    } else {
        result = nums[0];
        for (size_t i = 1; i < n; i++) {
            if (nums[i] > result) result = nums[i];
        }
    }
    free(nums);
    *out = value_num(result);
    return true;
}

static bool histogram_lines(const Value *values, size_t n, size_t bins,
                            int line, StrBuf *out, AError *err) {
    if (n == 0) {
        aerr_set(err, line, "cannot compute histogram of an empty tally");
        return false;
    }
    double *nums = NULL;
    if (!numeric_values(values, n, "histogram tally", line, &nums, err)) return false;

    double low = nums[0];
    double high = nums[0];
    for (size_t i = 1; i < n; i++) {
        if (nums[i] < low) low = nums[i];
        if (nums[i] > high) high = nums[i];
    }
    if (low == high) {
        double pad = 0.5;
        double extra = fabs(low) * 0.01;
        if (extra > pad) pad = extra;
        low -= pad;
        high += pad;
    }
    double width = (high - low) / (double)bins;
    if (!isfinite(width) || width <= 0.0) {
        free(nums);
        aerr_set(err, line, "histogram range is too large or too narrow to bin");
        return false;
    }

    size_t *counts = xmalloc(bins * sizeof(size_t));
    memset(counts, 0, bins * sizeof(size_t));
    for (size_t i = 0; i < n; i++) {
        double raw = floor((nums[i] - low) / width);
        long long index;
        if (raw < 0.0) index = 0;
        else if (raw >= (double)bins) index = (long long)bins - 1;
        else index = (long long)raw;
        if (index < 0) index = 0;
        if (index >= (long long)bins) index = (long long)bins - 1;
        counts[index]++;
    }

    char a[128];
    char b[128];
    for (size_t i = 0; i < bins; i++) {
        double lo = low + width * (double)i;
        double hi = low + width * (double)(i + 1);
        fmt_num(lo, a, sizeof(a));
        fmt_num(hi, b, sizeof(b));
        sb_appendf(out, "%s..%s %zu\n", a, b, counts[i]);
    }

    free(counts);
    free(nums);
    return true;
}

/* Takes ownership of both operands and always frees them. */
static bool binary_op(BinOp op, Value *lhs, Value *rhs, int line,
                      Value *out, AError *err) {
    bool ok = false;
    switch (op) {
    case BIN_ADD:
        if (lhs->kind == V_NUM && rhs->kind == V_NUM) {
            ok = finite_num(lhs->as.num + rhs->as.num, line, out, err);
        } else if (lhs->kind == V_STR && rhs->kind == V_STR) {
            size_t a = strlen(lhs->as.str);
            size_t b = strlen(rhs->as.str);
            if (a > SIZE_MAX - b - 1) die_oom();
            char *s = xmalloc(a + b + 1);
            memcpy(s, lhs->as.str, a);
            memcpy(s + a, rhs->as.str, b + 1);
            out->kind = V_STR;
            out->as.str = s;
            ok = true;
        } else {
            aerr_set(err, line, "cannot add %s and %s",
                     value_type_name(lhs), value_type_name(rhs));
        }
        break;
    case BIN_SUB:
    case BIN_MUL:
    case BIN_DIV:
    case BIN_REM:
    case BIN_POW: {
        double a;
        double b;
        if (!need_num(lhs, line, &a, err)) break;
        if (!need_num(rhs, line, &b, err)) break;
        if (op == BIN_SUB) ok = finite_num(a - b, line, out, err);
        else if (op == BIN_MUL) ok = finite_num(a * b, line, out, err);
        else if (op == BIN_DIV) {
            if (b == 0.0) aerr_set(err, line, "division by zero");
            else ok = finite_num(a / b, line, out, err);
        } else if (op == BIN_REM) {
            if (b == 0.0) aerr_set(err, line, "modulo by zero");
            else ok = finite_num(fmod(a, b), line, out, err);
        } else {
            ok = finite_num(pow(a, b), line, out, err);
        }
        break;
    }
    case BIN_EQ:
        *out = value_bool(value_equal(lhs, rhs));
        ok = true;
        break;
    case BIN_NE:
        *out = value_bool(!value_equal(lhs, rhs));
        ok = true;
        break;
    case BIN_LT:
    case BIN_LE:
    case BIN_GT:
    case BIN_GE: {
        int cmp;
        if (lhs->kind == V_NUM && rhs->kind == V_NUM) {
            if (isnan(lhs->as.num) || isnan(rhs->as.num)) {
                aerr_set(err, line, "values are not orderable");
                break;
            }
            cmp = (lhs->as.num < rhs->as.num) ? -1 : (lhs->as.num > rhs->as.num ? 1 : 0);
        } else if (lhs->kind == V_STR && rhs->kind == V_STR) {
            cmp = strcmp(lhs->as.str, rhs->as.str);
        } else {
            aerr_set(err, line, "cannot compare %s with %s",
                     value_type_name(lhs), value_type_name(rhs));
            break;
        }
        bool result = false;
        if (op == BIN_LT) result = cmp < 0;
        else if (op == BIN_LE) result = cmp <= 0;
        else if (op == BIN_GT) result = cmp > 0;
        else result = cmp >= 0;
        *out = value_bool(result);
        ok = true;
        break;
    }
    case BIN_AND:
    case BIN_OR: {
        bool a;
        bool b;
        if (!need_bool(lhs, line, &a, err)) break;
        if (!need_bool(rhs, line, &b, err)) break;
        *out = value_bool(op == BIN_AND ? (a && b) : (a || b));
        ok = true;
        break;
    }
    }
    value_free(lhs);
    value_free(rhs);
    return ok;
}

static bool unary_op(UnOp op, Value *operand, int line, Value *out, AError *err) {
    bool ok = false;
    if (op == UN_NEG) {
        if (operand->kind == V_NUM) {
            *out = value_num(-operand->as.num);
            ok = true;
        } else {
            aerr_set(err, line, "unary '-' expects a number, found %s",
                     value_type_name(operand));
        }
    } else {
        if (operand->kind == V_BOOL) {
            *out = value_bool(!operand->as.boolean);
            ok = true;
        } else {
            aerr_set(err, line, "'!' expects a boolean, found %s",
                     value_type_name(operand));
        }
    }
    value_free(operand);
    return ok;
}

static bool one_number(const Value *args, size_t nargs, const char *name,
                       int line, double *out, AError *err) {
    if (nargs != 1) {
        aerr_set(err, line, "%s() takes exactly 1 argument", name);
        return false;
    }
    if (args[0].kind != V_NUM) {
        aerr_set(err, line, "%s() expects a number, found %s",
                 name, value_type_name(&args[0]));
        return false;
    }
    if (!isfinite(args[0].as.num)) {
        aerr_set(err, line, "%s() requires a finite number", name);
        return false;
    }
    *out = args[0].as.num;
    return true;
}

static bool two_numbers(const Value *args, size_t nargs, const char *name,
                        int line, double *a, double *b, AError *err) {
    if (nargs != 2) {
        aerr_set(err, line, "%s() takes exactly 2 arguments", name);
        return false;
    }
    for (size_t i = 0; i < 2; i++) {
        if (args[i].kind != V_NUM) {
            aerr_set(err, line, "%s() expects numbers, found %s",
                     name, value_type_name(&args[i]));
            return false;
        }
        if (!isfinite(args[i].as.num)) {
            aerr_set(err, line, "%s() requires finite numbers", name);
            return false;
        }
    }
    *a = args[0].as.num;
    *b = args[1].as.num;
    return true;
}

static bool list_arg(const Value *args, size_t nargs, const char *name,
                     int line, const Value **items, size_t *len, AError *err) {
    if (nargs != 1) {
        aerr_set(err, line, "%s(list) takes exactly 1 argument", name);
        return false;
    }
    if (args[0].kind != V_LIST) {
        aerr_set(err, line, "%s(list) expects a list, found %s",
                 name, value_type_name(&args[0]));
        return false;
    }
    *items = args[0].as.list.items;
    *len = args[0].as.list.len;
    return true;
}

static bool eval_expr(State *st, Expr *e, Value *out, AError *err);
static bool exec_block(State *st, Stmt **body, size_t len, AError *err);

static bool call_builtin(State *st, const char *name, Value *args, size_t nargs,
                         int line, Value *out, AError *err) {
    bool ok = false;
    Stat stat;
    if (stat_from_name(name, &stat)) {
        const Value *items = NULL;
        size_t len = 0;
        if (list_arg(args, nargs, name, line, &items, &len, err)) {
            ok = compute_stat(stat, items, len, "list", line, out, err);
        }
        goto done;
    }

    if (strcmp(name, "bernoulli") == 0) {
        double p;
        if (!one_number(args, nargs, name, line, &p, err)) goto done;
        if (!(p >= 0.0 && p <= 1.0)) {
            aerr_set(err, line, "bernoulli(p) requires 0 <= p <= 1");
            goto done;
        }
        *out = value_num(rng_bernoulli(&st->rng, p));
        ok = true;
    } else if (strcmp(name, "uniform") == 0) {
        double lo;
        double hi;
        if (!two_numbers(args, nargs, name, line, &lo, &hi, err)) goto done;
        if (lo > hi) {
            aerr_set(err, line, "uniform(lo, hi) requires lo <= hi");
            goto done;
        }
        *out = value_num(rng_uniform(&st->rng, lo, hi));
        ok = true;
    } else if (strcmp(name, "normal") == 0) {
        double mu;
        double sigma;
        if (!two_numbers(args, nargs, name, line, &mu, &sigma, err)) goto done;
        if (sigma <= 0.0) {
            aerr_set(err, line, "normal(mu, sigma) requires sigma > 0");
            goto done;
        }
        *out = value_num(rng_normal(&st->rng, mu, sigma));
        ok = true;
    } else if (strcmp(name, "exponential") == 0) {
        double lambda;
        if (!one_number(args, nargs, name, line, &lambda, err)) goto done;
        if (lambda <= 0.0) {
            aerr_set(err, line, "exponential(lambda) requires lambda > 0");
            goto done;
        }
        *out = value_num(rng_exponential(&st->rng, lambda));
        ok = true;
    } else if (strcmp(name, "choice") == 0) {
        const Value *items = NULL;
        size_t len = 0;
        if (!list_arg(args, nargs, name, line, &items, &len, err)) goto done;
        if (len == 0) {
            aerr_set(err, line, "choice(list) requires a non-empty list");
            goto done;
        }
        size_t index = rng_index(&st->rng, len);
        value_clone(out, &items[index]);
        ok = true;
    } else {
        aerr_set(err, line, "unknown distribution '%s'", name);
    }

done:
    for (size_t i = 0; i < nargs; i++) value_free(&args[i]);
    free(args);
    return ok;
}

static bool eval_expr(State *st, Expr *e, Value *out, AError *err) {
    switch (e->kind) {
    case E_NUM:
        *out = value_num(e->as.num);
        return true;
    case E_STR:
        *out = value_string(e->as.str);
        return true;
    case E_BOOL:
        *out = value_bool(e->as.boolean);
        return true;
    case E_LIST: {
        size_t n = e->as.list.len;
        Value *items = n ? xmalloc(n * sizeof(Value)) : NULL;
        for (size_t i = 0; i < n; i++) {
            if (!eval_expr(st, e->as.list.items[i], &items[i], err)) {
                for (size_t j = 0; j < i; j++) value_free(&items[j]);
                free(items);
                return false;
            }
        }
        *out = value_list(items, n);
        return true;
    }
    case E_VAR: {
        Var *v = var_find(st, e->as.var);
        if (!v) {
            aerr_set(err, e->line, "undefined variable '%s'", e->as.var);
            return false;
        }
        value_clone(out, &v->value);
        return true;
    }
    case E_STAT:
        return compute_stat(e->as.stat, st->tally, st->ntally, "tally", e->line, out, err);
    case E_CALL: {
        size_t n = e->as.call.nargs;
        Value *args = n ? xmalloc(n * sizeof(Value)) : NULL;
        for (size_t i = 0; i < n; i++) {
            if (!eval_expr(st, e->as.call.args[i], &args[i], err)) {
                for (size_t j = 0; j < i; j++) value_free(&args[j]);
                free(args);
                return false;
            }
        }
        return call_builtin(st, e->as.call.name, args, n, e->line, out, err);
    }
    case E_UNARY: {
        Value operand;
        if (!eval_expr(st, e->as.unary.operand, &operand, err)) return false;
        return unary_op(e->as.unary.op, &operand, e->line, out, err);
    }
    case E_BINARY: {
        Value lhs;
        if (!eval_expr(st, e->as.binary.lhs, &lhs, err)) return false;
        Value rhs;
        if (!eval_expr(st, e->as.binary.rhs, &rhs, err)) {
            value_free(&lhs);
            return false;
        }
        return binary_op(e->as.binary.op, &lhs, &rhs, e->line, out, err);
    }
    }
    return false;
}

static bool exec_stmt(State *st, Stmt *s, AError *err) {
    switch (s->kind) {
    case S_SEED: {
        Value value;
        if (!eval_expr(st, s->as.seed_expr, &value, err)) return false;
        bool valid = false;
        uint64_t seed = 0;
        if (value.kind == V_NUM) {
            double n = value.as.num;
            if (isfinite(n) && n >= 0.0 && n == floor(n) &&
                n <= 9007199254740992.0) {
                seed = (uint64_t)n;
                valid = true;
            }
        }
        value_free(&value);
        if (!valid) {
            aerr_set(err, s->line, "seed expects a non-negative integer");
            return false;
        }
        rng_reseed(&st->rng, seed);
        return true;
    }
    case S_SAMPLE: {
        Value value;
        if (!eval_expr(st, s->as.sample.count, &value, err)) return false;
        size_t iterations = 0;
        bool ok = count_of(&value, s->line, "sample count", MAX_ITERATIONS,
                           &iterations, err);
        value_free(&value);
        if (!ok) return false;
        for (size_t i = 0; i < iterations; i++) {
            if (!exec_block(st, s->as.sample.body, s->as.sample.len, err)) return false;
        }
        return true;
    }
    case S_TALLY: {
        Value value;
        if (!eval_expr(st, s->as.tally_expr, &value, err)) return false;
        tally_push(st, value);
        return true;
    }
    case S_SHOW_STAT: {
        Value value;
        if (!compute_stat(s->as.show_stat, st->tally, st->ntally, "tally",
                          s->line, &value, err)) {
            return false;
        }
        StrBuf text;
        sb_init(&text);
        value_text(&text, &value);
        sb_appendf(&st->out, "%s = %s\n", stat_name(s->as.show_stat), text.data);
        sb_free(&text);
        value_free(&value);
        return true;
    }
    case S_SHOW_HIST: {
        Value value;
        if (!eval_expr(st, s->as.hist_bins, &value, err)) return false;
        size_t bins = 0;
        bool ok = count_of(&value, s->line, "histogram bins", MAX_BINS, &bins, err);
        value_free(&value);
        if (!ok) return false;
        if (bins == 0) {
            aerr_set(err, s->line, "histogram bins must be at least 1");
            return false;
        }
        return histogram_lines(st->tally, st->ntally, bins, s->line, &st->out, err);
    }
    case S_LET: {
        Value value;
        if (!eval_expr(st, s->as.let.expr, &value, err)) return false;
        var_set(st, s->as.let.name, value);
        return true;
    }
    case S_ASSIGN: {
        if (!var_find(st, s->as.assign.name)) {
            aerr_set(err, s->line, "undefined variable '%s'", s->as.assign.name);
            return false;
        }
        Value value;
        if (!eval_expr(st, s->as.assign.expr, &value, err)) return false;
        var_set(st, s->as.assign.name, value);
        return true;
    }
    case S_IF: {
        Value value;
        if (!eval_expr(st, s->as.ifs.cond, &value, err)) return false;
        bool cond;
        bool ok = need_bool(&value, s->line, &cond, err);
        value_free(&value);
        if (!ok) return false;
        if (cond) return exec_block(st, s->as.ifs.then_body, s->as.ifs.nthen, err);
        return exec_block(st, s->as.ifs.else_body, s->as.ifs.nelse, err);
    }
    case S_REPEAT: {
        Value value;
        if (!eval_expr(st, s->as.repeat.count, &value, err)) return false;
        size_t iterations = 0;
        bool ok = count_of(&value, s->line, "repeat count", MAX_ITERATIONS,
                           &iterations, err);
        value_free(&value);
        if (!ok) return false;
        for (size_t i = 0; i < iterations; i++) {
            if (!exec_block(st, s->as.repeat.body, s->as.repeat.len, err)) return false;
        }
        return true;
    }
    }
    return false;
}

static bool exec_block(State *st, Stmt **body, size_t len, AError *err) {
    for (size_t i = 0; i < len; i++) {
        if (g_interrupted) {
            aerr_set(err, body[i]->line, "interrupted");
            return false;
        }
        if (!exec_stmt(st, body[i], err)) return false;
    }
    return true;
}

/* Parse + execute into an existing state. */
static bool execute_source(State *st, const char *source, AError *err) {
    Arena arena;
    arena_init(&arena);
    StmtVec program = {0};
    bool ok = parse_program(&arena, source, &program, err);
    if (ok) ok = exec_block(st, program.items, program.len, err);
    arena_free(&arena);
    return ok;
}

#ifdef AETHER_LIB
#include "aether.h"

AetherResult aether_run_source(const char *source) {
    AetherResult result;
    memset(&result, 0, sizeof(result));

    State st;
    state_init(&st);
    AError err;
    memset(&err, 0, sizeof(err));

    g_interrupted = 0;
    bool ok = source ? execute_source(&st, source, &err) : false;
    if (!source) aerr_set(&err, 1, "no source text");

    result.ok = ok ? 1 : 0;
    result.line = err.line;
    result.output = xstrdup(st.out.data ? st.out.data : "");
    result.error = xstrdup(ok ? "" : (err.msg[0] ? err.msg : "execution failed"));

    state_free(&st);
    g_interrupted = 0;
    return result;
}

void aether_result_free(AetherResult *result) {
    if (!result) return;
    free(result->output);
    free(result->error);
    result->output = NULL;
    result->error = NULL;
}

const char *aether_version(void) {
    return AETHER_VERSION;
}

void aether_interrupt(void) {
    on_sigint(0);
}
#endif /* AETHER_LIB */

#ifndef AETHER_LIB
/* ========================================================================== */
/* File and path helpers                                                      */
/* ========================================================================== */

static char g_exe_dir[PATH_MAX];

static void set_exe_dir_from_path(const char *path) {
    if (!path || !*path) return;
    char resolved[PATH_MAX];
    const char *use = path;
    char *real = realpath(path, NULL);
    if (real) {
        snprintf(resolved, sizeof(resolved), "%s", real);
        free(real);
        use = resolved;
    }
    snprintf(g_exe_dir, sizeof(g_exe_dir), "%s", use);
    char *slash = strrchr(g_exe_dir, '/');
    if (slash) *slash = '\0';
    else snprintf(g_exe_dir, sizeof(g_exe_dir), ".");
}

static void resolve_exe_dir(const char *argv0) {
#ifdef __APPLE__
    char buf[PATH_MAX];
    uint32_t size = (uint32_t)sizeof(buf);
    if (_NSGetExecutablePath(buf, &size) == 0) {
        set_exe_dir_from_path(buf);
        return;
    }
#elif defined(__linux__)
    char buf[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        set_exe_dir_from_path(buf);
        return;
    }
#endif
    set_exe_dir_from_path(argv0);
}

static char *read_stream(FILE *f, const char *label, AError *err) {
    StrBuf sb;
    sb_init(&sb);
    char chunk[8192];
    for (;;) {
        size_t n = fread(chunk, 1, sizeof(chunk), f);
        if (n > 0) sb_appendn(&sb, chunk, n);
        if (n < sizeof(chunk)) {
            if (ferror(f)) {
                aerr_set(err, 1, "cannot read '%s': %s", label, strerror(errno));
                sb_free(&sb);
                return NULL;
            }
            break;
        }
    }
    if (!sb.data) {
        sb_reserve(&sb, 0);
        sb.data[0] = '\0';
    }
    return sb.data;
}

static char *read_file_text(const char *path, AError *err) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        aerr_set(err, 1, "cannot read '%s': %s", path, strerror(errno));
        return NULL;
    }
    char *text = read_stream(f, path, err);
    fclose(f);
    return text;
}

static char *join_path(const char *dir, const char *name) {
    size_t a = strlen(dir);
    size_t b = strlen(name);
    bool slash = a > 0 && dir[a - 1] == '/';
    char *out = xmalloc(a + b + 2);
    memcpy(out, dir, a);
    size_t pos = a;
    if (!slash) out[pos++] = '/';
    memcpy(out + pos, name, b + 1);
    return out;
}

static char *resolve_input_path(const char *path) {
    if (path[0] == '/' || access(path, R_OK) == 0) return xstrdup(path);
    if (g_exe_dir[0]) {
        char *candidate = join_path(g_exe_dir, path);
        if (access(candidate, R_OK) == 0) return candidate;
        free(candidate);
    }
    return xstrdup(path);
}

/* ========================================================================== */
/* REPL                                                                       */
/* ========================================================================== */

static bool use_color(void) {
    const char *no = getenv("NO_COLOR");
    if (no && *no) return false;
    const char *term = getenv("TERM");
    if (!term || strcmp(term, "dumb") == 0) return false;
    return isatty(STDOUT_FILENO) && isatty(STDIN_FILENO);
}

static const char *c_prompt(bool on) { return on ? "\033[38;5;213m" : ""; }
static const char *c_dim(bool on) { return on ? "\033[38;5;245m" : ""; }
static const char *c_err(bool on) { return on ? "\033[38;5;203m" : ""; }
static const char *c_reset(bool on) { return on ? "\033[0m" : ""; }

static const char *DEMO_SOURCE =
    "seed 42\n"
    "\n"
    "sample 1000 {\n"
    "  tally bernoulli(0.5)\n"
    "}\n"
    "\n"
    "show mean\n"
    "show stddev\n"
    "show count\n"
    "show histogram(2)\n";

static void repl_help(void) {
    puts("Commands");
    puts("  :help              show this help");
    puts("  :demo              run a self-contained coin-flip demo");
    puts("  :run <file.aet>    execute a file in the current session");
    puts("  :load <file.aet>   alias for :run");
    puts("  :examples          list .aet files in ./examples or next to the binary");
    puts("  :vars              list variables in the session");
    puts("  :tally             report how many values are tallied");
    puts("  :clear             empty the tally (keeps variables and seed)");
    puts("  :reset             reset variables, tally and seed");
    puts("  :seed <n>          reseed the generator");
    puts("  :abort             discard a partially typed multi-line entry");
    puts("  :quit              leave the REPL");
    puts("");
    puts("Language");
    puts("  Statements are separated by newlines or ';'.  A block stays open until");
    puts("  its braces balance, so sample/if/repeat can span several lines.");
    puts("  Use ':demo' for a complete example; ':help' lists the commands.");
}

/* Terminal line editors and function keys send ANSI escape sequences.  The
 * REPL has no readline history, so drop those sequences instead of letting an
 * arrow key turn into a stray "[" that opens a continuation block. */
static bool strip_terminal_escapes(char *line) {
    bool had_escape = false;
    char *src = line;
    char *dst = line;
    while (*src) {
        unsigned char c = (unsigned char)*src;
        if (c == 0x1b) {
            had_escape = true;
            if (src[1] == '[') {
                src += 2;
                while (*src && !((unsigned char)*src >= 0x40 && (unsigned char)*src <= 0x7e)) src++;
                if (*src) src++;
            } else if (src[1] == 'O') {
                src += 2;
                if (*src) src++;
            } else {
                src++;
            }
            continue;
        }
        *dst++ = *src++;
    }
    *dst = '\0';
    return had_escape;
}

static bool line_is_blank(const char *line) {
    for (const char *p = line; *p; p++) {
        if (!isspace((unsigned char)*p)) return false;
    }
    return true;
}

static char *trim_line(char *line) {
    while (*line && isspace((unsigned char)*line)) line++;
    size_t n = strlen(line);
    while (n > 0 && isspace((unsigned char)line[n - 1])) line[--n] = '\0';
    return line;
}

/* Decide whether the buffered text forms a complete entry.  This is a lexical
 * check (braces, brackets, parentheses, strings, comments and trailing
 * operators), not a parse; parse errors are reported by the parser. */
static bool input_complete(const char *s) {
    int braces = 0;
    int parens = 0;
    int brackets = 0;
    bool in_string = false;
    bool escaped = false;
    bool in_comment = false;
    char last = '\0';

    for (const char *p = s; *p; p++) {
        char c = *p;
        if (in_comment) {
            if (c == '\n') in_comment = false;
            continue;
        }
        if (in_string) {
            if (escaped) escaped = false;
            else if (c == '\\') escaped = true;
            else if (c == '"') in_string = false;
            continue;
        }
        if (c == '#') {
            in_comment = true;
            continue;
        }
        if (c == '"') {
            in_string = true;
            last = c;
            continue;
        }
        if (c == '{') braces++;
        else if (c == '}') braces--;
        else if (c == '(') parens++;
        else if (c == ')') parens--;
        else if (c == '[') brackets++;
        else if (c == ']') brackets--;
        if (!isspace((unsigned char)c)) last = c;
    }

    if (in_string || braces > 0 || parens > 0 || brackets > 0) return false;
    switch (last) {
    case '+': case '-': case '*': case '/': case '%': case '^':
    case '=': case '<': case '>': case '!': case '&': case '|':
    case ',': case '(': case '[':
        return false;
    default:
        return true;
    }
}

static void repl_print_error(const AError *err, bool color) {
    fprintf(stderr, "%sAether error [line %d]: %s%s\n",
            c_err(color), err->line, err->msg, c_reset(color));
}

static void repl_submit(State *st, StrBuf *pending, bool color) {
    g_interrupted = 0;
    AError err;
    memset(&err, 0, sizeof(err));
    Arena arena;
    arena_init(&arena);
    StmtVec program = {0};
    bool ok = parse_program(&arena, pending->data, &program, &err);
    if (!ok) {
        repl_print_error(&err, color);
    } else {
        bool ran = exec_block(st, program.items, program.len, &err);
        if (st->out.len) {
            fwrite(st->out.data, 1, st->out.len, stdout);
            fflush(stdout);
            sb_clear(&st->out);
        }
        if (!ran) repl_print_error(&err, color);
    }
    arena_free(&arena);
    pending->len = 0;
    if (pending->data) pending->data[0] = '\0';
    g_interrupted = 0;
}

static void repl_run_demo(bool color) {
    (void)color;
    g_interrupted = 0;
    State st;
    state_init(&st);
    AError err;
    memset(&err, 0, sizeof(err));
    bool ok = execute_source(&st, DEMO_SOURCE, &err);
    if (st.out.len) {
        fwrite(st.out.data, 1, st.out.len, stdout);
        fflush(stdout);
    }
    if (!ok) repl_print_error(&err, use_color());
    state_free(&st);
    g_interrupted = 0;
}

static void repl_list_examples(void) {
    char candidates[10][PATH_MAX];
    int ncand = 0;
    snprintf(candidates[ncand++], PATH_MAX, "%s", "examples");
    snprintf(candidates[ncand++], PATH_MAX, "%s", "示例");
    snprintf(candidates[ncand++], PATH_MAX, "%s", "后端语言/示例");
    if (g_exe_dir[0]) {
        static const char *rels[] = {
            "examples", "示例", "../../示例", "../../../后端语言/示例", NULL
        };
        for (int i = 0; rels[i] && ncand < 10; i++) {
            char *joined = join_path(g_exe_dir, rels[i]);
            if (joined) {
                snprintf(candidates[ncand++], PATH_MAX, "%s", joined);
                free(joined);
            }
        }
    }

    for (int c = 0; c < ncand; c++) {
        DIR *dir = opendir(candidates[c]);
        if (!dir) continue;
        char **names = NULL;
        size_t count = 0;
        size_t cap = 0;
        struct dirent *ent;
        while ((ent = readdir(dir)) != NULL) {
            size_t n = strlen(ent->d_name);
            if (n < 5 || strcmp(ent->d_name + n - 4, ".aet") != 0) continue;
            if (count == cap) {
                cap = cap ? cap * 2 : 16;
                names = xrealloc(names, cap * sizeof(char *));
            }
            names[count++] = xstrdup(ent->d_name);
        }
        closedir(dir);
        if (count == 0) {
            free(names);
            continue;
        }
        for (size_t i = 0; i < count; i++) {
            for (size_t j = i + 1; j < count; j++) {
                if (strcmp(names[i], names[j]) > 0) {
                    char *tmp = names[i];
                    names[i] = names[j];
                    names[j] = tmp;
                }
            }
        }
        printf("examples in %s\n", candidates[c]);
        for (size_t i = 0; i < count; i++) {
            printf("  %s\n", names[i]);
            free(names[i]);
        }
        free(names);
        return;
    }
    puts("No examples/ or 示例/ directory found.");
    puts("Use ':demo' for a built-in program.");
}

static void repl_print_vars(State *st) {
    if (st->nvars == 0) {
        puts("No variables in this session.");
        return;
    }
    for (size_t i = 0; i < st->nvars; i++) {
        StrBuf text;
        sb_init(&text);
        value_text(&text, &st->vars[i].value);
        printf("  %s = %s\n", st->vars[i].name, text.data ? text.data : "");
        sb_free(&text);
    }
}

static bool repl_command(State *st, const char *line, bool color) {
    char *copy = xstrdup(line);
    char *cmd = trim_line(copy);
    bool quit = false;

    if (strcmp(cmd, ":help") == 0 || strcmp(cmd, ":h") == 0 || strcmp(cmd, "?") == 0) {
        repl_help();
    } else if (strcmp(cmd, ":quit") == 0 || strcmp(cmd, ":q") == 0 ||
               strcmp(cmd, ":exit") == 0) {
        quit = true;
    } else if (strcmp(cmd, ":demo") == 0) {
        repl_run_demo(color);
    } else if (strcmp(cmd, ":reset") == 0) {
        state_reset(st);
        puts("Session reset: seed 1, no variables, empty tally.");
    } else if (strcmp(cmd, ":clear") == 0) {
        size_t n = st->ntally;
        state_clear_tally(st);
        printf("Cleared %zu tallied value%s.\n", n, n == 1 ? "" : "s");
    } else if (strcmp(cmd, ":vars") == 0) {
        repl_print_vars(st);
    } else if (strcmp(cmd, ":tally") == 0) {
        if (st->ntally == 0) puts("Tally is empty.");
        else printf("Tally has %zu value%s.\n", st->ntally,
                    st->ntally == 1 ? "" : "s");
    } else if (strcmp(cmd, ":examples") == 0) {
        repl_list_examples();
    } else if (strcmp(cmd, ":version") == 0) {
        printf("Aether %s (C11)\n", AETHER_VERSION);
    } else if (strcmp(cmd, ":abort") == 0) {
        puts("Nothing to abort.");
    } else if (strcmp(cmd, ":run") == 0 || strcmp(cmd, ":load") == 0) {
        puts("Usage: :run <file.aet>");
    } else if (strcmp(cmd, ":seed") == 0) {
        puts("Usage: :seed <n>");
    } else if (strncmp(cmd, ":run ", 5) == 0 || strncmp(cmd, ":load ", 6) == 0) {
        char *arg = cmd + (cmd[1] == 'r' ? 5 : 6);
        arg = trim_line(arg);
        if (!*arg) {
            puts("Usage: :run <file.aet>");
        } else {
            char *path = resolve_input_path(arg);
            AError err;
            memset(&err, 0, sizeof(err));
            char *source = read_file_text(path, &err);
            if (!source) {
                repl_print_error(&err, color);
            } else {
                g_interrupted = 0;
                bool ok = execute_source(st, source, &err);
                if (st->out.len) {
                    fwrite(st->out.data, 1, st->out.len, stdout);
                    fflush(stdout);
                    sb_clear(&st->out);
                }
                if (!ok) repl_print_error(&err, color);
                free(source);
            }
            free(path);
        }
    } else if (strncmp(cmd, ":seed ", 6) == 0) {
        char *arg = trim_line(cmd + 6);
        char source[256];
        snprintf(source, sizeof(source), "seed %s", arg);
        g_interrupted = 0;
        AError err;
        memset(&err, 0, sizeof(err));
        if (!execute_source(st, source, &err)) repl_print_error(&err, color);
    } else if (cmd[0] == ':') {
        printf("Unknown command '%s'. Type :help for the command list.\n", cmd);
    } else {
        printf("Not a command: '%s'\n", cmd);
    }

    free(copy);
    return quit;
}

static int repl(void) {
    bool color = use_color();
    printf("%sAether %s%s — probabilistic sampling language (pure C11)\n",
           c_prompt(color), AETHER_VERSION, c_reset(color));
    printf("%sType :help for commands, :demo for a sample run, :quit to exit.%s\n",
           c_dim(color), c_reset(color));
    char cwd[PATH_MAX];
    if (!getcwd(cwd, sizeof(cwd))) snprintf(cwd, sizeof(cwd), ".");
    printf("%sWorking directory: %s%s\n\n", c_dim(color), cwd, c_reset(color));

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_sigint;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, NULL);

    State st;
    state_init(&st);
    StrBuf pending;
    sb_init(&pending);
    char *line = NULL;
    size_t cap = 0;
    int status = 0;

    for (;;) {
        const char *prompt = pending.len ? "... " : "aether> ";
        printf("%s%s%s", c_prompt(color), prompt, c_reset(color));
        fflush(stdout);

        errno = 0;
        ssize_t n = getline(&line, &cap, stdin);
        if (n < 0) {
            if (errno == EINTR) {
                clearerr(stdin);
                g_interrupted = 0;
                pending.len = 0;
                if (pending.data) pending.data[0] = '\0';
                putchar('\n');
                continue;
            }
            putchar('\n');
            break;
        }
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';

        bool had_escape = strip_terminal_escapes(line);
        if (had_escape && line[0] == '\0') continue;

        if (pending.len == 0) {
            char *trimmed = trim_line(line);
            if (*trimmed == '\0') continue;
            if (*trimmed == ':') {
                if (repl_command(&st, trimmed, color)) break;
                continue;
            }
            if (strcmp(trimmed, "?") == 0) {
                repl_help();
                continue;
            }
            sb_appendn(&pending, trimmed, strlen(trimmed));
        } else {
            if (strcmp(line, ":abort") == 0) {
                pending.len = 0;
                if (pending.data) pending.data[0] = '\0';
                puts("Aborted.");
                continue;
            }
            if (strcmp(line, ":quit") == 0 || strcmp(line, ":q") == 0 ||
                strcmp(line, ":exit") == 0) {
                break;
            }
            if (line_is_blank(line)) {
                if (input_complete(pending.data)) {
                    repl_submit(&st, &pending, color);
                } else {
                    sb_putc(&pending, '\n');
                }
                continue;
            }
            sb_putc(&pending, '\n');
            sb_append(&pending, line);
        }

        if (input_complete(pending.data)) {
            repl_submit(&st, &pending, color);
        }
    }

    free(line);
    sb_free(&pending);
    state_free(&st);
    return status;
}

/* ========================================================================== */
/* CLI                                                                        */
/* ========================================================================== */

static void print_usage(void) {
    printf("Aether %s — probabilistic sampling language (pure C11)\n", AETHER_VERSION);
    printf("\n");
    printf("Usage:\n");
    printf("  aether                     start the interactive REPL\n");
    printf("  aether repl                start the interactive REPL\n");
    printf("  aether run <file.aet>      execute a source file\n");
    printf("  aether <file.aet>          execute a source file\n");
    printf("  aether eval '<source>'     execute inline source\n");
    printf("  aether -                   execute source from standard input\n");
    printf("  aether --help              show this help\n");
    printf("  aether --version           show the version\n");
    printf("\n");
    printf("Double-clicking the executable starts the REPL in a terminal.\n");
}

static int run_source_fresh(const char *source, bool echo_output) {
    State st;
    state_init(&st);
    AError err;
    memset(&err, 0, sizeof(err));
    g_interrupted = 0;
    bool ok = execute_source(&st, source, &err);
    if (echo_output && st.out.len) {
        fwrite(st.out.data, 1, st.out.len, stdout);
        fflush(stdout);
    }
    if (!ok) print_error(&err);
    int status = ok ? 0 : 1;
    if (g_interrupted) status = 130;
    state_free(&st);
    return status;
}

static int run_file(const char *path) {
    AError err;
    memset(&err, 0, sizeof(err));
    char *resolved = resolve_input_path(path);
    char *source = read_file_text(resolved, &err);
    free(resolved);
    if (!source) {
        print_error(&err);
        return 1;
    }
    int status = run_source_fresh(source, true);
    free(source);
    return status;
}

static int run_stdin(void) {
    AError err;
    memset(&err, 0, sizeof(err));
    char *source = read_stream(stdin, "<stdin>", &err);
    if (!source) {
        print_error(&err);
        return 1;
    }
    int status = run_source_fresh(source, true);
    free(source);
    return status;
}

int main(int argc, char **argv) {
    resolve_exe_dir(argv[0]);

    if (argc <= 1) {
        if (isatty(STDIN_FILENO) && isatty(STDOUT_FILENO)) return repl();
        return run_stdin();
    }

    const char *cmd = argv[1];

    if (strcmp(cmd, "--help") == 0 || strcmp(cmd, "-h") == 0 ||
        strcmp(cmd, "help") == 0) {
        print_usage();
        return 0;
    }
    if (strcmp(cmd, "--version") == 0 || strcmp(cmd, "-V") == 0 ||
        strcmp(cmd, "version") == 0) {
        printf("Aether %s (C11)\n", AETHER_VERSION);
        return 0;
    }
    if (strcmp(cmd, "repl") == 0 || strcmp(cmd, "-i") == 0) return repl();
    if (strcmp(cmd, "-") == 0) return run_stdin();

    if (strcmp(cmd, "run") == 0) {
        if (argc < 3) {
            fputs("Aether error [line 1]: 'run' expects a file path\n", stderr);
            return 1;
        }
        return run_file(argv[2]);
    }
    if (strcmp(cmd, "eval") == 0) {
        if (argc < 3) {
            fputs("Aether error [line 1]: 'eval' expects a source string\n", stderr);
            return 1;
        }
        return run_source_fresh(argv[2], true);
    }

    if (cmd[0] != '-') return run_file(cmd);

    fprintf(stderr, "Aether error [line 1]: unknown command '%s'\n", cmd);
    print_usage();
    return 1;
}

#endif /* AETHER_LIB */
