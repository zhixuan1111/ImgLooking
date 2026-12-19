# ImgLooking（C++ / Qt 5 版）

Python / PyQt6 原型的 C++ 移植版，面向 **Windows 10 / 11（64 位）**。
图像解码只用 **Qt Widgets** 与系统组件，无第三方图像库；YUV 编解码全部自行实现，
与 Python 版逐字节一致。Mermaid 由随包分发的 merman 动态库渲染，不需要 Node.js
或浏览器。

## 功能

- **查看**：JPEG / PNG / GIF / WebP / BMP / TIFF / ICO / SVG / PPM；动图播放（GIF / 动态 WebP）
- **专业格式**：11 种 YUV 布局（I420 / YV12 / NV12 / NV21 / I422 / NV16 / I444 / YUYV / UYVY / YVYU / GREY）
  与 Y4M（自动解析头，零配置打开）；BT.601 / 709 / 2020 × Limited / Full 任意组合；
  **裸 RGB 像素流** 10 种（RGB888 / BGR888 / RGBA / BGRA / ARGB / ABGR / RGB565 / BGR565 /
  RGB555 / BGR555，扩展名 .rgb .raw .rgba .bgra .argb .abgr .rgb565 .bgr565 .rgb555 .bgr555），
  既能读也能导出（转换窗口可选「RGB 裸像素流」，固定 RGB888 写出）；
  裸数据没文件头，参数填错可随时用「文件 → 重置参数」（`Ctrl+Shift+Y`）
  改回来；打开失败时也会就地提示重填，不用关掉重开；
  **H.264 / H.265 裸 I 帧**（扩展名 .264 .265 .h264 .h265 .hevc .iframe；264 用系统 Media
  Foundation，265 用内置 libde265 静态库软解、零系统依赖；多 IDR 帧文件取第一帧，
  帧数在工具面板的「信息」页显示；对 SPS 中 VUI 损坏的非标准 265 流自动宽松重试，
  ffmpeg / pyav 拒解的文件也能出图）
- **工具**：格式转换（单张 / 批量，含 **导出 YUV**）、区域截图（自动进剪贴板）、
  取色放大镜（HEX / RGB / 坐标）、RGB / 亮度直方图、EXIF（JPEG APP1 / PNG eXIf，自实现解析）
- **文件关联**：「文件 → 文件关联…」按分组勾选要设为默认打开方式的扩展名，
  只写当前用户注册表（HKCU），无需管理员权限；每个扩展名显示当前归属，
  应用后自动用系统权威接口校验并如实汇报结果，同一对话框可解除关联。
  扩展名同时登记进 `OpenWithProgids`，让 ImgLooking 出现在系统
  「打开方式」与「设置 → 默认应用」的候选列表里。
  **Win10/11 的「用户选择」限制**：曾被用户手动指定过默认程序的扩展名
  （如 .png / .jpg）由系统哈希保护，Win11 24H2 起更会主动恢复，
  任何程序都无法直接改写——这类扩展名在对话框里会标出，应用后需到
  系统设置 → 应用 → 默认应用，搜索扩展名并选择 ImgLooking（一键直达）
- **单实例**：默认只有一个窗口，重复双击 / 「打开方式」再打开会把路径转给已运行的窗口
  （`Local\` 命名互斥量 + `WM_COPYDATA` 转发，不使用 QtNetwork，无新增 DLL）；
  转发时自动还原最小化、置前，并把窗口标题切到新目标。需要并排比对时用
  「文件 → 在新窗口打开」（`Ctrl+Shift+N`）或
  `ImgLooking.exe --new-instance <路径>` 强制开新窗口。
  窗口标题与状态栏都带文件夹名（`文件夹 / 文件.png — ImgLooking`），
  即使多开也能一眼区分谁在看哪个目录
- **粘贴为图片**（`Ctrl+V`）：剪贴板里是 Mermaid 或 SVG 源码（带不带
  Markdown 围栏都行）时直接渲染显示；是位图（截图等）也能粘贴查看。
  粘贴出来的是临时文档，标题显示「剪贴板 · Mermaid」等，
  「保存为…」「格式转换…」照常可用——Mermaid / SVG 源另存为 SVG 时
  输出真正的矢量（不是位图内嵌）。临时文件不进「最近打开」。
  可以**连续粘贴**多段代码：每次粘贴追加成一组临时文档，缩略图条里
  按「Mermaid 1 / Mermaid 2 …」列出，随时左右切换比对。
- **版本号**：「帮助 → 关于」显示当前版本（如 `0.2.0`）。版本号单一来源是
  `CMakeLists.txt` 的 `project(ImgLooking VERSION x.y.z)`，构建时生成
  `src/core/version.h`，同时注入 exe 的 Windows 版本资源与「关于」文本，
  不需要在多处手改
- **皮肤**：四套主题——「暖白 · 浅色」「暖黑 · 深色」（0.6.0 的新视觉语言：
  暖白底、低对比描边、紫色强调、500 字重小标题）与「经典 · 深色 / 浅色」（0.5.0 旧配色）。
  「查看 → 外观」切换，选择记忆在 QSettings；所有自绘控件实时跟随。
  皮肤 = 一张令牌表（`src/ui/style/tokens.cpp`），加一套皮肤不用改任何界面代码，
  详见 `docs/theme-system.md`
- **像素信息**：状态栏悬停显示 x / y / R / G / B / Y / U / V / HEX
  （YUV 按 BT.601 Limited 换算，悬停标签可见说明）
- **HEIF/HEIC**：Windows 上通过系统 WIC（「HEIF 图像扩展」）解码显示；
  导出 HEIF 仅在系统提供 HEIF 编码器时出现（Windows 通常只带解码）
- **SVG**：`QSvgRenderer` 栅格化显示（小图放大到 1024、中等图到 2048，缩放观看不发虚），
  缩略图 / 直方图 / 取色 / 转出 PNG·JPEG 等全部可用；SVG → SVG 原样复制保留矢量；
  位图 → SVG 以**内嵌 PNG** 写入合法 SVG 容器（不做矢量描摹，界面有提示）
- **Mermaid**：打开 .mmd / .mermaid 由随包分发的 **merman 动态库**（Rust 实现的
  原生渲染器）直接排版，**不需要 Node.js / mermaid-cli / 浏览器**，也不起常驻进程。
  显示用渲染出的 PNG（Qt 的 SVG 引擎是 SVG Tiny 1.2，不认 mermaid 的 `<style>` CSS）；
  导出 SVG 拿到的是**矢量**文件。渲染结果按内容哈希缓存，二次打开直接命中。
  渲染库缺失（`merman_ffi.dll` 不在安装目录）时会明确提示，而不是让用户去装环境。
- **托盘常驻**：点窗口右上角的叉**不再退出**，而是收进系统托盘（任务栏按钮消失），
  程序继续在后台；左键单击 / 双击托盘图标或「显示主窗口」把窗口叫回来。
  **彻底退出**有三种方式：右键托盘图标 →「彻底退出」、「文件 → 退出」、`Ctrl+Q`。
  不想这样可以在托盘右键菜单里取消「关闭按钮收进托盘」，之后点叉就直接退出。
  托盘不可用的环境（远程会话、某些精简桌面）会自动退回「点叉即退出」，不会出现
  窗口藏起来找不回来的情况。重复启动程序（例如在资源管理器双击图片）即使窗口收在
  托盘里，也会被唤到前台并打开新图。
- **局域网传图**：`工具 → 局域网传图…`，同一局域网内两台 ImgLooking 互发照片。
  对方打开「允许接收」即出现在设备列表（也可手动填 IP），发送需对方确认
  （面板卡片或右下角提示条，8 秒不响应自动拒绝）；接收默认存到
  `图片\ImgLooking 接收`，可改。详见 `docs/lan-transfer-design.md`
- **图片 URL**：`工具 → 图片 URL…`（Ctrl+Shift+U）在右侧面板粘贴图片 URL 直接加载显示，
  或把当前 / 选中的图片生成本机分享链接（对象存储在本机、内置 HTTP 服务直接提供访问，
  无需登录，到期 / 撤销立即失效）。支持取消、进度、失败重试、重复生成（先成功后切换旧链接）、
  复制纯链接 / Markdown、撤销、移除并撤销、到期倒计时、从自己的分享链接回读；
  默认移除 EXIF 与定位信息，可设置端口 / 对外地址 / 有效期 / 大小上限 / 是否记住历史。
  详见 `docs/image-url-design.md`
- **右键菜单**：画布与缩略图条右键即可「复制图像 / 另存为 / 移除此临时图 /
  在资源管理器中显示」——移除只对剪贴板粘贴出来的临时文件生效，双重校验，
  任何真实文件都不可能被它删掉；粘贴残留（3 天前）会在启动后自动清理
- **体验**：无边框窗口（最小化 / 最大化 / 关闭按钮在右上角，顶栏可拖动、
  双击最大化、贴边可缩放）；**窗口置顶**（右上角图钉按钮或「查看」菜单，原生 SetWindowPos
  实现不闪烁，激活时图钉高亮）；**工具栏 / 缩略图条可折叠**（「查看」菜单或 Ctrl+Shift+T /
  Ctrl+Shift+F，状态记忆）；**画布左右翻页按钮**（平时隐藏，鼠标移到画布左右边缘浮现，
  单文件时不显示）；**设为桌面背景**（「文件」菜单或 Ctrl+Shift+W，按屏幕分辨率居中裁切，
  可一键还原）；子对话框全部无边框自绘标题栏
  （FramelessDialog：图标 + 标题 + 关闭，可拖动，带投影），消息框同步替换；
  **工具面板**（右侧停靠：信息 / 直方图 / AI / 图片 URL 四个页签合并为一行顶部导航）可从「查看 → 工具面板」（Ctrl+I）重新打开、光标锚点滚轮缩放、拖拽平移、
  像素网格（G，放大到 6 倍以上才画，线色按底下像素的明暗自适应，深色 / 浅色图上都看得见）、
  缩略图胶片条（懒加载）、拖放打开、最近文件、深色主题、全屏；
  统一字号阶梯（页面标题 / 条目标题 / 正文与控件 / 辅助信息 / 徽标标签 / 等宽六档），
  可在「设置 → 外观与窗口 → 字号」逐档拖动即时生效（默认 16 / 14 / 13 / 12 / 11 / 13 px）；
  界面图标全部 QPainter 现画，应用图标由 `tools/makeicon` 生成

## 运行环境与外部依赖

程序本身是「绿色版」：**不需要安装**，解压 `dist\ImgLooking-win64.zip` 后双击
`ImgLooking.exe` 即可。但有三类外部条件，缺了会出现对应的功能不可用 —— 下面分别说明
**怎么获取、放在哪里、缺失时程序怎么提示**。

### 一、必须随程序一起的 Qt 运行库（安装包里已带）

| 文件 / 目录 | 作用 |
| --- | --- |
| `Qt5Core.dll` `Qt5Gui.dll` `Qt5Widgets.dll` `Qt5Svg.dll` | Qt 运行库（SVG 显示 / 转换必需） |
| `Qt5Network.dll` | 网络模块（AI 识图 / 翻译的 HTTPS 请求） |
| `libssl-1_1-x64.dll` `libcrypto-1_1-x64.dll` | OpenSSL 1.1 运行库（Qt 5.15 的 HTTPS 全靠它） |
| `libgcc_s_seh-1.dll` `libstdc++-6.dll` `libwinpthread-1.dll` | MinGW 运行库（因此**不需要**装 VC++ Redistributable） |
| `platforms\qwindows.dll` | Windows 平台插件，缺了程序直接起不来 |
| `imageformats\*.dll` | JPEG / GIF / WebP / TIFF / ICO 等解码插件 |
| `iconengines\qsvgicon.dll` | SVG 图标引擎 |

**放置位置**：必须保持安装包内的**相对目录结构**（`platforms\`、`imageformats\`、
`iconengines\` 是子目录，不能拍平到根目录），整个文件夹一起移动。
自建部署时可用 `package.bat` 生成这套结构，或从 `E:\Qt\5.15.2\mingw81_64`
手工复制（不要用 `windeployqt`，它会误判 MinGW 插件为 debug 版）。

**缺失时**：程序根本启动不了，Windows 弹「找不到 Qt5Core.dll」/
「This application failed to start because no Qt platform plugin could be initialized」。
→ 说明只拷了 exe，把整个 `dist\ImgLooking` 文件夹一起拷走。

**只缺 OpenSSL 时**：程序能正常打开图片，但所有 AI 请求都失败，
报错原文是 `请求失败（HTTP 0）：TLS initialization failed`。Qt 5.15 的 HTTPS
必须由 `libssl-1_1-x64.dll` + `libcrypto-1_1-x64.dll`（1.1.x，64 位，必须成对）提供，
而 Qt 安装包本身不带。`package.bat` 会从 `E:\Qt\Tools\QtCreator\bin` 取 1.1.1q 一并打包，
缺这份文件时打包直接报错；手工部署时把这两个 DLL 放到 exe 同目录即可。
装好后可在「设置 → 大模型 → 网络与证书」看到 `HTTPS 可用（OpenSSL 1.1.1q）`，
缺库时那里会用红字直接写明缺哪个文件。

> 注意：开发机 PATH 里若恰好有别的软件带的旧版 OpenSSL，`build\ImgLooking.exe`
> 可能"看起来能连"；拷到没有 Qt 环境的机器上才会暴露。以发布目录里是否带这两个
> DLL 为准。

**HTTPS 连不上的另外两个常见原因**（设置 → 大模型 → 网络与证书 里可一并处理）：

- **系统代理**：Qt 默认不读 Windows 代理设置。开着 Clash / V2Ray 却直连，
  表现为一直超时 —— 勾选「遵循系统代理」（默认已勾）。
- **自签 / 企业内网证书**：公司 OpenResty 等网关若用内部 CA 或自签证书，
  Qt 会严格校验并拒绝 —— 勾选「信任自签名证书」可跳过校验（会失去中间人防护，
  仅在明确知道自己连的是哪个网关时使用）。

### 二、系统组件（Windows 自带，HEIF / H.265 需要额外扩展）

| 依赖 | 用途 | 获取方式 |
| --- | --- | --- |
| **WIC**（Windows Imaging Component） | HEIF / HEIC 解码 | Windows 自带，无需安装 |
| **Media Foundation** | H.264 裸 I 帧解码 | Windows 10 自带，无需安装 |
| **「HEIF 图像扩展」** | 解码 .heic / .heif | Microsoft Store 搜索「HEIF 图像扩展」免费安装 |
| **libde265**（内置） | 解码 .265 / .h265 I 帧 | 已随程序内置（vendor 静态库，LGPL-3.0），**无需安装任何系统扩展** |
| GDI / DirectWrite | 绘制、字体 | Windows 自带 |

**缺失时**：打开 `.heic` 会弹出提示——

> **缺少 HEIF 解码组件**
> 本机没有可用的 HEIF/HEIC 解码器。在 Microsoft Store 搜索并安装：HEIF 图像扩展
> （解码必需）、HEVC 视频扩展（部分 HEIC 还需要）。
> 其他格式（JPEG / PNG / WebP / SVG 等）不受影响。

状态栏同时显示「缺少系统 HEIF 解码组件，无法打开该文件」。
**输出** HEIF 需要系统带 HEIF **编码器**（Windows 通常只有解码器），
所以「格式转换」里一般不会出现 HEIF 选项，这是正常现象。

### 三、Mermaid：内置渲染，无需安装

Mermaid 是 JavaScript 库，靠浏览器 DOM 排版，Qt 无法自行渲染。本程序把这件事
交给随包分发的 **merman 动态库**（`merman_ffi.dll`，Rust 实现）：纯本地计算，
不需要 Node.js、mermaid-cli 或 Chromium，也没有常驻进程。

- 安装包里已包含该 DLL，装在 `ImgLooking.exe` 同目录即可，无需任何额外步骤。
- 如果这个 DLL 缺失（比如只拷了 exe），打开 .mmd 会提示「内置 Mermaid 渲染库未加载」，
  重新解压完整程序包即可恢复。
- 渲染结果缓存在 `%LOCALAPPDATA%\ImgLooking\ImgLooking\cache\mermaid\`
  （按文件内容哈希命名，删掉只是下次重新渲染）。
- **程序不需要联网**——SVG 头部的 `xmlns="http://www.w3.org/2000/svg"`
  只是 XML 命名空间标识符，不会发起任何网络请求。

**其余功能（常见图片、SVG、YUV、HEIF）与 Mermaid 完全独立。**

## 构建

环境要求：Qt 5.15（mingw81_64 或 msvc2019_64 均可）+ CMake ≥ 3.16 + 对应编译器。

```bat
:: Windows（本机已配好，双击 build.bat 即可）
build.bat

:: 或手动
cmake -S . -B build -G Ninja ^
  -DCMAKE_PREFIX_PATH=E:/Qt/5.15.2/mingw81_64 ^
  -DCMAKE_CXX_COMPILER=E:/Qt/Tools/mingw810_64/bin/g++.exe ^
  -DCMAKE_MAKE_PROGRAM=E:/Qt/Tools/Ninja/ninja.exe
cmake --build build

:: 运行（开发时需要 Qt 的 DLL 在 PATH 里）
run.bat

:: 打包成绿色文件夹（exe + 所需 DLL，非单文件），产物 dist\ImgLooking
package.bat
```

**支持范围**：只面向 Windows。HEIF / HEIC 走系统 WIC 解码器，窗口置顶、
桌面背景、文件关联也都用 Windows 原生接口；代码里平台相关部分统一用 `Q_OS_WIN`
隔开，但不提供 Linux 构建与支持。

也可以直接用 **Qt Creator** 打开 `CMakeLists.txt` 构建。

> 新增含 `Q_OBJECT` 的类后如果 moc 报未定义符号，删除 `build/*_autogen` 目录重新构建即可
> （AUTOMOC 对后加文件的已知小坑）。
>
> 无边框窗口的两个坑：
> 1. `restoreGeometry` 会留下脏的窗口状态缓存，导致无边框窗口第一次
>    `showMaximized()` 无效——恢复后补一句 `setWindowState(Qt::WindowNoState)`；
> 2. 应用级 eventFilter 里调用 `menuBar()` / `statusBar()` 会触发懒创建，
>    创建过程又发事件进过滤器，无限递归爆栈——必须缓存指针。
>
> 历史教训：`QSet(QImageWriter::supportedImageFormats().begin(),
> QImageWriter::supportedImageFormats().end())` 这种写法，begin/end 来自两个
> 不同的临时 QList（按值返回），区间构造直接越界读——点「格式转换」就段错误。
> 按值返回的容器必须先落到具名变量再取迭代器。

## 工程结构

```
src/
  core/            不依赖 Widgets 的核心层（可独立移植）
    yuv.{h,cpp}      11 种 YUV 解码 / 编码、Y4M、色彩矩阵与量化、尺寸推断
    imaging.{h,cpp}  文件加载、缩略图、直方图、扩展名管理
    exif.{h,cpp}     EXIF 解析（TIFF IFD 遍历，JPEG / PNG 容器）
    converter.{h,cpp} 格式转换（含 YUV 导出）
    assoc.{h,cpp}    文件关联（HKCU 注册表、ProgID、状态查询 / 解除）
    singleinstance.{h,cpp} 单实例：命名互斥量 + 消息窗口 + WM_COPYDATA 转发
    version.h.in     → 由 CMake 生成 version.h（版本号唯一来源）
  ui/
    mainwindow.{h,cpp}  主窗口、菜单 / 工具栏 / 停靠面板 / 快捷键 / 设置
    canvas.{h,cpp}      自绘画布：缩放平移、像素网格、取色放大镜
    filmstrip.{h,cpp}   缩略图胶片条（只解码可见项）
    panels.{h,cpp}      信息 / EXIF 表格、直方图绘制
    theme.{h,cpp}       皮肤门面：应用/切换、取色、主题变化广播
    style/              皮肤令牌（tokens）与全应用唯一样式表（stylesheet）
    icons.{h,cpp}       QPainter 矢量图标
    dialogs/            YUV 参数、格式转换、截图覆盖层
dialogs/
  framelessdialog   无边框对话框基类 + msgbox 消息框（替代 QMessageBox）
resources/
  app.ico           多尺寸应用图标（makeicon 生成），exe 内嵌 + qrc 各一份
  app.rc.in         windres 资源：图标 + VERSIONINFO
  app.qrc           Qt 资源：任务栏 / 窗口图标
tools/
  makeicon.cpp      生成 app.ico（16–256 共 9 个尺寸，PNG 载荷）
  core_test.cpp    核心层自测（解码 md5 / 原始导出 / 编码 / 转换）
  ui_test.cpp      无头 UI 自测（截图核对；IMGLOOKING_CAPTURE_LOADING=1 可拍「加载中」提示层）
  convertcheck.cpp 回归测试：构造格式转换对话框并逐项切换
  svgcheck.cpp     回归测试：SVG 显示（栅格化/缩略图/直方图）与双向转换
  bench.cpp        性能基准：拆解解码 / EXIF / 直方图 / 缩略图各阶段耗时
  loadtime.cpp     端到端耗时：openPath 阻塞、就绪延迟、最大卡顿、--stress 快速切换
```

## 性能设计

- **加载**：> 400 万像素的图在后台线程解码，`openPath` 立即返回，
  画布显示「正在加载…」提示层，界面保持 60fps；切图时旧请求自动作废
- **直方图**：直接按图像原生格式逐行统计（不再强制转 RGB888），
  大图按 2×2 / 3×3 抽样（形状几乎不变），24MP 从 ~195 ms 降到 ~20 ms
- **缩略图**：后台线程解码 + 内存缓存（按路径/大小/修改时间/规格失效），
  主图解出后直接把 208px 小图喂给胶片条，不再重复解码
- **加载路径二分**：小图（≤ 400 万像素）同步解码，省一次事件循环往返

24MP JPEG / PNG 端到端约 450–500 ms 就绪（其中 UI 阻塞 < 3 ms），
6MP 约 130 ms；`bench` 与 `loadtime` 可复测。

## 正确性验证

与 Python 版（`F:\py_project\ImgLooking`）做过自动比对（`build/compare.py`）：

- **解码**：9 种格式 × 2 矩阵 × 2 量化范围 = 36 组，逐字节一致（最大像素差 0）
- **编码**：同样 36 组，导出的 `.yuv` 与 Python 版逐字节一致
- PNG 导出 YUV：1600×1000 I420 = 2,400,000 字节，精确等于 `w*h*1.5`

```bash
# 重新跑比对（需要 Python 版环境）
python build/compare.py
```

## 快捷键

`Ctrl+O` 打开 · `←/→` 翻页 · `0/1` 适应窗口/实际大小 · `Ctrl+= / Ctrl+-` 缩放 ·
`L/R` 旋转 · `H/V` 翻转 · `P` 取色器 · `G` 像素网格 · `Space` 播放暂停 ·
`Ctrl+T` 格式转换 · `Ctrl+Shift+A` 截图 · `Ctrl+S` 保存 · `Ctrl+W` 关闭当前文件 ·
`Ctrl+Shift+Y` 重置参数 · `Ctrl+Shift+W` 设为桌面背景 · `Ctrl+Shift+N` 在新窗口打开 ·
`Ctrl+V` 粘贴剪贴板（Mermaid / SVG 代码或图片） ·
`Delete` 移除当前粘贴的临时图（仅粘贴图生效，真实文件不受影响） ·
`Ctrl+Shift+L` 把当前图发送到局域网内的另一台 ImgLooking ·
`Ctrl+Q` 彻底退出（点窗口的叉只是收进托盘） ·
`Ctrl+Shift+T` 工具栏 · `Ctrl+Shift+F` 缩略图条 · `F11` 全屏 · `F1` 快捷键列表

## 已知限制

- YUV 缩略图：同尺寸可整除的歧义格式（如 YV12 ↔ I420、YUYV ↔ I422）无法从文件本身区分，
  胶片条按「上次参数 / 扩展名」解码，无法确定时显示占位图；打开后以参数对话框为准
- **裸 RGB / RAW 必须给宽高**：没有文件头，`字节数 = 宽 × 高 × 每像素字节数` 只是一个方程，
  同一个文件能对应多种宽高。程序能做的是：按扩展名定**格式**、按字节能算出**总像素数**，
  对话框里勾选「改一边自动算另一边」后只需填一个数，另一边自动反推；
  若文件大小与上次参数吻合则直接复用，不弹框。`.raw` 是 YUV 和 RGB 共用的扩展名，
  默认按 RGB888 猜，猜错在对话框里换格式即可（有实时预览）
- 10bit YUV（P010 等）尚未支持
- **H.264/H.265 I 帧**：只解 IDR / CRA 关键帧，不是视频播放器；`.iframe` / `.raw` 风格的
  无扩展名信息文件靠内容嗅探分辨 264/265（SPS/PPS/VPS 的 NAL 头结构差异）。
  编码宽高按宏块/CTB 对齐（如 1080 → 1088），程序会解析 SPS 的裁剪窗口
  （264 frame_cropping / 265 conformance window）自动裁回真实显示尺寸，无绿边。
  H.264 用系统 Media Foundation；**H.265 用内置的 libde265 静态库软解**
  （`vendor/libde265`，裁剪自上游 1.1.3，LGPL-3.0），不需要装系统扩展。
  解码鲁棒性：单帧解不出自动尝试后续 I 帧；解码错误不中断，尽力从受损流抢出图像。
  工具面板的「信息」页会显示 I 帧的码流信息（QP / Profile / Level / NAL 数 / 帧字节），QP、
  Profile 等直接从 SPS/PPS/slice 头解析，不依赖解码器。
  仅支持 8bit 4:2:0（Main10 等高比特深度会报「不支持的 H.265 格式」）
- HEIF 依赖系统 WIC 与「HEIF 图像扩展」（见上文「运行环境与外部依赖」），
  且只能解码、通常无法编码；AVIF 尚未支持
- Mermaid 由随包的 `merman_ffi.dll` 渲染，缺这个 DLL 时只影响 `.mmd` / `.mermaid`，
  其他格式不受影响
- 打包发布：`package.bat` 产出 dist\ImgLooking（约 34 MB，含 exe + Qt DLL +
  图像格式插件）；不要用 windeployqt——它会把 MinGW 版 Qt 插件误判成
  debug 版而拒绝部署（"Unable to find the platform plugin"）
