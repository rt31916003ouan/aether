# AetherUI 解析器与校验器。
CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra
TARGET  := ../可执行程序/aetui-check

all: $(TARGET)

$(TARGET): aetui.c aetui-check.c aetui.h
	mkdir -p $(dir $(TARGET))
	$(CC) $(CFLAGS) -o $(TARGET) aetui.c aetui-check.c

clean:
	rm -f $(TARGET)

.PHONY: all clean
