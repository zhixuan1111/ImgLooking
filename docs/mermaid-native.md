# Mermaid 原生渲染（merman 后端）

0.12.0 引入。解决旧方案（mmdc / Node 常驻服务 + 无头 Chromium）启动慢、依赖重的问题。

## 架构

```
打开 .mmd → mermaid::renderForDisplay / renderVector
              │  缓存命中 → 直接用
              ├─ ① mermaid_native（merman.dll，纯本地，首选）
              ├─ ② Node 常驻服务（旧，保留）
              └─ ③ mmdc 单次调用（旧，保留）
```

- **DLL 来源**：开源库 [merman](https://github.com/Latias94/merman)（MIT / Apache-2.0）的
  `merman-ffi` crate（C ABI 3），用 Rust GNU 工具链编译：
  `cargo build -p merman-ffi --profile native-distribution --locked --no-default-features
   --features "all-diagrams,svg,png,system-fonts,native-runtime"`
  只依赖系统 DLL（msvcrt/kernel32/ws2_32），无 MinGW 运行时负担。
- **头文件**：`third_party/merman/merman.h`（ABI 3 生成物，与 DLL 版本绑定，勿手改）。
- **封装**：`src/core/mermaid_native.h/.cpp` —— `QLibrary` 动态加载，
  `merman_get_native_api` 做 ABI 摘要校验，引擎常驻（`engine_new_with_fonts`），
  调用串行化（FFI 层不可重入）。渲染入口只有 SVG / PNG 两个。

## 性能（实测，i7 笔记本 / Win11）

| 操作 | 旧路径 | 原生 |
| --- | --- | --- |
| 进程/引擎启动 | 每次数秒（Node + Chromium） | 一次 ~80ms，之后 0 |
| PNG（中文流程图，2x） | 秒级 | **90–140ms** |
| SVG | 秒级 | **15–30ms** |

**关键坑**：不预载字体时，merman 每次渲染都做环境字体发现（扫描系统字体做 CJK
回退），含中文的图每次 PNG 都要 ~1.4s。解法：建引擎用 `engine_new_with_fonts`
显式传入雅黑 / Arial / Consolas 的字体字节，一次性安装字体上下文，10 倍提速。

## 兼容与回退

- DLL 缺失 / ABI 不匹配 / 单图渲染失败 → 自动走 ②③，功能不回退。
- `IMGLOOKING_MERMAID_BACKEND=legacy` 强制走旧路径（排障用）。
- 界面判断「能否渲染」统一走 `mermaid::canRender()`（原生或 mmdc 任一可用即可），
  文件关联、缩略图扩展名、粘贴建图、帮助弹窗都已接入。

## 打包

`package.bat` 会把 `build\merman_ffi.dll` 带进 dist（可选件）。DLL 用
`native-distribution` profile（LTO + strip）压体积；`tools/mermaid_test.cpp`
是计时与三类图（流程 / 时序 / 类）回归工具，带中文样例。

## 已验证的写法差异（0.13.0 排查记录）

以下两类「渲染不对」经对比实验确认**与 merman 无关**（旧 mmdc 路径输出一致），
都是 Mermaid 源码写法问题，且 merman 对修正后的写法支持良好：

1. **Gantt 横轴日期重叠**：merman 的自动刻度算法与 mermaid.live 完全一致
   （每 2 天一个、相同的日期序列），重叠的真正根因是**画布宽度**——merman 默认
   固定 800px，19 个刻度间距只有 ~34px，装不下 ~55px 的日期文字；mermaid.live
   按编辑器宽度（~1100px）出图所以显示正常。

   **0.13.1 起程序自动处理**：渲染 gantt 时按任务跨度（时长 token 累加 /
   ISO 日期跨度取大者，每天约 52px，上限 2400px）前置 `useWidth` init 指令，
   原始代码无需任何配置；源码里已写 `useWidth` 的尊重用户写法。
   merman 的 options_json 不认图型配置，只能以指令注入（可与自己已有的
   init 指令共存，实测无冲突）。旧路径常驻服务有同样逻辑。

   手动放宽刻度仍然有效：`%%{init: {"gantt": {"tickInterval": "1week"}}}%%`。
   注意：YAML frontmatter 写法（`---` 开头的 config 块）merman 与本机
   mermaid 12.2.0 均不支持，会解析失败，别用。

2. **architecture-beta 方框里没图标**：`service web[Web前端]` 的方括号里是
   **显示名**，图标要写在圆括号里（iconify 图标名）：

   ```
   service web(internet)[Web前端] in app
   service db(database)[数据库] in data
   ```

   不写图标时方框留空、名字显示在方框下方是官方标准行为，不是缺陷。
