# AetherUI 语法

AetherUI 是一门只描述终端界面的小语言。它没有变量、函数、循环和表达式；
一份文档就是一棵组件树。浏览器解析它，算出矩形，再画字符。

本文对应 `aether-ui 1`。实现位于 `前端语言/解释器/c版/aetui.c`。

---

## 1. 文件结构

```
aether-ui 1
meta "标题" 列数 行数

theme {
  名称 #rrggbb
  ...
}

chrome {
  节点
  ...
}

sample view 标识符 title "标题" {
  节点
  ...
}

sample view 另一个标识符 title "另一个标题" {
  节点
  ...
}
```

规则：

- 第一条有效语句必须是 `aether-ui 1`。版本号目前只接受 `1`。
- `meta` 给出窗口标题和建议尺寸。列数 1–400，行数 1–200。
- `theme` 可选，里面是颜色名到 `#rrggbb` 的映射。
- `chrome` 可选，描述顶部固定框架（标题栏、标签栏、地址栏）。
- 至少需要一个 `sample view`。视图顺序就是标签顺序。
- 视图标识符用于 `aether://` 地址和 `:view` 命令；标题用于标签显示。
- 注释用 `//`，到行尾结束。Aether 用 `#`，两种语言不会混淆。

`meta` 里的尺寸只是建议。浏览器按真实终端大小重新排；`--dump` 可以用
`--width/--height` 覆盖。

---

## 2. 词法

AetherUI 的词法比 Aether 简单：

| 记号 | 规则 |
|---|---|
| 空白 | 空格、制表符、回车；换行有意义 |
| 注释 | `//` 到行尾 |
| 单词 | 不含空白、`{`、`}`、`"` 的连续字符 |
| 字符串 | 双引号，支持 `\"`、`\\`、`\n`、`\t` |
| 花括号 | `{` 和 `}` 单独成记号 |

颜色 `#ff00aa` 是一个单词，不会因为 `#` 被当成注释。

每条节点占一行。节点行末尾可以跟 `{` 表示包含子节点；子节点另起一行，
用 `}` 结束。没有内联子节点、没有 XML 自闭合、没有属性换行。

---

## 3. 节点

### 3.1 三种容器

| 节点 | 方向 | 说明 |
|---|---|---|
| `column` | 垂直 | 子节点从上到下 |
| `row` | 水平 | 子节点从左到右 |
| `frame` | 垂直 | 和 column 一样，但可以画边框和背景 |

容器可以嵌套，建议不超过四层。`frame` 常用来做面板：

```aetui
frame size fill bg panel border line pad 1 {
  column size fill gap 0 {
    label text "标题" color muted size auto
    rule size 1
    editor size fill
  }
}
```

### 3.2 叶子组件

| 节点 | 画什么 | 需要的数据 |
|---|---|---|
| `label` | 一行文本 | `text` 或 `dyn` |
| `button` | 带背景的按钮文字 | `text`、`action`、`tone` |
| `nav` | 地址栏上的小按钮 | `text`、`action` |
| `rule` | 一条水平线 | 无 |
| `spacer` | 空白占位 | 无 |
| `lights` | 三个状态圆点 | 无 |
| `tabs` | 视图标签 | 自动读视图列表 |
| `address` | `aether://视图` | 自动读当前视图 |
| `lamp` | 一个状态圆点 | 自动读运行状态 |
| `list` | 示例列表 | 浏览器提供 |
| `editor` | 程序编辑器 | 浏览器提供 |
| `output` | 运行输出 | 浏览器提供 |
| `chart` | 直方图 | 浏览器提供 |
| `bins` | 分箱明细 | 浏览器提供 |
| `chips` | 统计量摘要 | 浏览器提供 |
| `dsl` | 当前 `.aetui` 源码 | 浏览器提供 |

叶子节点不能包含子节点。写了 `{` 会报错。

---

## 4. 属性

属性写成 `键 值`，顺序不限，同一行内用空白分隔。

| 键 | 值 | 作用 |
|---|---|---|
| `size` | `fill`、`auto`、`26`、`28%` | 父容器主方向上的尺寸 |
| `grow` | 整数 | 多个 `fill` 子节点的分配权重，默认 1 |
| `pad` | 1、2 或 4 个整数 | 内边距：全边 / 上下左右 / 上右下左 |
| `gap` | 整数 | 子节点之间的空隙 |
| `w` | `fill`、`auto`、整数、百分比 | 交叉轴宽度覆盖 |
| `h` | 同上 | 交叉轴高度覆盖 |
| `bg` | 颜色名或 `#rrggbb` | 背景色 |
| `border` | 颜色名或 `#rrggbb` | 画一圈边框，同时占 1 格 |
| `radius` | 整数 | 终端里不生效，保留给图形宿主 |
| `color` | 颜色名或 `#rrggbb` | 文本颜色 |
| `font` | 数字 | 终端里不生效，保留 |
| `family` | `mono` 等 | 终端里不生效，保留 |
| `tracking` | 数字 | 终端里不生效，保留 |
| `lh` | 数字 | 终端里不生效，保留 |
| `text` | 字符串 | 静态文本 |
| `dyn` | 单词 | 浏览器动态数据，见第 8 节 |
| `action` | 单词 | 动作名：`run`、`clear`、`examplePrev`、`exampleNext`、`help`、`quit` |
| `tone` | `primary` 等 | 按钮配色 |
| `align` | `left`、`right`、`center` | 文本对齐 |
| `upper` | 任意单词 | 存在就把 ASCII 转大写 |

未知属性、未知节点都是解析错误，错误信息带行号。

`pad` 的四种写法：

```aetui
pad 1           # 四边 1
pad 1 2         # 上下 1，左右 2
pad 1 2 3 4     # 上 1，右 2，下 3，左 4
```

---

## 5. 版式

### 5.1 主方向与交叉轴

父容器决定主方向：

- `row` 的主方向是水平，子节点的 `size` 是宽度。
- `column` 和 `frame` 的主方向是垂直，子节点的 `size` 是高度。
- 交叉轴默认填满父内容区，可以用 `w` 或 `h` 覆盖。

```aetui
row size fill gap 1 {
  frame size 24 { ... }     # 宽 24
  frame size fill { ... }   # 分掉剩下的宽度
  frame size 30% { ... }    # 父内容区宽度的 30%
}
```

### 5.2 size 的四种值

| 值 | 含义 |
|---|---|
| `N` | 固定 N 格 |
| `N%` | 父内容区主方向的 N% |
| `fill` | 分掉剩余空间；多个 fill 按 `grow` 分 |
| `auto` | 内容固有尺寸 |

`auto` 的固有尺寸：

- `label`：文本显示宽度，高度 1。
- `button`、`nav`：文本宽度 + 4。
- `rule`：高 1。
- `spacer`：0。
- `tabs`：28。
- `address`：20。
- `list`、`editor`、`output`、`chart`、`bins`、`dsl`：最小 12×4 左右。
- 容器：子节点主尺寸之和 + 间距 + 边框 + 内边距。

### 5.3 空间不够时

先算固定尺寸、auto、间距。如果总需求超过可用空间：

1. `fill` 分不到剩余空间，保持 0；
2. auto 按比例缩小；
3. 尺寸变成 0 的节点不绘制。

终端太小时，面板会消失而不是叠字。低于 60×18 时浏览器只显示一行提示。

### 5.4 边框和内边距

`border` 存在时，边框占 1 格，颜色取 `border` 的值。内容区再减去 `pad`。
`frame` 的背景先铺满整个矩形，然后画边框，再画子节点。

`radius` 在终端里被忽略；字符格没有圆角。

---

## 6. 颜色

`theme` 定义命名颜色：

```aetui
theme {
  void #06051a
  panel #0f0d2e
  line #2b255e
  star #eeebff
  mint #5ef2c2
}
```

任何颜色属性都可以写名字或 `#rrggbb`：

```aetui
label text "OK" color mint
frame bg panel border line
```

- 名字找不到时回退到内置默认色。
- `#rrggbb` 必须是 7 个字符；非法值也回退。
- 浏览器用 24 位真彩色 ANSI 序列。终端不支持真彩色时，由终端自己做近似。

---

## 7. 动作与键盘

`action` 是给宿主看的动作名。当前终端浏览器没有鼠标，按钮只负责显示；
对应操作由键盘完成：

| action | 按键 |
|---|---|
| `run` | `Ctrl-R` |
| `clear` | `c` |
| `examplePrev` | `[` 或 `p` |
| `exampleNext` | `]` 或 `n` |
| `help` | `h` 或 `?` |
| `quit` | `q` |

这样设计是因为终端里没有可靠的鼠标事件；把动作名留在文档里，未来换成图形宿主
时不用改 `.aetui`。

---

## 8. 动态数据

`label dyn <key>` 让浏览器填入运行时数据。支持：

| key | 显示 |
|---|---|
| `winstate` | 就绪 / 运行中 / 完成 / 错误 |
| `lines` | 编辑器行数 |
| `outputmeta` | 输出行数或“错误” |
| `chartmeta` | 分箱数 |
| `seed` | 从源码里解析出的种子 |
| `example` | 当前示例名 |
| `mode` | 编辑 / 浏览 |
| `health` | 正常 / 有错误 |
| `dslmeta` | 当前 `.aetui` 行数 |
| `uipath` | 当前界面文件名 |

未知 key 显示空字符串。

---

## 9. 完整示例

`前端语言/示例/minimal.aetui`：

```aetui
aether-ui 1
meta "AetherUI 最小示例" 80 24

theme {
  void  #101018
  panel #1c1c28
  line  #3a3a50
  star  #eeeeee
  mint  #5ef2c2
  dim   #8a8aa0
}

chrome {
  row size 1 pad 0 1 bg panel {
    lights size auto
    label text "AETHER" color mint size auto
    spacer size fill
    label dyn winstate color dim align right size auto
  }
  row size 1 pad 0 1 bg panel {
    tabs size fill
  }
}

sample view hello title "你好" {
  row size fill pad 1 gap 1 {
    frame size 24 bg panel border line pad 1 {
      column size fill gap 1 {
        label text "说明" color dim size auto
        rule size 1
        label text "AetherUI 只有" color star size auto
        label text "行列、边框和文字。" color star size auto
        spacer size fill
        label text "Ctrl-R 运行" color mint size auto
      }
    }
    frame size fill bg panel border line pad 1 {
      column size fill gap 0 {
        label text "AETHER" color mint size auto
        label text "随机试验的描述语言" color dim size auto
        rule size 1
        label text "seed 42" color star size auto
        label text "sample 1000 {" color star size auto
        label text "  tally bernoulli(0.5)" color star size auto
        label text "}" color star size auto
        label text "show mean" color star size auto
        spacer size fill
        button text "运行" action run tone primary size 10
      }
    }
  }
}

sample view about title "关于" {
  column size fill pad 2 {
    label text "AetherUI 1" color mint size auto
    label text "终端界面描述语言" color star size auto
    rule size 1
    label text "没有 HTML、CSS、JavaScript。" color dim size auto
    label text "没有 WebView。" color dim size auto
  }
}
```

用校验器检查：

```bash
前端语言/解释器/可执行程序/aetui-check 前端语言/示例/minimal.aetui
```

用浏览器打开：

```bash
前端语言/浏览器/可执行程序/aether-browser 前端语言/示例/minimal.aetui
```

---

## 10. 限制

- 没有文本换行：一行放不下就裁掉。
- 没有滚动容器；具体组件（`editor`、`output`、`bins`、`dsl`）自己处理滚动。
- 没有鼠标、焦点环和事件冒泡。
- 没有图片、图标字体和动画。
- 宽字符按 2 格计算，组合符按 0 格；极端 emoji 序列可能不准。
- `radius`、`font`、`family`、`tracking`、`lh` 目前不生效，只是保留字段。
- 一个块最多 512 个子节点，属性最多 24 个；正常界面远低于这个限制。
