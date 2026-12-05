/*
 * Aether 解释器嵌入接口。
 *
 * 这里只暴露运行一段源码所需的最小接口，浏览器用它执行编辑器里的程序。
 * 使用时编译 ../完整版/aether.c，并定义 AETHER_LIB 与包含本目录：
 *
 *     cc -std=c11 -O2 -DAETHER_LIB -I嵌入版 ... ../完整版/aether.c
 */
#ifndef AETHER_H
#define AETHER_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct AetherResult {
    int ok;          /* 1 = 运行成功，0 = 词法/语法/运行期错误 */
    int line;        /* 出错行号；成功时为 0 */
    char *output;    /* malloc 分配的 stdout 文本，总是非 NULL */
    char *error;     /* malloc 分配的错误文本，成功时为空串 */
} AetherResult;

/* 在全新会话里执行 source（种子 1、无变量、空 tally）。 */
AetherResult aether_run_source(const char *source);

/* 释放 aether_run_source 返回的两个字符串。 */
void aether_result_free(AetherResult *result);

const char *aether_version(void);

/* 置中断标志，正在运行的 sample/repeat 会在下一轮退出。 */
void aether_interrupt(void);

#ifdef __cplusplus
}
#endif

#endif /* AETHER_H */
