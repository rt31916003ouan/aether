# AetherUI 解析器（C 版）

这个目录只有一个职责：把 `.aetui` 文本变成 `AetuiDoc`。它不画界面，也算不了版式。

## 文件

| 文件 | 作用 |
|---|---|
| `aetui.h` | `AetuiDoc`、`AetuiView`、`AetuiNode`、`AetuiProp`、`AetuiError` |
| `aetui.c` | 词法、行导向语法、节点属性、释放 |
| `aetui-check.c` | 只解析并打印摘要的 CLI |
| `Makefile` | 构建 `../../可执行程序/aetui-check` |

## 构建

```bash
make -C 前端语言/解释器/c版
```

或者：

```bash
cc -std=c11 -O2 -Wall -Wextra -o aetui-check aetui.c aetui-check.c
```

## 校验器

```bash
aetui-check 文件.aetui
```

成功：

```
ok 文件.aetui
窗口: 标题 (104 列 x 36 行)
视图: 4
  1. workbench  "工作台"  顶层节点 1
  ...
颜色: 18
窗口框架节点: 3
节点合计: 170
```

失败：

```
文件.aetui:12: 未知节点 'foo'
```

退出码：成功 0，解析失败 1，参数错误 2。

## 在别的 C 程序里使用

```c
#include "aetui.h"

AetuiError err;
AetuiDoc *doc = aetui_load("ui.aetui", &err);
if (!doc) {
    fprintf(stderr, "%s:%d: %s\n", "ui.aetui", err.line, err.message);
    return 1;
}

printf("%s: %d 个视图\n", doc->title, doc->nviews);
aetui_free(doc);
```

`aetui_load` 读文件；`aetui_parse` 直接解析内存里的文本。`doc->source` 保留原文，
浏览器用它显示“界面语言”视图。

读取属性：

```c
const char *size = aetui_prop(&doc->views[0].nodes[0], "size");
```

找不到返回 `NULL`。属性值是字符串，数字由版式解释。

## 约束

- 第一条有效语句必须是 `aether-ui 1`。
- 节点和属性是白名单；拼错会报错。
- 每条节点一行；字符串双引号；注释 `//`。
- 一个块最多 512 个节点，一个节点最多 24 个属性。
- 解析器不检查颜色名是否存在，也不检查 `action` 是否被宿主支持。

这些约束让错误尽早暴露，同时把“怎么画”留给浏览器。
