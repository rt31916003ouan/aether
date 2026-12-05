/*
 * AetherUI 版式计算实现。
 *
 * 规则与文档一致：
 *   size fill   分掉主方向剩余空间
 *   size auto   使用内容固有尺寸
 *   size N      固定 N 格
 *   size N%     父内容区的 N%
 *   grow        多个 fill 子节点的权重
 *   pad         1、2 或 4 个数，按上/右/下/左解释
 *   border      有该属性就画一圈边框，占 1 格
 *
 * 行（row）的主方向是水平，列（column、frame）的主方向是垂直。
 * 子节点在交叉轴上默认填满父内容区，可用 w/h 覆盖。
 */
#include "layout.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int is_container(const char *kind) {
    return strcmp(kind, "row") == 0 || strcmp(kind, "column") == 0 ||
           strcmp(kind, "frame") == 0;
}

static int prop_int(const AetuiNode *node, const char *key, int fallback) {
    const char *v = aetui_prop(node, key);
    if (!v || !*v) return fallback;
    char *end = NULL;
    long n = strtol(v, &end, 10);
    if (!end || *end != '\0') return fallback;
    return (int)n;
}

static int clamp_int(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

typedef struct {
    int top;
    int right;
    int bottom;
    int left;
} Padding;

static Padding prop_padding(const AetuiNode *node) {
    Padding p = {0, 0, 0, 0};
    const char *v = aetui_prop(node, "pad");
    if (!v) return p;
    int n[4] = {0, 0, 0, 0};
    int count = 0;
    const char *s = v;
    while (*s && count < 4) {
        char *end = NULL;
        long x = strtol(s, &end, 10);
        if (end == s) break;
        n[count++] = (int)x;
        s = end;
        while (*s == ' ') s++;
    }
    if (count == 1) {
        p.top = p.right = p.bottom = p.left = n[0];
    } else if (count == 2) {
        p.top = p.bottom = n[0];
        p.left = p.right = n[1];
    } else if (count >= 4) {
        p.top = n[0];
        p.right = n[1];
        p.bottom = n[2];
        p.left = n[3];
    }
    p.top = clamp_int(p.top, 0, 40);
    p.right = clamp_int(p.right, 0, 40);
    p.bottom = clamp_int(p.bottom, 0, 40);
    p.left = clamp_int(p.left, 0, 40);
    return p;
}

int layout_text_width(const char *text) {
    if (!text) return 0;
    int width = 0;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        unsigned int cp = *p;
        int bytes = 1;
        if (cp < 0x80) {
            /* ASCII */
        } else if ((cp & 0xE0) == 0xC0) {
            cp &= 0x1F;
            bytes = 2;
        } else if ((cp & 0xF0) == 0xE0) {
            cp &= 0x0F;
            bytes = 3;
        } else if ((cp & 0xF8) == 0xF0) {
            cp &= 0x07;
            bytes = 4;
        } else {
            p++;
            width += 1;
            continue;
        }
        for (int i = 1; i < bytes; i++) {
            if (!p[i]) {
                bytes = i;
                break;
            }
            cp = (cp << 6) | (p[i] & 0x3F);
        }
        p += bytes;
        if (cp == 0) continue;
        if (cp < 32) continue;
        if ((cp >= 0x1100 && cp <= 0x115F) ||
            (cp >= 0x2E80 && cp <= 0xA4CF) ||
            (cp >= 0xAC00 && cp <= 0xD7A3) ||
            (cp >= 0xF900 && cp <= 0xFAFF) ||
            (cp >= 0xFE30 && cp <= 0xFE4F) ||
            (cp >= 0xFF00 && cp <= 0xFF60) ||
            (cp >= 0xFFE0 && cp <= 0xFFE6) ||
            (cp >= 0x1F300 && cp <= 0x1FAFF) ||
            (cp >= 0x20000 && cp <= 0x3FFFD)) {
            width += 2;
        } else if ((cp >= 0x0300 && cp <= 0x036F) ||
                   (cp >= 0x1AB0 && cp <= 0x1AFF) ||
                   (cp >= 0x20D0 && cp <= 0x20FF)) {
            /* 组合符不占格 */
        } else {
            width += 1;
        }
    }
    return width;
}

typedef enum {
    SIZE_AUTO,
    SIZE_FILL,
    SIZE_CELLS,
    SIZE_PERCENT
} SizeKind;

typedef struct {
    SizeKind kind;
    int value;
} SizeSpec;

static SizeSpec parse_size(const char *v) {
    SizeSpec s = {SIZE_AUTO, 0};
    if (!v || !*v) return s;
    if (strcmp(v, "auto") == 0) return s;
    if (strcmp(v, "fill") == 0) {
        s.kind = SIZE_FILL;
        return s;
    }
    char *end = NULL;
    long n = strtol(v, &end, 10);
    if (end == v) return s;
    if (*end == '%') {
        s.kind = SIZE_PERCENT;
        s.value = clamp_int((int)n, 0, 100);
    } else if (*end == '\0') {
        s.kind = SIZE_CELLS;
        s.value = clamp_int((int)n, 0, 400);
    }
    return s;
}

static int node_text_width(const AetuiNode *node) {
    const char *text = aetui_prop(node, "text");
    if (!text) {
        const char *dyn = aetui_prop(node, "dyn");
        if (dyn) return 14;
        return 0;
    }
    return layout_text_width(text);
}

static int intrinsic_main(const AetuiNode *node, int horizontal);

static int intrinsic_container(const AetuiNode *node, int horizontal) {
    int gap = prop_int(node, "gap", 0);
    int total = 0;
    for (int i = 0; i < node->nchildren; i++) {
        total += intrinsic_main(&node->children[i], horizontal);
        if (i) total += gap;
    }
    int border = aetui_prop(node, "border") ? 2 : 0;
    Padding pad = prop_padding(node);
    if (horizontal) total += border + pad.left + pad.right;
    else total += border + pad.top + pad.bottom;
    return total;
}

static int intrinsic_main(const AetuiNode *node, int horizontal) {
    if (is_container(node->kind)) return intrinsic_container(node, horizontal);

    const char *kind = node->kind;
    int w = 0;
    int h = 1;
    if (strcmp(kind, "label") == 0) {
        w = node_text_width(node);
        h = 1;
    } else if (strcmp(kind, "button") == 0 || strcmp(kind, "nav") == 0) {
        w = node_text_width(node) + 4;
        h = 1;
    } else if (strcmp(kind, "rule") == 0) {
        w = 1;
        h = 1;
    } else if (strcmp(kind, "spacer") == 0) {
        w = 0;
        h = 0;
    } else if (strcmp(kind, "lights") == 0) {
        w = 4;
        h = 1;
    } else if (strcmp(kind, "lamp") == 0) {
        w = 1;
        h = 1;
    } else if (strcmp(kind, "tabs") == 0) {
        w = 28;
        h = 1;
    } else if (strcmp(kind, "address") == 0) {
        w = 20;
        h = 1;
    } else if (strcmp(kind, "chips") == 0) {
        w = 20;
        h = 3;
    } else if (strcmp(kind, "bins") == 0) {
        w = 12;
        h = 4;
    } else if (strcmp(kind, "list") == 0) {
        w = 12;
        h = 4;
    } else {
        w = 12;
        h = 4;
    }

    if (horizontal) {
        SizeSpec hs = parse_size(aetui_prop(node, "w"));
        if (hs.kind == SIZE_CELLS) return hs.value;
        return w;
    }
    SizeSpec hs = parse_size(aetui_prop(node, "h"));
    if (hs.kind == SIZE_CELLS) return hs.value;
    return h;
}

int layout_measure_height(const AetuiNode *nodes, int count, int gap) {
    int total = 0;
    for (int i = 0; i < count; i++) {
        SizeSpec s = parse_size(aetui_prop(&nodes[i], "size"));
        int h;
        if (s.kind == SIZE_CELLS) h = s.value;
        else h = intrinsic_main(&nodes[i], 0);
        total += h;
        if (i) total += gap;
    }
    return total;
}

static int explicit_cross(const AetuiNode *node, int horizontal, int cross_avail) {
    /* 行里的子节点用 h 指定高度，列里的子节点用 w 指定宽度。 */
    const char *key = horizontal ? "h" : "w";
    SizeSpec s = parse_size(aetui_prop(node, key));
    if (s.kind == SIZE_CELLS) return clamp_int(s.value, 0, cross_avail);
    if (s.kind == SIZE_PERCENT) return clamp_int(cross_avail * s.value / 100, 0, cross_avail);
    return cross_avail;
}

static LayoutRect clip_to(LayoutRect r, LayoutRect box) {
    int x0 = r.x < box.x ? box.x : r.x;
    int y0 = r.y < box.y ? box.y : r.y;
    int x1 = r.x + r.w;
    int y1 = r.y + r.h;
    int bx1 = box.x + box.w;
    int by1 = box.y + box.h;
    if (x1 > bx1) x1 = bx1;
    if (y1 > by1) y1 = by1;
    if (x1 < x0) x1 = x0;
    if (y1 < y0) y1 = y0;
    LayoutRect out = {x0, y0, x1 - x0, y1 - y0};
    return out;
}

LayoutNode *layout_children(const AetuiNode *nodes, int count, LayoutRect rect,
                            int horizontal, int gap) {
    LayoutNode *root = calloc(1, sizeof(LayoutNode));
    if (!root) return NULL;
    root->node = NULL;
    root->rect = rect;
    root->inner = rect;
    if (count <= 0) return root;

    root->children = calloc((size_t)count, sizeof(LayoutNode));
    if (!root->children) {
        free(root);
        return NULL;
    }
    root->nchildren = count;

    int avail = horizontal ? rect.w : rect.h;
    if (avail < 0) avail = 0;
    int cross_avail = horizontal ? rect.h : rect.w;
    if (cross_avail < 0) cross_avail = 0;

    int total_gap = count > 1 ? gap * (count - 1) : 0;
    int *main_size = calloc((size_t)count, sizeof(int));
    int *weight = calloc((size_t)count, sizeof(int));
    int fixed_total = 0;
    int auto_total = 0;
    int fill_total = 0;
    int weight_total = 0;

    for (int i = 0; i < count; i++) {
        const AetuiNode *n = &nodes[i];
        SizeSpec s = parse_size(aetui_prop(n, "size"));
        int grow = prop_int(n, "grow", 1);
        if (grow < 1) grow = 1;
        int size = 0;
        if (s.kind == SIZE_CELLS) {
            size = clamp_int(s.value, 0, avail);
            fixed_total += size;
        } else if (s.kind == SIZE_PERCENT) {
            size = clamp_int(avail * s.value / 100, 0, avail);
            fixed_total += size;
        } else if (s.kind == SIZE_FILL) {
            weight[i] = grow;
            weight_total += grow;
            fill_total++;
        } else {
            size = intrinsic_main(n, horizontal);
            if (size < 0) size = 0;
            auto_total += size;
        }
        main_size[i] = size;
    }

    int used = fixed_total + auto_total + total_gap;
    int remaining = avail - used;

    if (remaining < 0 && auto_total > 0) {
        /* 空间不够时先压缩 auto，按比例向下取整。 */
        int keep = avail - total_gap - fixed_total;
        if (keep < 0) keep = 0;
        for (int i = 0; i < count; i++) {
            SizeSpec s = parse_size(aetui_prop(&nodes[i], "size"));
            if (s.kind == SIZE_AUTO) {
                int shrunk = auto_total > 0 ? (int)((long)main_size[i] * keep / auto_total) : 0;
                main_size[i] = shrunk;
            }
        }
        remaining = 0;
    }

    if (remaining < 0) remaining = 0;

    if (fill_total > 0 && weight_total > 0) {
        int given = 0;
        int last = -1;
        for (int i = 0; i < count; i++) {
            if (weight[i] > 0) {
                int part = (int)((long)remaining * weight[i] / weight_total);
                main_size[i] = part;
                given += part;
                last = i;
            }
        }
        if (last >= 0) main_size[last] += remaining - given;
    }

    int pos = horizontal ? rect.x : rect.y;
    for (int i = 0; i < count; i++) {
        int m = main_size[i];
        if (m < 0) m = 0;
        int c = explicit_cross(&nodes[i], horizontal, cross_avail);
        if (c < 0) c = 0;
        LayoutRect child_rect;
        if (horizontal) {
            child_rect.x = pos;
            child_rect.y = rect.y;
            child_rect.w = m;
            child_rect.h = c;
        } else {
            child_rect.x = rect.x;
            child_rect.y = pos;
            child_rect.w = c;
            child_rect.h = m;
        }
        child_rect = clip_to(child_rect, rect);
        const AetuiNode *n = &nodes[i];
        int border = aetui_prop(n, "border") ? 1 : 0;
        Padding pad = prop_padding(n);
        LayoutRect inner = child_rect;
        inner.x += border + pad.left;
        inner.y += border + pad.top;
        inner.w -= border * 2 + pad.left + pad.right;
        inner.h -= border * 2 + pad.top + pad.bottom;
        if (inner.w < 0) inner.w = 0;
        if (inner.h < 0) inner.h = 0;

        LayoutNode *child = &root->children[i];
        child->node = n;
        child->rect = child_rect;
        child->inner = inner;

        if (is_container(n->kind) && n->nchildren > 0) {
            int child_horizontal = strcmp(n->kind, "row") == 0;
            int child_gap = prop_int(n, "gap", 0);
            LayoutNode *sub = layout_children(n->children, n->nchildren, inner,
                                              child_horizontal, child_gap);
            if (sub) {
                child->children = sub->children;
                child->nchildren = sub->nchildren;
                sub->children = NULL;
                sub->nchildren = 0;
                layout_free(sub);
            }
        }
        pos += m + gap;
    }

    free(main_size);
    free(weight);
    return root;
}

static void free_child_arrays(LayoutNode *node) {
    for (int i = 0; i < node->nchildren; i++) {
        free_child_arrays(&node->children[i]);
    }
    free(node->children);
    node->children = NULL;
    node->nchildren = 0;
}

void layout_free(LayoutNode *root) {
    if (!root) return;
    free_child_arrays(root);
    free(root);
}
