# AetherUI 示例

两个文档，分别演示最小结构和多视图双栏布局。

## minimal.aetui

80×24 的两视图界面：

- 顶部两行：状态灯、标题、标签栏；
- 第一个视图左边说明，右边代码示例；
- 第二个视图是“关于”。

```bash
前端语言/解释器/可执行程序/aetui-check 前端语言/示例/minimal.aetui
前端语言/浏览器/可执行程序/aether-browser 前端语言/示例/minimal.aetui
```

它只用了 `row`、`column`、`frame`、`label`、`rule`、`spacer`、`button`、
`lights`、`tabs` 九种节点。适合当作模板改。

## compact.aetui

90×28 的三视图界面：

- `目录`：左边章节，右边正文；
- `颜色`：命名颜色和十六进制颜色并排；
- `嵌套`：两层 `frame`，演示 `size fill` 和百分比。

```bash
前端语言/浏览器/可执行程序/aether-browser 前端语言/示例/compact.aetui
```

按 `Tab` 或数字键 1–3 切换视图。

## 检查一帧

```bash
前端语言/浏览器/可执行程序/aether-browser --dump \
  --ui 前端语言/示例/compact.aetui --view 2 --width 90 --height 28
```

`--dump` 不进入交互，适合放到脚本或 diff 里检查版式。
