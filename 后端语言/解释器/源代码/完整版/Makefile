# 完整版解释器：一个 C11 翻译单元，只链接 libm。
CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra
TARGET  := ../../可执行程序/aether

all: $(TARGET)

$(TARGET): aether.c
	mkdir -p $(dir $(TARGET))
	$(CC) $(CFLAGS) -o $(TARGET) aether.c -lm

clean:
	rm -f $(TARGET)

.PHONY: all clean
