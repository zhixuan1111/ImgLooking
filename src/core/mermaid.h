#pragma once

#include <QString>

// Mermaid 是 JavaScript 库（依赖浏览器 DOM 做排版），Qt 自身无法渲染。
// 本程序只做一件事：把源码交给内置的原生渲染库（merman，Rust 实现，
// 由 mermaid_native 以动态库方式加载）排版成 PNG / SVG，再走既有的
// 图片与 SVG 管线做显示、缩略图与格式转换。
//
// 不再依赖本机的 Node.js / mermaid-cli / Chromium：没有外部安装步骤，
// 也没有常驻进程。动态库缺失时 canRender() 为 false，界面只做提示。
namespace mermaid {

bool isMermaidPath(const QString &path);

// 深色画布适配：应用处于深色主题时置 true，渲染会改用 mermaid 的 dark 主题
// （默认主题的深灰文字/连线在深色棋盘格上看不清）。缓存键包含该状态，
// 切换主题后同源码会用新主题重新渲染。用户源码里自己写了 theme 的不干预。
void setDarkTheme(bool dark);

// 内置渲染库是否可用（动态库加载成功）。界面判断"能不能渲染"用它。
bool canRender();

// 把源文件渲染为缓存的 PNG（显示与缩略图用它：Qt 的 SVG 引擎是 SVG Tiny 1.2，
// 不认 mermaid 输出里的 <style> CSS，直接栅格化 SVG 会变成黑块）。
bool renderForDisplay(const QString &src, QString *pngPath, QString *error);

// 渲染为缓存的矢量 SVG（「导出为 SVG」时用它，避免把位图内嵌进 SVG）。
// 两个接口共享同一套缓存（内容哈希作键）。
bool renderVector(const QString &src, QString *svgPath, QString *error);

// 退出前调用：释放常驻引擎并卸载动态库。
void shutdown();

} // namespace mermaid
