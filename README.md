# Aether

Aether 是一门描述随机试验的小语言。程序里写清楚分布、抽样次数和要看的统计量，
解释器用固定的伪随机数发生器跑完，再由种子决定结果。同一段程序、同一个种子，
会得到同一串数字。

```aether
seed 42

sample 1000 {
  let x = normal(0, 1)
  tally x
}

show mean
show stddev
show histogram(10)
```

这个仓库同时包含两门语言和它们各自的实现：

- **Aether**：后端语言，负责数值、抽样和统计；解释器是 C11，单文件即可编译。
- **AetherUI**：前端语言，用来描述终端界面；浏览器解析 `.aetui` 文件，把界面画在字符格里。

两门语言的解释器和浏览器都只用 C 写，没有 Python、Rust、JavaScript 或 HTML 运行时。
浏览器也不是网页浏览器，它直接操作终端，用 ANSI 转义序列上色。

## 目录

```
.
├── README.md
├── LICENSE
├── Makefile
├── 后端语言/
│   ├── README.md
│   ├── 文档/
│   │   ├── 01-从零学会Aether.md
│   │   ├── 02-语法规则.md
│   │   ├── 03-实现说明.md
│   │   └── 04-测试与验证.md
│   ├── 解释器/
│   │   ├── README.md
│   │   ├── 可执行程序/
│   │   │   ├── aether          完整版，带 REPL
│   │   │   └── aether-mini     教学版，无 REPL
│   │   └── 源代码/
│   │       ├── 完整版/aether.c
│   │       ├── 嵌入版/aether.h + aether-lib.c
│   │       └── 精简版/aether-mini.c
│   └── 示例/*.aet
├── 前端语言/
│   ├── README.md
│   ├── 文档/
│   │   ├── 01-AetherUI语法.md
│   │   ├── 02-浏览器手册.md
│   │   └── 03-实现说明.md
│   ├── 解释器/
│   │   ├── c版/                 解析器源码、校验器、Makefile
│   │   └── 可执行程序/aetui-check
│   ├── 浏览器/
│   │   ├── 可执行程序/aether-browser
│   │   ├── 源代码/
│   │   └── 界面/aether-observatory.aetui
│   └── 示例/*.aetui
```

## 构建

只需要 C 编译器和 make。macOS 自带的 clang、Linux 的 gcc 都可以。

```bash
make                # 构建解释器、浏览器、校验器和教学版
make clean
```

产物会写进各自的 `可执行程序/` 目录，不会散落在源码旁边。仓库里附带的二进制是
macOS arm64 版本；在别的系统上重新执行 `make` 即可。

单独构建：

```bash
make -C 后端语言/解释器/源代码/完整版
make -C 前端语言/浏览器/源代码
```

## 运行

解释器：

```bash
后端语言/解释器/可执行程序/aether                  # 进入 REPL
后端语言/解释器/可执行程序/aether run 后端语言/示例/coin.aet
后端语言/解释器/可执行程序/aether eval 'seed 1
sample 5 { tally bernoulli(0.5) }
show count'
```

浏览器：

```bash
前端语言/浏览器/可执行程序/aether-browser
```

浏览器会在当前目录和可执行文件附近寻找界面文件 `aether-observatory.aetui`。
也可以显式指定：

```bash
前端语言/浏览器/可执行程序/aether-browser 前端语言/浏览器/界面/aether-observatory.aetui
前端语言/浏览器/可执行程序/aether-browser --dump --width 104 --height 36
```

`--dump` 输出一帧不带 ANSI 颜色的纯文本，方便在管道里检查版式。

## 语言边界

Aether 有意做小：

- 没有用户函数、类、模块、闭包和对象。
- 没有 `null`，没有隐式类型转换。
- 变量是全局的，`{ }` 不引入作用域。
- `sample` 不能嵌套；`tally` 只能出现在 `sample` 里；`show` 不能出现在 `sample` 里。
- 只有五个分布：`bernoulli`、`uniform`、`normal`、`exponential`、`choice`。
- 只有五种统计：`mean`、`stddev`、`min`、`max`、`count`。

这些限制是语言定义的一部分。完整规则见
[02-语法规则.md](后端语言/文档/02-语法规则.md)。

## 关于“没有宿主”

这里的“宿主”指运行时依赖：解释器不调用 Python、Node、Rust 或浏览器来执行程序；
浏览器也不加载 HTML、CSS、JavaScript，不使用 WebView。构建出来的可执行文件只链接
系统的 C 库和数学库。构建本身仍然需要 `cc` 和 `make`，这是工具链，不是运行时宿主。

## 验证

当前仓库里的验证结果：

- 四个可执行文件在 macOS 26.7.3 / arm64 / Apple clang 17 下用 `-Wall -Wextra` 干净编译。
- 五个示例在完整版和精简版下输出逐字节一致。
- 浏览器的四个视图在 104×36 下都能完整渲染；80×24 下会压缩面板，但不会崩溃。
- 解释器 REPL 和浏览器的编辑、运行、命令、退出路径都在真实伪终端里跑过。

细节见 [04-测试与验证.md](后端语言/文档/04-测试与验证.md)。

## 许可

MIT，见 [LICENSE](LICENSE)。
