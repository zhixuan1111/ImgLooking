#pragma once

#include <QByteArray>
#include <QString>

// Mermaid 的**原生**渲染后端（merman，Rust 实现，MIT/Apache-2.0）。
//
// 直接调 merman 动态库，纯本地计算：无 JS 运行时、无浏览器、无外部安装，
// 进程启动也不需要先拉起 Node。
//
// 设计约束：
// - DLL 缺失或 ABI 不匹配时 available() 返回 false，上层给出「渲染库未加载」
//   的提示（不再回退到 Node / mermaid-cli 那条老路）。
// - 引擎实例常驻复用（首次创建约几十毫秒，之后每次渲染不再付这个成本），
//   调用串行化，避免 FFI 层重入。
namespace mermaid {
namespace native {

// 尝试加载 DLL 并建好常驻引擎。失败不抛异常，错误见 loadError()。
bool available();
// 最近一次加载失败的原因（供日志 / 界面提示）
QString loadError();

// 深色画布适配：true 时渲染前给源码前置 theme dark 的 init 指令
// （mermaid 默认主题的深灰文字 #333 / 连线 #28253D 在深色棋盘格上看不清）。
// 用户源码里自己写了 theme 的完全不干预。
void setDarkTheme(bool dark);

// 渲染为 PNG 字节。scale=2 等价于旧路径的 -s 2（2 倍分辨率）。
bool renderPng(const QByteArray &source, int scale, QByteArray *png, QString *error);
// 渲染为 SVG 文本
bool renderSvg(const QByteArray &source, QByteArray *svg, QString *error);

// 退出前调用：释放引擎并卸载 DLL
void shutdown();

} // namespace native
} // namespace mermaid
