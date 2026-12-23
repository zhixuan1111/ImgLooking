# 递归打开文件夹 / 图片方案设计

> 状态：已实现（v0.29.0）
> 目标：让「打开文件夹」可以按需把子文件夹里的图片一起加入会话列表，且交互直观、不引入性能与安全风险。

## 1. 现状与问题

当前代码路径：

- `MainWindow::openFolderDialog()` → `QFileDialog::getExistingDirectory()` → `openPath(dir)`
- `MainWindow::openPath()` 对目录调用 `listImages(path)`，取 `m_files = files` 后 `loadFile(files.first(), true)`
- `imaging::listImages()` 使用 `QDir::entryInfoList(QDir::Files | QDir::Readable, QDir::NoSort)`，**只看一层**，然后按完整路径大小写不敏感排序

需要特别注意的两处「列表重建」：

1. `loadFile(rescan = true)` 里用 `listImages(QFileInfo(path).absolutePath())` —— 取的是**当前文件的父目录**，不是最初打开的文件夹。
2. 格式转换对话框关闭后（`mainwindow.cpp` 约 2715 行）同样用 `QFileInfo(m_currentPath).absolutePath()` 重建 `m_files`。

这两处若不同步改造，递归打开后只要翻到子目录里的图片再触发重扫，列表就会「缩水」回当前子目录。

其他相关点：

- 缩略图条 `FilmStrip::setFiles()` 显示 `QFileInfo(path).fileName()`，`item->setToolTip(path)` 悬停显示完整路径。
- 窗口标题 `updateTitle()` 用 `folderLabelFor(m_currentPath)` 显示当前文件所在文件夹名，递归时天然会显示子文件夹名，不需改动。
- `m_lastDir` 在 `loadFile()` 里写成当前文件父目录；递归打开时应记住**用户选的根目录**，否则下次对话框会落到子目录里。

## 2. 交互方案对比

| 方案 | 做法 | 优点 | 缺点 |
| --- | --- | --- | --- |
| A. 菜单勾选 + 设置开关（**推荐**） | 「文件」菜单加可勾选项「包含子文件夹」，与「设置 → 外观与窗口 → 窗口」开关双向同步，持久化 | 菜单一眼可见当前模式、临时切换不用进设置；偏好能记住；不改动原生文件对话框 | 菜单多一行 |
| B. 仅设置页开关 | 设置 → 窗口 加开关，打开文件夹时按设置执行 | 实现最简、界面最干净 | 临时想切一次得先打开设置页 |
| C. 拆成两个菜单项 | 「打开文件夹…」与「递归打开文件夹…」并列 | 一次性的选择最直白 | 菜单项变多、无偏好记忆；每次都要重新选 |

推荐 **方案 A**：菜单负责「当下切换 + 状态可见」，设置页负责「持久偏好」，两者同一个 `QSettings` 键，任一处改动同步另一处。默认关闭，保持现有行为不变。

不用 `QFileDialog::DontUseNativeDialog` 往对话框里塞复选框：会丢掉 Windows 原生对话框的路径栏与快速访问，且自绘风格与系统不一致。

## 3. 交互细节

1. **入口**
   - 菜单：`文件 → ☑ 包含子文件夹`（checkable `QAction`，与设置页开关双向同步）。
   - 设置：`设置 → 外观与窗口 → 窗口` 卡片新增一行「打开文件夹时包含子文件夹」，默认关闭；与「显示工具栏 / 显示缩略图条 / 窗口置顶 / 关闭按钮收进托盘」同一套样式。
   - 持久化键：`folder/recursive`（bool，默认 `false`）。
2. **打开后的反馈**
   - 状态栏：`已加载 128 张 · 来自 6 个子文件夹`；非递归时维持原状或提示 `已加载 32 张`。
   - 若结果为空，提示区分：`该文件夹及其子文件夹里没有支持的图片` / `该文件夹里没有支持的图片`。
   - 若触发上限截断，追加提示：`图片过多，仅加载前 5000 张`。
3. **缩略图条同名区分**
   - 递归模式下，仅当列表里存在重名文件时，给这些项显示 `子目录名/文件名`（相对根目录下的一段），其余仍显示文件名；悬停 tooltip 保持完整路径。
   - 这样既不会把普通截图场景的缩略图条弄乱，又不会让 `a01.jpg` 分不清来自哪个子目录。
4. **会话列表一致性**
   - 新增成员 `QString m_folderRoot` 与 `bool m_folderRecursive`，记录「本次从哪个根目录、以什么模式」打开。
   - `openPath(dir)`、`loadFile(rescan=true)`、格式转换后重建列表统一用 `m_folderRoot` + `m_folderRecursive`。
   - 拖放文件夹、命令行参数传目录、「在新窗口打开」都复用 `openPath()`，自动遵循同一模式。
   - 打开单个文件时把 `m_folderRoot` 清空、`m_folderRecursive` 置为当前偏好，避免残留上一次的文件夹上下文。

## 4. 扫描规则与性能保护

- 使用 `QDirIterator(root, nameFilters, QDir::Files | QDir::Readable, QDirIterator::Subdirectories)`。
- **不启用** `FollowSymlinks`：避免符号链接 / junction 造成死循环与越界扫描。
- **扩展名过滤**：复用 `imaging::imageExtensions()`，因此原有支持的图片、裸数据、SVG、Mermaid 等格式自动全覆盖。
- **跳过噪声目录**：`.git`、`.svn`、`node_modules`、`__pycache__`、`$RECYCLE.BIN`、`System Volume Information`，以及以 `.` 开头的隐藏目录（`.` 与 `..` 除外）。
- **排序**：按相对根目录的路径分段排序（目录顺序按路径、同一目录内按文件名大小写不敏感），保证同一文件夹的图片连续出现，比全路径字典序更符合直觉。
- **上限保护**：默认最多 5000 张，达到上限即停止遍历并在状态栏提示截断；设置页可改上限，填 0 即「不设上限」。防止误选整个盘符导致卡死或内存暴涨。
- **延迟加载**：只收集路径，不预解码图片；缩略图继续由 `FilmStrip` 现有异步调度按需生成，大文件夹不会一次性吃满内存。

## 5. 技术实现清单

| 文件 | 改动 |
| --- | --- |
| `src/core/imaging.h/.cpp` | 新增 `QStringList listImagesRecursive(const QString &dir, int maxFiles = 5000, int *outDirCount = nullptr, bool *outTruncated = nullptr)`；可与现有 `listImages()` 共享扩展名列表与排序工具 |
| `src/ui/mainwindow.h/.cpp` | 新增 `m_actRecursive`、`m_folderRoot`、`m_folderMaxImages`、`scanFolderImages()`、`displayNamesFor()`；菜单勾选同步 `QSettings`；`openPath()`/`loadFile(rescan)`/转换后重建统一以 `m_folderRoot` 为准；`m_lastDir` 记根目录；缩略图条重名去重 |
| `src/ui/dialogs/settingsdialog.h/.cpp` | 窗口卡片新增 `m_chkRecursive`、`m_folderMaxImages` 与 `recursiveFolderRequested(bool)` / `folderMaxImagesRequested(int)` 信号 |
| `tools/ui_test.cpp` | 新增用例：两级子目录扫描数量与排序、重名显示、上限截断、菜单与设置页同步、翻到子目录图片后列表不缩水、`m_lastDir` 记根目录 |
| `CHANGELOG.md` / `CMakeLists.txt` | 按版本号规则升 minor、写更新日志 |

## 6. 边界与风险

- 「包含子文件夹」只影响**打开文件夹**与随后的会话列表重建，不影响「打开单张图片」的邻居列表（仍是该文件所在目录）。
- 递归列表里若删除/移动某张图，现有 `removeCurrent()` 逻辑按 `m_currentPath` 删除并跳到相邻图，可正常工作。
- 已有 `最近打开` 记录文件夹路径，重开时按当时的设置模式执行；若希望「最近打开」记住当时的递归状态，需要额外把模式写进 recent 项（可选，非必需）。
- 5000 张上限已作为设置项，填 0 表示不设上限；噪声目录清单暂固定。

## 7. 已确认的实现口径

1. 采用**方案 A**：菜单勾选 + 设置页开关双向同步，持久化到 `folder/recursive`。
2. 默认**关闭**，保持原有「打开文件夹只看一层」的习惯。
3. 单次加载上限默认 **5000 张**，设置页可调整，填 **0** 表示「不设上限」（`folder/maxImages`）。
4. 隐藏目录与噪声目录固定跳过，暂不做成可配置项。
