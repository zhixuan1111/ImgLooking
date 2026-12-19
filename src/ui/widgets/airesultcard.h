#pragma once

#include <QFrame>
#include <QPoint>

class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTimer;
class QToolButton;
class QWidget;

namespace ai {
class Session;
}

// 浮层卡尺寸偏好（「设置 → 外观与窗口 → AI 结果浮层」里可调）。
// 高度是画布可用区域的百分比：太矮看不全长段落，太高会挡住图。
namespace aicard {

constexpr int kWidthMin = 320;
constexpr int kWidthMax = 720;
constexpr int kWidthDefault = 420;
constexpr int kHeightMin = 30;
constexpr int kHeightMax = 85;
constexpr int kHeightDefault = 58;

int preferredWidth();
int preferredHeightPct();
void setPreferredSize(int width, int heightPct);

} // namespace aicard

// ---------------------------------------------------------------------------
// 画布上的 AI 结果浮层卡
//
// 设计约束（来自交互方案）：
// - 不参与布局，只作为画布的覆盖层，出现 / 消失都不改变画布几何
// - 默认不抢焦点；点「展开」才进入右侧工作台
// - 结果属于别的图时只做展示，翻译 / 重试直接禁用，避免套用错图
// ---------------------------------------------------------------------------

class AiResultCard : public QFrame
{
    Q_OBJECT

public:
    explicit AiResultCard(ai::Session *session, QWidget *parent = nullptr);

    void present();   // 贴到右下角并显示
    void dismiss();   // 隐藏（不销毁）
    bool isOpen() const;

    // 设置页改了宽度 / 高度占比后调用：重新量一次尺寸，立刻生效
    void applyLayoutSettings();

signals:
    void expandRequested();
    void settingsRequested();
    void dismissed();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    void relayout();
    void refresh();
    void updateStatusOnly();
    void beginDrag(const QPoint &globalPos);
    void dragTo(const QPoint &globalPos);
    void setButtons();

    ai::Session *m_session = nullptr;
    QWidget *m_head = nullptr;
    QLabel *m_title = nullptr;
    QLabel *m_badge = nullptr;
    QLabel *m_status = nullptr;
    QPlainTextEdit *m_text = nullptr;
    QPushButton *m_copySrc = nullptr;
    QPushButton *m_copyTrans = nullptr;
    QPushButton *m_translate = nullptr;
    QPushButton *m_retry = nullptr;
    QPushButton *m_cancel = nullptr;
    QPushButton *m_expand = nullptr;
    QToolButton *m_close = nullptr;
    QTimer *m_tick = nullptr;

    QString m_fullTitle;
    QString m_bodyCache;

    // 拖动用「按下点 → 起始位置」的差量，不用「鼠标到窗口左上角的距离」：
    // 后者在拖动过程中一旦尺寸变化（结果刷新、设置调整）就会错位。
    QPoint m_pressGlobal;
    QPoint m_startPos;
    bool m_dragging = false;
    bool m_userMoved = false;
};
