/*
 * aetui-check：只解析、不渲染的 AetherUI 校验器。
 * 用法：aetui-check <文件.aetui>
 * 成功时打印视图、节点和颜色数量，失败时按行列出行号。
 */
#include "aetui.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc != 2) {
        fputs("用法: aetui-check <文件.aetui>\n", stderr);
        return 2;
    }
    AetuiError err;
    AetuiDoc *doc = aetui_load(argv[1], &err);
    if (!doc) {
        if (err.line > 0) fprintf(stderr, "%s:%d: %s\n", argv[1], err.line, err.message);
        else fprintf(stderr, "%s: %s\n", argv[1], err.message);
        return 1;
    }
    printf("ok %s\n", argv[1]);
    printf("窗口: %s (%d 列 x %d 行)\n", doc->title, doc->cols, doc->rows);
    printf("视图: %d\n", doc->nviews);
    for (int i = 0; i < doc->nviews; i++) {
        printf("  %d. %s  \"%s\"  顶层节点 %d\n", i + 1, doc->views[i].id,
               doc->views[i].title, doc->views[i].nnodes);
    }
    printf("颜色: %d\n", doc->ntheme);
    printf("窗口框架节点: %d\n", doc->nchrome);
    printf("节点合计: %d\n", aetui_count_doc_nodes(doc));
    aetui_free(doc);
    return 0;
}
