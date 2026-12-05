# 从零学会 Aether

这份教程假设你会用终端，但没写过 Aether。读完并做完练习，你应该能独立写出
一次完整的蒙特卡洛实验，知道每个错误信息在说什么，也能判断结果是否可信。

语法细节的权威版本是 [02-语法规则.md](02-语法规则.md)。本教程负责把规则讲顺。

---

## 1. 准备

仓库根目录执行：

```bash
make -C 后端语言/解释器/源代码/完整版
```

会得到 `后端语言/解释器/可执行程序/aether`。先确认版本：

```bash
后端语言/解释器/可执行程序/aether --version
```

输出：

```
Aether 2.0 (C11)
```

然后进入交互模式：

```bash
后端语言/解释器/可执行程序/aether
```

看到 `aether>` 就说明成功了。输入 `:quit` 退出。

后文的示例都可以直接粘进 REPL。多行块粘贴时，REPL 会根据 `{}` 是否闭合决定
继续等待还是执行；也可以把代码存成 `.aet` 文件，用 `run` 执行。

---

## 2. 第一段程序

新建 `coin.aet`：

```aether
seed 42

sample 1000 {
  tally bernoulli(0.5)
}

show mean
show stddev
show histogram(2)
```

运行：

```bash
后端语言/解释器/可执行程序/aether run coin.aet
```

输出：

```
mean = 0.525
stddev = 0.499375
0..0.5 475
0.5..1 525
```

逐行解释：

- `seed 42`：把随机数发生器重置到 42。种子相同，后面的随机序列就相同。
- `sample 1000 { ... }`：把大括号里的内容执行 1000 次。
- `tally bernoulli(0.5)`：每次抽一个 0 或 1，记进 tally。`tally` 是“记账”的意思。
- `show mean`：对已记录的值求平均。
- `show histogram(2)`：把记录的值分成 2 个区间，打印每段的个数。

`bernoulli(0.5)` 是伯努利分布：以概率 0.5 得到 1，否则得到 0。1000 次里出现 525 次 1，
平均值就是 0.525。直方图的两行加起来是 1000，说明没有丢样本。

---

## 3. 值、变量和表达式

### 3.1 四种值

| 类型 | 写法 | 例子 |
|---|---|---|
| 数字 | 整数、小数、科学计数 | `12`、`3.5`、`1e-3` |
| 字符串 | 双引号 | `"晴"`、`"a\nb"` |
| 布尔 | 小写 | `true`、`false` |
| 列表 | 方括号，可嵌套 | `[1, 2, [3]]` |

没有 `null`。没有对象。列表元素可以不同类型：

```aether
let mixed = [1, "two", true, [3, 4]]
```

### 3.2 变量

```aether
let x = 10
x = x + 5
show count
```

注意两件事：

1. `let` 用来声明，也可以覆盖已有变量。
2. 单独的 `x = ...` 只能给已经存在的变量赋值。写 `y = 1` 会报
   `undefined variable 'y'`。

变量是全局的。下面这段在块外也能读到 `x`：

```aether
let x = 1
if true {
  let x = 7
}
sample 1 {
  tally x
}
show mean
```

输出 `mean = 7`，说明块里的 `let` 改的是同一个全局变量。

块不创建作用域，这是 Aether 和很多语言不一样的地方。

### 3.3 算术

```aether
let a = 2 + 3 * 4      # 14
let b = (2 + 3) * 4    # 20
let c = 2 ^ 3 ^ 2      # 512，右结合
let d = -2 ^ 2         # -4，一元负号比 ^ 松
```

`+` 对两个数字做加法，对两个字符串做拼接。数字和字符串相加会报错，没有隐式转换。

```aether
let s = "ab" + "cd"    # "abcd"
```

`%` 是浮点取余，结果符号跟着被除数；除数为 0 会报错。

### 3.4 比较和逻辑

```aether
let ok = 3 < 5 && 2 == 2
let no = !ok
```

- `==` 和 `!=` 可以比较任意两个值，列表会逐元素深比较。
- `<`、`<=`、`>`、`>=` 只接受两个数字或两个字符串。
- `&&` 和 `||` 的两边必须都是布尔，而且 **不短路**。
  `false && (1 / 0 == 0)` 仍然会先算右边，然后报除零错误。
- 没有“真值”概念：`if 1 { }` 是类型错误，必须写 `if 1 != 0 { }`。

---

## 4. 控制流

### 4.1 if / else

```aether
seed 11

sample 20 {
  let x = uniform(0, 1)
  if x < 0.3 {
    tally 1
  } else if x < 0.7 {
    tally 2
  } else {
    tally 3
  }
}

show count
```

条件必须是布尔。`else if` 只是嵌套 `if` 的写法，不需要额外关键字。

### 4.2 repeat

```aether
seed 1

sample 5 {
  repeat 3 {
    tally 1
  }
}

show count
```

`count = 15`。`repeat` 只重复执行，不会自动 `tally`；`tally` 仍然要自己写。

### 4.3 sample

`sample` 是唯一的“抽样循环”，它有两条硬规则：

- 不能嵌套。`sample` 块里再写 `sample` 是解析错误。
- 只有 `sample` 里能写 `tally`。顶层写 `tally` 也是解析错误。

反过来，`show` 不能出现在 `sample` 里。想看统计量，等 `sample` 结束后再写。

```aether
sample 10 {
  tally 1
  show mean      # 错误：show 不能放在 sample 内
}
```

---

## 5. 五个分布

| 调用 | 返回值 | 参数要求 |
|---|---|---|
| `bernoulli(p)` | 0 或 1 | `0 <= p <= 1` |
| `uniform(lo, hi)` | `[lo, hi)` 内的实数 | `lo <= hi` |
| `normal(mu, sigma)` | 正态实数 | `sigma > 0` |
| `exponential(lambda)` | 非负实数 | `lambda > 0` |
| `choice(list)` | 列表中的一个元素 | 列表非空 |

`choice` 是等概率的，不支持权重。返回的是元素的副本，列表里套列表也没问题。

```aether
seed 3
let outcomes = ["晴", "雨", "雪"]

sample 500 {
  tally choice(outcomes)
}

show count
```

`count = 500`。要看每种天气的比例，可以写三次条件统计：

```aether
seed 3
let outcomes = ["晴", "雨", "雪"]

sample 500 {
  let w = choice(outcomes)
  if w == "晴" { tally 1 } else { tally 0 }
}

show mean
```

这个平均值就是“晴”的频率。把 `"晴"` 换成别的字符串，就得到别的频率。

---

## 6. 统计量

五个统计名：`mean`、`stddev`、`min`、`max`、`count`。

它们有三种用法：

```aether
# 1. 对当前 tally
show mean

# 2. 当作列表函数
let xs = [1, 2, 3, 4]
let m = mean(xs)
let n = count(xs)

# 3. 作为 show 的目标
show stddev
```

规则：

- `count` 接受任何类型，返回元素个数。
- 其余四个要求 tally 或列表里全是有限数字。
- `stddev` 是总体标准差，除以 n，不是 n−1。
- 空 tally 或空列表会报错，不会返回 0 或 `nil`。

```aether
let xs = [2, 4, 4, 4, 5, 5, 7, 9]
show mean
```

上面这段没有 tally，`show mean` 会报 `cannot compute mean of an empty tally`。
如果要看列表的统计量，用函数形式：

```aether
let xs = [2, 4, 4, 4, 5, 5, 7, 9]
let m = mean(xs)
let s = stddev(xs)
```

`m = 5`，`s = 2`。

---

## 7. 直方图与数字格式

`show histogram(n)` 输出恰好 n 行，每行是 `下界..上界 个数`。

```aether
seed 7

sample 2000 {
  tally normal(0, 1)
}

show histogram(10)
```

10 个区间覆盖 `[-3.41776, 3.4356]`，除了最后一个区间，都是左闭右开。
如果所有值都一样，区间会向两边各扩 `max(0.5, |v| * 0.01)`，避免宽度为 0。

数字输出规则：

- 默认 6 位有效数字，去掉尾随零。
- `|x| >= 1e6` 或 `|x| < 1e-4` 时用科学计数法。
- 恰好 `1e-4` 输出 `0.0001`；`1e6` 输出 `1e6`。
- `0` 和 `-0.0` 都输出 `0`。
- 字符串输出不带引号；列表输出 `[a, b]`。

这些格式只在展示时使用，计算仍然是双精度浮点。

---

## 8. 看懂错误

所有错误都是这个形状：

```
Aether error [line N]: message
```

常见错误和处理方法：

| 错误 | 原因 | 怎么改 |
|---|---|---|
| `undefined variable 'x'` | 用了没 `let` 的变量 | 先 `let x = ...` |
| `expected a boolean, found number` | `if 1 { }` | 写比较表达式 |
| `cannot add number and string` | 数字加字符串 | 显式转成同类型 |
| `division by zero` | 除数为 0 | 先判断 |
| `numeric result is not finite` | 溢出或 `(-1)^0.5` | 检查参数范围 |
| `bernoulli(p) requires 0 <= p <= 1` | 概率越界 | 夹到 0..1 |
| `normal(mu, sigma) requires sigma > 0` | 标准差为 0 或负 | 用正数 |
| `choice(list) requires a non-empty list` | 空列表 | 先判断长度 |
| `cannot compute mean of an empty tally` | 没有 tally 就 show | 先 `sample` + `tally` |
| `sample count is too large` | 超过 1000000 | 减小次数 |
| `tally must appear inside a sample block` | 在 sample 外 tally | 移进 sample |
| `show is only allowed at top level, outside sample` | 在 sample 内 show | 移到 sample 后 |
| `nested sample is not supported` | sample 套 sample | 改成单层 + if |

解析错误不会改变 REPL 的会话状态；运行时错误可能已经产生了部分输出，也可能已经
改了变量。这一点和大多数解释器一样，写长实验时建议先在小样本上跑通。

---

## 9. 可复现性与随机数

Aether 用 SplitMix64。相同程序、相同种子、相同实现，会得到相同的随机数序列。
默认种子是 1。

```aether
seed 7
sample 3 { tally normal(0, 1) }
show mean
```

把 `seed 7` 改成 `seed 8`，结果会变；改回去，结果又回来。

跨平台时要注意：`normal`、`exponential` 和 `^` 会调用 libm 的 `log`、`exp`、`pow`、
`sqrt`、`sin`、`cos`。不同 libm 版本可能在最后一位有差异。整数流和普通四则运算
是逐位可复现的，超越函数结果不承诺逐位一致。

---

## 10. 练习

先自己写，再对照后面的参考答案。

1. 抛 2000 次硬币，打印正面比例、标准差和 4 个区间的直方图。
2. 从 `["红", "绿", "蓝"]` 里抽 900 次，统计每种颜色出现的次数。
3. 生成 5000 个 `exponential(2)`，求均值和标准差，判断是否接近理论值 0.5。
4. 用 `uniform(-1, 1)` 生成 10000 个点，只保留满足 `x^2 + y^2 <= 1` 的点，
   用 `mean` 估计 π/4。
5. 写一个程序：如果 `normal(0, 1)` 抽出的值大于 0，记 1，否则记 -1；
   跑 1000 次，看看均值离 0 有多远。

### 参考答案

第 1 题：

```aether
seed 42
sample 2000 {
  tally bernoulli(0.5)
}
show mean
show stddev
show histogram(4)
```

第 2 题：

```aether
seed 9
let colors = ["红", "绿", "蓝"]
sample 900 {
  let c = choice(colors)
  if c == "红" { tally 1 } else { tally 0 }
}
show mean
```

对其他颜色，把 `"红"` 换掉，重复运行。注意每次运行都从 `seed 9` 开始，
所以不同颜色的统计可以横向比较。

第 3 题：

```aether
seed 2024
sample 5000 {
  tally exponential(2)
}
show mean
show stddev
```

理论均值是 `1/2 = 0.5`，理论标准差也是 0.5。样本结果会在 0.49–0.51 附近波动。

第 4 题：

```aether
seed 77
sample 10000 {
  let x = uniform(-1, 1)
  let y = uniform(-1, 1)
  if x^2 + y^2 <= 1 {
    tally 1
  } else {
    tally 0
  }
}
show mean
```

`mean` 约等于 π/4 ≈ 0.7854。

第 5 题：

```aether
seed 5
sample 1000 {
  let x = normal(0, 1)
  if x > 0 { tally 1 } else { tally -1 }
}
show mean
```

结果应该在 0 附近，但不会正好是 0。

---

## 附：REPL 命令

| 命令 | 作用 |
|---|---|
| `:help` | 命令列表 |
| `:demo` | 内置的 1000 次抛硬币 |
| `:run <文件>` / `:load <文件>` | 在当前会话执行文件 |
| `:examples` | 列出示例 |
| `:vars` | 列出变量 |
| `:tally` | 报告 tally 数量 |
| `:clear` | 清空 tally，保留变量和种子 |
| `:reset` | 全部重置 |
| `:seed <n>` | 重设种子 |
| `:abort` | 丢弃未完成的多行输入 |
| `:quit` | 退出 |
