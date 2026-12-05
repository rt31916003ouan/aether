# 仓库总构建。所有产物都在各自的 可执行程序/ 目录里。
CC ?= cc

all: interpreter browser checker mini

interpreter:
	$(MAKE) -C 后端语言/解释器/源代码/完整版

browser:
	$(MAKE) -C 前端语言/浏览器/源代码

checker:
	$(MAKE) -C 前端语言/解释器/c版

mini:
	$(MAKE) -C 后端语言/解释器/源代码/精简版

embed:
	$(MAKE) -C 后端语言/解释器/源代码/嵌入版

clean:
	$(MAKE) -C 后端语言/解释器/源代码/完整版 clean
	$(MAKE) -C 前端语言/浏览器/源代码 clean
	$(MAKE) -C 前端语言/解释器/c版 clean
	$(MAKE) -C 后端语言/解释器/源代码/精简版 clean
	$(MAKE) -C 后端语言/解释器/源代码/嵌入版 clean

.PHONY: all interpreter browser checker mini embed clean
