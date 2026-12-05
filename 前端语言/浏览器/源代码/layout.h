/*
 * AetherUI 版式计算。
 *
 * 输入是解析后的节点树和一个矩形，输出每个节点实际占用的字符格矩形。
 * 这里不画任何东西，也不认识颜色；渲染器拿到 LayoutNode 再逐格绘制。
 */
#ifndef AETHER_LAYOUT_H
#define AETHER_LAYOUT_H

#include "aetui.h"

typedef struct {
    int x;
    int y;
    int w;
    int h;
} LayoutRect;

typedef struct LayoutNode {
    const AetuiNode *node;   /* 合成根节点时为 NULL */
    LayoutRect rect;         /* 含边框与内边距 */
    LayoutRect inner;        /* 去掉边框与内边距后的内容区 */
    struct LayoutNode *children;
    int nchildren;
} LayoutNode;

/* 把 nodes 当成一个纵向或横向容器排进 rect。horizontal=0 表示纵向。 */
LayoutNode *layout_children(const AetuiNode *nodes, int count, LayoutRect rect,
                            int horizontal, int gap);

/* 释放整棵布局树。 */
void layout_free(LayoutNode *root);

/* 纵向排列这些节点需要多少行（用于顶部框架）。 */
int layout_measure_height(const AetuiNode *nodes, int count, int gap);

/* UTF-8 文本在终端里的显示宽度；供版式和裁剪共用。 */
int layout_text_width(const char *text);

#endif /* AETHER_LAYOUT_H */
