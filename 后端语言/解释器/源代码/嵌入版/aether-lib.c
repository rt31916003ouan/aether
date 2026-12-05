/*
 * 嵌入版入口。完整实现仍在 ../完整版/aether.c，本文件只改变编译开关，
 * 去掉 REPL 与命令行，保留词法、语法、求值和统计。
 *
 * 构建：
 *     cc -std=c11 -O2 -DAETHER_LIB -I. -c aether-lib.c -o aether-lib.o
 */
#define AETHER_LIB 1
#include "../完整版/aether.c"
