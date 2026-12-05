/*
 * 浏览器状态与界面渲染的共享定义。
 */
#ifndef AETHER_APP_H
#define AETHER_APP_H

#include <stdint.h>

#include "aether.h"
#include "aetui.h"
#include "layout.h"
#include "screen.h"

#define APP_MAX_EXAMPLES 32
#define APP_MAX_BINS 64
#define APP_MAX_LINES 4096

typedef struct {
    char **lines;
    int count;
    int cap;
} TextBuf;

typedef struct {
    double low;
    double high;
    long count;
} HistBin;

typedef struct {
    int has_mean;
    int has_stddev;
    int has_count;
    int has_min;
    int has_max;
    double mean;
    double stddev;
    double min;
    double max;
    long count;
} Stats;

typedef enum {
    FOCUS_EDITOR,
    FOCUS_OUTPUT
} Focus;

typedef struct {
    char *path;
    char *name;
    char *source;
} Example;

typedef struct {
    const char *ui_path;
    const char *program_path;
    int dump;
    int width;
    int height;
    int view;
} AppOptions;

typedef struct App {
    AetuiDoc *doc;
    char *ui_path;

    int view;                 /* 当前视图编号 */
    int running;              /* 正在运行抽样 */
    int status;               /* 0 空闲，1 成功，-1 错误 */
    int edit;                 /* 编辑模式 */
    Focus focus;
    char message[256];        /* 状态栏消息 */

    TextBuf src;
    int cur_line;
    int cur_col;
    int src_scroll;

    char *output;
    char *error;
    int err_line;
    int out_scroll;

    Example examples[APP_MAX_EXAMPLES];
    int nexamples;
    int example;

    Stats stats;
    HistBin bins[APP_MAX_BINS];
    int nbins;
    int bins_scroll;
    int dsl_scroll;

    char command[256];
    int cmd_mode;

    int cols;
    int rows;
    int force_quit;
} App;

/* 渲染一帧到 screen。 */
void app_render(App *app, Screen *screen);

/* 从 .aet 文本填充编辑器。 */
void app_set_source(App *app, const char *text);

/* 运行编辑器内容，更新输出、统计和分箱。 */
void app_run_source(App *app);

/* 解析运行输出里的 show 行和直方图行。 */
void app_parse_output(App *app);

/* 状态栏文本。 */
void app_status_text(App *app, char *buf, size_t cap);

int app_run(const AppOptions *opt);

#endif /* AETHER_APP_H */
