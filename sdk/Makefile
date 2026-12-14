# SDK 的宿主侧自检（不需要计算器、不需要交叉工具链）
#
#   make test     ASan/UBSan 下跑 200k 次随机分配/释放，并检查不变量
#
CC     ?= cc
CFLAGS ?= -std=c99 -O1 -g -fsanitize=address,undefined -Wall -Wextra

.PHONY: test clean

test: build/host_test
	./build/host_test

build/host_test: test/host_test.c src/nbapp/nbapp_arena.c src/nbapp/nbapp_arena.h
	@mkdir -p build
	$(CC) $(CFLAGS) -Isrc/nbapp -o $@ test/host_test.c src/nbapp/nbapp_arena.c

clean:
	rm -rf build
