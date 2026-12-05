# 终端浏览器：AetherUI 解析 + 版式 + 渲染 + 嵌入解释器。
CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra
INCLUDES = -I. -I../../解释器/c版 -I../../../后端语言/解释器/源代码/嵌入版
SOURCES  = main.c app.c render.c layout.c screen.c \
           ../../解释器/c版/aetui.c \
           ../../../后端语言/解释器/源代码/嵌入版/aether-lib.c
TARGET   := ../可执行程序/aether-browser

all: $(TARGET)

$(TARGET): $(SOURCES) app.h layout.h screen.h
	mkdir -p $(dir $(TARGET))
	$(CC) $(CFLAGS) $(INCLUDES) $(SOURCES) -lm -o $(TARGET)

clean:
	rm -f $(TARGET)

.PHONY: all clean
