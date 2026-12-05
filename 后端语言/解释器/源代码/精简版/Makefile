# 教学版：单文件，无 REPL，方便通读。
CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra
TARGET  := ../../可执行程序/aether-mini

all: $(TARGET)

$(TARGET): aether-mini.c
	mkdir -p $(dir $(TARGET))
	$(CC) $(CFLAGS) -o $(TARGET) aether-mini.c -lm

clean:
	rm -f $(TARGET)

.PHONY: all clean
