/*
 * AetherUI 文档解析器。
 *
 * AetherUI 是 Aether 的前端描述语言，文件后缀 .aetui。它只描述界面结构，
 * 不参与数值计算。解析结果是纯 C 结构体，供校验工具和浏览器共用。
 */
#ifndef AETUI_H
#define AETUI_H

#include <stddef.h>

#define AETUI_PROP_MAX 24
#define AETUI_KIND_MAX 12

typedef struct {
    char *key;
    char *value;
} AetuiProp;

typedef struct AetuiNode {
    char kind[AETUI_KIND_MAX];
    AetuiProp props[AETUI_PROP_MAX];
    int nprops;
    struct AetuiNode *children;
    int nchildren;
} AetuiNode;

typedef struct {
    char *key;
    char *value;
} AetuiThemeEntry;

typedef struct {
    char *id;
    char *title;
    AetuiNode *nodes;
    int nnodes;
} AetuiView;

typedef struct {
    char *title;
    int cols;
    int rows;
    AetuiThemeEntry *theme;
    int ntheme;
    AetuiNode *chrome;
    int nchrome;
    AetuiView *views;
    int nviews;
    char *source;      /* 原始文本，浏览器用于显示 UI DSL */
    char *origin;      /* 文件路径或 "<text>" */
} AetuiDoc;

typedef struct {
    int line;
    char message[256];
} AetuiError;

/* 解析文本。text 会被复制，调用方仍负责释放自己的字符串。失败返回 NULL。 */
AetuiDoc *aetui_parse(const char *text, const char *origin, AetuiError *err);
AetuiDoc *aetui_load(const char *path, AetuiError *err);
void aetui_free(AetuiDoc *doc);

const char *aetui_prop(const AetuiNode *node, const char *key);
int aetui_count_doc_nodes(const AetuiDoc *doc);

#endif /* AETUI_H */
