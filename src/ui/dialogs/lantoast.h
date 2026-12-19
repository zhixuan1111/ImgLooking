#pragma once

#include <QWidget>

class QLabel;
class QPushButton;
class QTimer;

// ---------------------------------------------------------------------------
// 右下角提示条：收到传图请求且传图面板未打开时出现。
//
// - 无边框置顶、不抢焦点（WA_ShowWithoutActivating），屏幕右下角滑入
// - 底部一条 2px 主题色（accent）细进度条：右端锚定、右边缘向左收缩，
//   缩到 0（30 秒）自动关闭并视为拒绝 —— 与面板内请求卡片的自动拒绝同语义
// - 点「接收」直接开始传输；点「查看」打开传图面板看文件清单再决定
// ---------------------------------------------------------------------------
class LanToast : public QWidget
{
    Q_OBJECT

public:
    explicit LanToast(QWidget *parent = nullptr);

    void present(const QString &peer, int fileCount, qint64 totalBytes);
    void dismiss(); // 提前关闭（点了按钮 / 打开了面板），不算拒绝
    qint64 remainingMs() const
    {
        return m_left;
    } // 关闭前剩余倒计时，供面板接续

signals:
    void accepted();
    void inspectRequested();
    void autoRejected();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void reposition();

    QLabel *m_title = nullptr;
    QLabel *m_detail = nullptr;
    QPushButton *m_accept = nullptr;
    QPushButton *m_inspect = nullptr;
    QTimer *m_tick = nullptr;
    qint64 m_total = 8000; // 倒计时时长 ms
    qint64 m_left = 8000;  // 剩余 ms
};
