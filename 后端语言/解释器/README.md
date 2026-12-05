# 解释器

这个目录只放 Aether 解释器的可执行文件和源码，不放界面、不放示例。

## 可执行程序

| 文件 | 来源 | 说明 |
|---|---|---|
| `可执行程序/aether` | `源代码/完整版/aether.c` | 正式解释器，带 REPL、CLI、`:examples` |
| `可执行程序/aether-mini` | `源代码/精简版/aether-mini.c` | 教学版，只有 `run` / `eval` / stdin |

两个都是 macOS arm64 二进制。在别的平台重新构建：

```bash
make -C 源代码/完整版
make -C 源代码/精简版
```

## 源码目录

### 完整版

`源代码/完整版/aether.c` 是唯一需要维护的正式实现。它包含：

- 词法、递归下降解析器、Arena；
- 值、全局变量、tally；
- SplitMix64、五个分布、统计、直方图；
- REPL、命令、文件路径解析、CLI。

编译命令：

```bash
cc -std=c11 -O2 -Wall -Wextra -o aether aether.c -lm
```

### 嵌入版

`源代码/嵌入版/` 不复制实现，只提供编译开关和头文件：

- `aether-lib.c`：`#define AETHER_LIB` 后包含完整版。
- `aether.h`：`AetherResult`、`aether_run_source`、`aether_result_free`、
  `aether_interrupt`、`aether_version`。

用法：

```c
#include "aether.h"

AetherResult r = aether_run_source("seed 1\nsample 5 { tally 1 }\nshow count\n");
if (r.ok) fputs(r.output, stdout);
else fprintf(stderr, "第 %d 行：%s\n", r.line, r.error);
aether_result_free(&r);
```

编译：

```bash
cc -std=c11 -O2 -DAETHER_LIB -I嵌入版 你的程序.c 嵌入版/aether-lib.c -lm
```

每次调用 `aether_run_source` 都从全新会话开始：种子 1、无变量、空 tally。浏览器
正是这样做的，所以切换示例不会带上一次的状态。

### 精简版

`源代码/精简版/aether-mini.c` 是给读代码的人准备的。它保留了完整语言的核心，
但去掉了 REPL、文件搜索、嵌入接口和大部分内存释放。注释比完整版多，适合对照
[从零学会 Aether](../文档/01-从零学会Aether.md) 的章节阅读。

它和完整版在示例范围内输出一致；`%.6g` 和完整版的自定义数字格式在极大/极小数
上会有差别。正式使用请选完整版。

## 为什么没有别的语言版本

这个项目的目标是让解释器本身不依赖宿主语言运行时。用 Rust、Python 或 JavaScript
再写一遍，会引入第二套工具链和运行时，和“单文件 C11、只链接 libSystem”的目标冲突。
所以这里只有 C 版本，源码分成完整、嵌入、精简三种用途，而不是三种语言。
