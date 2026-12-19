#pragma once

#include <QDialog>
#include <QPoint>

class QFrame;
class QHBoxLayout;
class QLabel;
class QToolButton;
class QVBoxLayout;

// 无系统边框的对话框基类：自绘标题栏（图标 + 标题 + 关闭按钮，没有最小化 / 最大化），
// 与主窗口的深色无边框风格保持一致。标题栏可拖动，Esc 关闭，四周带投影。
class FramelessDialog : public QDialog
{
    Q_OBJECT

public:
    explicit FramelessDialog(QWidget *parent = nullptr);

    void setTitleText(const QString &text);

    // 内容区：子类把控件加到这里（不要直接往 dialog 的 layout 里加）
    QVBoxLayout *bodyLayout() const
    {
        return m_body;
    }
    // 标题栏右侧（关闭按钮左边）可放轻量控件
    QHBoxLayout *titleLayout() const
    {
        return m_titleRow;
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
#ifdef Q_OS_WIN
    // 四周可拉伸：用原生 WM_NCHITTEST 给出边缘命中，子控件上方也能触发缩放
    bool nativeEvent(const QByteArray &eventType, void *message, long *result) override;
#endif

private:
    QFrame *m_frame = nullptr;
    QFrame *m_titleBar = nullptr;
    QHBoxLayout *m_titleRow = nullptr;
    QLabel *m_titleLabel = nullptr;
    QToolButton *m_closeButton = nullptr;
    QVBoxLayout *m_body = nullptr;
    bool m_dragging = false;
    QPoint m_dragOffset;
};

// 与主题一致的消息框，替代 QMessageBox（后者会带系统标题栏，风格不统一）
namespace msgbox
{

void info(QWidget *parent, const QString &title, const QString &text);
void warning(QWidget *parent, const QString &title, const QString &text);
bool confirm(QWidget *parent, const QString &title, const QString &text);

} // namespace msgbox
