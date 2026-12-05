# AetherUI 前端语言

AetherUI 是 Aether 的界面描述语言，文件后缀 `.aetui`。它只描述“哪里放什么”，
不描述像素、字体文件或网页元素。浏览器把每个组件算成一个字符格矩形，再用 ANSI
颜色画到终端上。

一个最小的文档：

```aetui
aether-ui 1
meta "最小界面" 80 24

theme {
  void #101018
  panel #1c1c28
  line #3a3a50
  star #eeeeee
  mint #5ef2c2
}

chrome {
  row size 1 pad 0 1 bg panel {
    label text "AETHER" color mint size auto
    spacer size fill
    label dyn winstate color star align right size auto
  }
}

sample view hello title "你好" {
  column size fill pad 2 gap 1 {
    frame size fill bg panel border line pad 1 {
      column size fill gap 0 {
        label text "这是一个 AetherUI 文档。" color star size auto
        rule size 1
        label text "浏览器解析它，不加载 HTML。" color mint size auto
        spacer size fill
        button text "运行" action run tone primary size 10
      }
    }
  }
}
```

`button` 的 `action` 是给宿主看的；当前终端浏览器用键盘触发对应动作，
“运行”按钮对应 `Ctrl-R`。鼠标操作不在终端浏览器的范围内。

保存成 `hello.aetui`，用浏览器打开：

```bash
前端语言/浏览器/可执行程序/aether-browser hello.aetui
```

## 两门语言的分工

| 语言 | 负责 | 文件 | 解释器 |
|---|---|---|---|
| Aether | 数值、分布、抽样、统计 | `.aet` | C11，`aether` |
| AetherUI | 界面结构、组件、颜色、动作 | `.aetui` | C11，在浏览器里 |

AetherUI 不是 HTML 的替代品，它没有盒模型、选择器、样式表、脚本和事件冒泡。
它只有行列、边框、内边距、间距、文本和少量专用组件。

## 目录

```
前端语言/
├── README.md
├── 文档/
│   ├── 01-AetherUI语法.md
│   ├── 02-浏览器手册.md
│   └── 03-实现说明.md
├── 解释器/
│   ├── c版/                aetui.c、aetui.h、aetui-check.c
│   └── 可执行程序/aetui-check
├── 浏览器/
│   ├── 可执行程序/aether-browser
│   ├── 源代码/             main.c、app.c、render.c、layout.c、screen.c
│   └── 界面/aether-observatory.aetui
└── 示例/
    ├── minimal.aetui
    ├── compact.aetui
    └── README.md
```

## 构建与运行

```bash
make -C 前端语言/解释器/c版
make -C 前端语言/浏览器/源代码
```

浏览器默认寻找 `../界面/aether-observatory.aetui`（相对可执行文件），也会在
当前目录和仓库路径里找。显式指定：

```bash
前端语言/浏览器/可执行程序/aether-browser 前端语言/示例/minimal.aetui
```

只输出一帧、不进入交互：

```bash
前端语言/浏览器/可执行程序/aether-browser --dump --ui 前端语言/示例/minimal.aetui \
  --width 80 --height 24
```

## 文档

- [01-AetherUI 语法](文档/01-AetherUI语法.md)：文档结构、节点、属性、版式规则。
- [02-浏览器手册](文档/02-浏览器手册.md)：按键、命令、视图、排错。
- [03-实现说明](文档/03-实现说明.md)：解析器、版式、字符格、渲染、状态机。

## 关于“专用浏览器”

这个浏览器只认 AetherUI，不认 HTTP、HTML、CSS 或 JavaScript。它的职责是：

1. 读取 `.aetui` 并校验；
2. 计算每个组件的字符格矩形；
3. 把字符、颜色、边框画进缓冲区；
4. 接收键盘事件，驱动编辑、运行、切换视图；
5. 调用嵌入的 Aether 解释器执行编辑器里的程序。

它不是通用网页浏览器，也不打算成为通用浏览器。
