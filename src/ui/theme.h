#pragma once

#include <QColor>
#include <QObject>
#include <QString>
#include <QVector>

#include "ui/style/tokens.h"

class QApplication;

// ---------------------------------------------------------------------------
// 主题门面
//
// 分三层，改哪层都不会牵连另外两层：
//   style/tokens.h/.cpp      皮肤的数值（颜色、圆角、字号）—— 加皮肤只改这里
//   style/stylesheet.cpp     控件长什么样（QSS 规则）—— 调外观只改这里
//   theme.h/.cpp（本文件）    应用/切换、向自绘控件广播变化
//
// 业务代码只调 theme::bg() 这类取色函数或用 role 动态属性，
// 不写死颜色，也不拼样式表。
// ---------------------------------------------------------------------------
namespace theme
{

// 兼容旧接口：仅表示亮/暗，不再代表具体皮肤
enum class Mode
{
    Dark,
    Light
};

struct Info
{
    QString id;   // "studio-light"
    QString name; // 「暖白 · 浅色」
    bool dark = false;
};

// 可供选择的皮肤（顺序即菜单顺序）
QVector<Info> available();
QString defaultId(); // 没存过设置时用哪套
QString currentId(); // 当前生效的皮肤 id
const style::Tokens &tokens();

// 应用 / 切换皮肤：id 找不到就退回默认皮肤，不会让界面变成无样式
void apply(QApplication &app, const QString &id);
void setTheme(QApplication &app, const QString &id);

// —— 兼容层（0.5.0 及更早的调用点）——
void apply(QApplication &app, Mode mode);
void setMode(QApplication &app, Mode mode);
Mode mode();
QString name(Mode m);
Mode fromName(const QString &n, Mode fallback = Mode::Dark);

// —— 取色（自绘控件用）——
QColor bg();       // 窗口 / 工具栏 / 状态栏底色
QColor panel();    // 面板 / 卡片
QColor panelAlt(); // 次级面板 / 交替行
QColor border();
QColor frame(); // 无边框窗口的外框
QColor text();
QColor textDim();
QColor textFaint();
QColor accent();
QColor accentDim();
QColor hover();
QColor pressed();
QColor input();
QColor selection();
QColor selectionText();
QColor canvasBg();
QColor plotBg();
QColor checkerA();
QColor checkerB();
QColor imageBorder();
QColor placeholderIcon();
QColor danger();
QColor success();

// 界面字号阶梯（外观页可逐级调整，存 ui/font* 键，跨皮肤共享）
struct FontSizes
{
    int page = 16;  // L1 页面标题
    int item = 14;  // L2 条目标题
    int body = 13;  // L3/L4 正文、控件
    int small = 12; // L5 辅助信息
    int hint = 11;  // L6 徽标 / 胶囊
    int mono = 13;  // 等宽文本
};

FontSizes defaultFontSizes();
FontSizes fontSizes();                 // 当前生效值（默认 + 用户设置，已限幅）
void setFontSizes(const FontSizes &s); // 落盘并立即重新应用当前皮肤

// 主题切换通知：自绘控件连上后 update()，主窗口负责重建图标
class Notifier : public QObject
{
    Q_OBJECT

public:
    void notify()
    {
        emit changed();
    }

signals:
    void changed();
};

Notifier *notifier();

} // namespace theme
