# Aether 后端语言

Aether 把一次随机试验写成四件事：设种子、抽若干次、记录值、看统计量。
它不负责画界面；界面由 [AetherUI](../前端语言/README.md) 描述。

## 第一次运行

```bash
make -C 解释器/源代码/完整版
./解释器/可执行程序/aether
```

启动后是交互式解释器：

```
Aether 2.0 — probabilistic sampling language (pure C11)
Type :help for commands, :demo for a sample run, :quit to exit.
Working directory: /path/to/repo

aether> seed 42
aether> sample 1000 {
...   tally bernoulli(0.5)
... }
aether> show mean
mean = 0.525
aether> show histogram(2)
0..0.5 475
0.5..1 525
aether> :quit
```

也可以直接跑文件：

```bash
./解释器/可执行程序/aether run 示例/coin.aet
```

## 三个解释器版本

| 目录 | 用途 | 行数 | 特点 |
|---|---|---:|---|
| `解释器/源代码/完整版/aether.c` | 正式实现 | 约 2900 | 带 REPL、命令、文件搜索、详细错误 |
| `解释器/源代码/嵌入版/` | 给浏览器调用 | 约 30 + 完整版 | 用 `AETHER_LIB` 关掉 REPL 和 CLI，暴露 `aether_run_source` |
| `解释器/源代码/精简版/aether-mini.c` | 教学 | 约 1400 | 无 REPL，结构更直，适合通读 |

三个版本都是 C11，没有第二语言实现。精简版为了短，省掉了内存释放和精细的错误恢复，
但示例程序的输出与完整版一致（数字格式在极大/极小数上略有差别，见
[实现说明](文档/03-实现说明.md)）。

## 语言一览

```aether
# 注释以 # 开头，到行尾结束。

seed 2024

let threshold = 0.3

sample 800 {
  let x = uniform(0, 1)
  if x < threshold {
    tally x
  } else {
    tally threshold
  }
}

show mean
show stddev
show min
show max
show count
show histogram(8)
```

语句之间用换行或 `;` 分隔。支持的语句只有八种：

| 语句 | 作用 |
|---|---|
| `seed N` | 重置随机数流 |
| `sample N { ... }` | 执行块 N 次，不能嵌套 |
| `tally e` | 把 `e` 记入当前 tally，只能在 `sample` 内 |
| `show mean` 等 | 打印统计量或直方图，不能在 `sample` 内 |
| `let x = e` | 声明或覆盖变量 |
| `x = e` | 给已有变量赋值 |
| `if c { ... } else { ... }` | 条件分支 |
| `repeat N { ... }` | 重复块 N 次 |

表达式支持数字、字符串、布尔、列表，算术、比较、逻辑和五个分布调用。
完整语法、优先级和错误文本在 [02-语法规则.md](文档/02-语法规则.md)。

## 文档

- [01-从零学会 Aether](文档/01-从零学会Aether.md)：按顺序读，附带练习。
- [02-语法规则](文档/02-语法规则.md)：EBNF、类型、语义、错误、边界。
- [03-实现说明](文档/03-实现说明.md)：词法、递归下降、求值器、SplitMix64。
- [04-测试与验证](文档/04-测试与验证.md)：实际跑过的检查与复现命令。

## 示例

`示例/` 下有五个程序，都有中文注释：

| 文件 | 内容 |
|---|---|
| `coin.aet` | 1000 次公平抛硬币 |
| `normal.aet` | 标准正态 2000 次 |
| `exponential.aet` | lambda = 1.5 的指数分布 |
| `conditional.aet` | 只保留小于 0.3 的均匀抽样 |
| `choice.aet` | 从字符串列表里等概率取一个 |

`示例/README.md` 有逐行解释。
