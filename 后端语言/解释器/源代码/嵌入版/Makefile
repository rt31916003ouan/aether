# 嵌入版：去掉 REPL 与命令行，留下可被浏览器链接的对象文件。
CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra
TARGET  := aether-lib.o

all: $(TARGET)

$(TARGET): aether-lib.c ../完整版/aether.c aether.h
	$(CC) $(CFLAGS) -DAETHER_LIB -I. -c aether-lib.c -o $(TARGET)

clean:
	rm -f $(TARGET)

.PHONY: all clean
