/*
 * aether-browser 命令行入口。
 *
 *   aether-browser                 打开默认界面
 *   aether-browser 界面.aetui      打开指定界面
 *   aether-browser 程序.aet        打开界面并载入程序
 *   aether-browser --dump          输出一帧纯文本后退出（用于测试）
 */
#include "app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(void) {
    puts("Aether 浏览器 2.0");
    puts("");
    puts("用法:");
    puts("  aether-browser                    打开默认界面");
    puts("  aether-browser <界面.aetui>       打开指定界面");
    puts("  aether-browser <程序.aet>         打开界面并载入程序");
    puts("  aether-browser --dump             输出一帧纯文本后退出");
    puts("  aether-browser --ui <文件.aetui>  指定界面");
    puts("  aether-browser --run <文件.aet>   指定程序");
    puts("  aether-browser --view N           打开第 N 个视图（从 1 开始）");
    puts("  aether-browser --width N --height N   dump 尺寸");
    puts("  aether-browser --version");
    puts("");
    puts("交互键: Ctrl-R 运行, Ctrl-E 编辑, Ctrl-O 切换焦点, Tab 切视图,");
    puts("        PgUp/PgDn 滚动, : 命令, q 退出。");
}

int main(int argc, char **argv) {
    AppOptions opt;
    memset(&opt, 0, sizeof(opt));
    opt.width = 0;
    opt.height = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            usage();
            return 0;
        }
        if (strcmp(a, "--version") == 0 || strcmp(a, "-V") == 0) {
            printf("Aether 浏览器 2.0 (AetherUI 1)\n");
            return 0;
        }
        if (strcmp(a, "--dump") == 0) {
            opt.dump = 1;
            continue;
        }
        if (strcmp(a, "--ui") == 0 && i + 1 < argc) {
            opt.ui_path = argv[++i];
            continue;
        }
        if (strcmp(a, "--run") == 0 && i + 1 < argc) {
            opt.program_path = argv[++i];
            continue;
        }
        if (strcmp(a, "--view") == 0 && i + 1 < argc) {
            opt.view = atoi(argv[++i]) - 1;
            continue;
        }
        if (strcmp(a, "--width") == 0 && i + 1 < argc) {
            opt.width = atoi(argv[++i]);
            continue;
        }
        if (strcmp(a, "--height") == 0 && i + 1 < argc) {
            opt.height = atoi(argv[++i]);
            continue;
        }
        if (a[0] == '-') {
            fprintf(stderr, "aether-browser: 未知参数 %s\n", a);
            usage();
            return 2;
        }
        size_t n = strlen(a);
        if (n >= 6 && strcmp(a + n - 6, ".aetui") == 0) opt.ui_path = a;
        else if (n >= 4 && strcmp(a + n - 4, ".aet") == 0) opt.program_path = a;
        else opt.ui_path = a;
    }

    return app_run(&opt);
}
