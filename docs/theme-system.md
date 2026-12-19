# 皮肤系统（0.6.0 起）

## 三层结构

```
src/ui/style/tokens.h/.cpp     皮肤数据：颜色、圆角、字号（不含任何 QSS）
src/ui/style/stylesheet.cpp    控件外观：全应用唯一放 QSS 的地方
src/ui/theme.h/.cpp            门面：应用/切换皮肤、向自绘控件广播、兼容旧接口
```

改哪层都不会牵连另外两层：

- **加 / 换一套皮肤** → 只在 `tokens.cpp` 的 `builtins()` 里加一个构造函数并注册，
  菜单「查看 → 外观」会自动多一项（菜单项由 `theme::available()` 生成）。
- **调控件长相**（圆角、内边距、悬停）→ 只改 `stylesheet.cpp`。
- **业务代码** 只调 `theme::bg()` 等取色函数，或用动态属性声明语义，不写死颜色、不拼样式表。

## 业务代码的两条规矩

### 1. 取色走 theme::，不写死

```cpp
// 自绘控件（paintEvent 里）
p.setPen(theme::textDim());
```

### 2. 语义用 role 动态属性声明，样式集中在 stylesheet.cpp

```cpp
label->setProperty("role", "hint");   // 小号提示字（颜色字号由皮肤给）
frame->setProperty("role", "card");   // 卡片：白底 + 1px 描边 + 10px 圆角
```

可用 role：`hint`（最浅小字）、`secondary`（次要说明）、`title`（小标题，Medium 字重）、
`chip`（紫色浅底标签）、`card`（卡片容器）、`hairline`（1px 分隔线）。
按钮的强调态（即「主操作按钮」，0.6.1 起为绿色）沿用既有约定：`button->setProperty("accent", true)`。

注意：`setProperty` 后若控件已经显示，需要 `style()->unpolish(w); style()->polish(w);`
让新属性生效；在构造函数里设置则不用。

## Tokens 字段速查

| 组 | 字段 |
|---|---|
| 表面 | `window`（窗体底）`surface`（卡片/菜单）`surfaceAlt`（按钮/表头）`input`（输入框/列表）`canvasBg` |
| 描边 | `border`（常规 hairline）`borderStrong`（需明确边界）`frame`（无边框窗口外圈） |
| 文字 | `text` / `textMuted` / `textFaint` 三级 |
| 强调 | `accent` `accentHover` `accentPressed` `onAccent` `accentSoft`（浅底）`onAccentSoft` |
| 主操作 | `primary` `primaryHover` `primaryPressed`（主确认按钮，与 accent 分工：紫管选中/进度/品牌，绿管主按钮） |
| 语义色 | `success` `warning` `danger` |
| 交互 | `hover` `pressed` `selection` `selectionText` |
| 画布 | `plotBg` `checkerA/B` `grid` `imageBorder` `placeholder` |
| 度量 | `radiusCard=12` `radiusControl=8` `radiusChip=5`，字号 `fontBody/Small/Hint`，基准 `fontPt` |

## 加一套皮肤的步骤

1. 打开 `src/ui/style/tokens.cpp`，仿照 `studioLight()` 写一个 `Tokens xxx()`：
   - 填 `id`（存 QSettings 的键，英文）、`name`（菜单显示名）、`dark`
   - 填全部颜色字段；度量字段不填就用默认值
2. 把它加进 `builtins()` 的列表（位置 = 菜单顺序）。
3. 重新编译。完事——菜单、QSS、调色板全部自动跟随。

## 兼容性

- 旧设置里的 `ui/theme = "dark"/"light"` 会在 `style::canonicalId()` 里映射到
  `studio-dark` / `studio-light`，用户升级后选择不丢。
- `theme::Mode`、`theme::setMode()`、`theme::fromName()` 等旧接口保留，
  只映射到对应的 studio 皮肤；新代码请用 id 接口。
- 测试工具可用环境变量选皮肤：`IMGLOOK_THEME=studio-light ./ui_test.exe …`。
