# 示例

五个程序覆盖了语言的主要用法。每个文件都能直接用完整版或精简版运行：

```bash
../解释器/可执行程序/aether run coin.aet
../解释器/可执行程序/aether-mini run coin.aet
```

| 文件 | 用到的语法 | 输出重点 |
|---|---|---|
| `coin.aet` | `sample`、`tally`、`bernoulli`、`show` | 均值、标准差、2 箱直方图 |
| `normal.aet` | `let`、`normal`、`min`/`max` | 10 箱直方图 |
| `exponential.aet` | `exponential`、12 箱直方图 | 长尾分布 |
| `conditional.aet` | `if`、`uniform` | 条件抽样后的均值 |
| `choice.aet` | 字符串列表、`choice` | 只要计数 |

## coin.aet

```aether
# 抛硬币：1000 次伯努利试验。
seed 42

sample 1000 {
  tally bernoulli(0.5)
}

show mean
show stddev
show count
show histogram(2)
```

输出：

```
mean = 0.525
stddev = 0.499375
count = 1000
0..0.5 475
0.5..1 525
```

`0..0.5` 和 `0.5..1` 两箱的计数相加等于 1000。伯努利值的均值就是 1 的频率，
标准差的理论值是 0.5；这里 0.499375 是样本值。

## normal.aet

2000 个标准正态样本。`show min` 和 `show max` 给出样本范围，10 个箱子的直方图
应该中间高、两边低。因为种子固定，输出可以直接和仓库里的记录对比。

## exponential.aet

`lambda = 1.5` 的指数分布，4000 个样本。理论均值是 `1/1.5 ≈ 0.667`，实际输出
`0.680986`。长尾会让前几个箱子很高，后面迅速变矮。

## conditional.aet

先抽 `uniform(0, 1)`，只有小于 0.3 的值才 `tally`。这是最朴素的拒绝采样。
因为只保留低端，均值会明显小于 0.5。

## choice.aet

从 `["晴", "雨", "雪"]` 等概率取一个，抽 500 次，只打印计数。要看比例，
可以像教程第 5 章那样用 `if` 转成 0/1 再求均值。
