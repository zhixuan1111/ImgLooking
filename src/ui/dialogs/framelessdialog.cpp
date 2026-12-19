#include "framelessdialog.h"

#include "ui/icons.h"
#include "ui/theme.h"

#include <QEvent>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <windowsx.h>
#endif

namespace
{
constexpr int kShadowMargin = 14;
constexpr int kTitleHeight = 34;
}

FramelessDialog::FramelessDialog(QWidget *parent) : QDialog(parent)
{
    setObjectName(QStringLiteral("framelessDialog"));
    setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setModal(true);

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(kShadowMargin, kShadowMargin, kShadowMargin, kShadowMargin);
    outer->setSpacing(0);

    m_frame = new QFrame(this);
    m_frame->setObjectName(QStringLiteral("dialogFrame"));
    outer->addWidget(m_frame);

    auto *shadow = new QGraphicsDropShadowEffect(m_frame);
    shadow->setBlurRadius(26);
    shadow->setOffset(0, 5);
    shadow->setColor(QColor(0, 0, 0, 170));
    m_frame->setGraphicsEffect(shadow);

    auto *col = new QVBoxLayout(m_frame);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(0);

    // ---- 标题栏：图标 + 标题 +（可选控件）+ 关闭 ----
    m_titleBar = new QFrame(m_frame);
    m_titleBar->setObjectName(QStringLiteral("dialogTitle"));
    m_titleBar->setFixedHeight(kTitleHeight);
    m_titleRow = new QHBoxLayout(m_titleBar);
    m_titleRow->setContentsMargins(14, 0, 0, 0);
    m_titleRow->setSpacing(8);

    // 品牌竖条：颜色/圆角由皮肤层 role="brandBar" 负责，这里只给几何
    auto *brand = new QFrame(m_titleBar);
    brand->setProperty("role", QStringLiteral("brandBar"));
    brand->setFixedSize(4, 16);
    brand->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_titleRow->addWidget(brand);

    m_titleLabel = new QLabel(m_titleBar);
    m_titleLabel->setObjectName(QStringLiteral("dialogTitleText"));
    m_titleLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_titleRow->addWidget(m_titleLabel);
    m_titleRow->addStretch(1);

    m_closeButton = new QToolButton(m_titleBar);
    m_closeButton->setObjectName(QStringLiteral("dialogClose"));
    m_closeButton->setIcon(icons::pixmap(QStringLiteral("win_close"), 14));
    m_closeButton->setIconSize(QSize(14, 14));
    m_closeButton->setFixedSize(46, kTitleHeight);
    m_closeButton->setAutoRaise(true);
    m_closeButton->setFocusPolicy(Qt::NoFocus);
    m_closeButton->setToolTip(QStringLiteral("关闭"));
    m_titleRow->addWidget(m_closeButton);
    // 标题栏整体的圆角由样式表负责，关闭按钮贴右上角，避免压住圆角
    connect(m_closeButton, &QToolButton::clicked, this, &QDialog::reject);

    col->addWidget(m_titleBar);

    // ---- 内容区 ----
    auto *content = new QWidget(m_frame);
    m_body = new QVBoxLayout(content);
    m_body->setContentsMargins(18, 14, 18, 16);
    m_body->setSpacing(10);
    col->addWidget(content, 1);

    m_titleBar->installEventFilter(this);
}

void FramelessDialog::setTitleText(const QString &text)
{
    m_titleLabel->setText(text);
    setWindowTitle(text); // 任务栏 / 无障碍读取用
}

bool FramelessDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_titleBar)
    {
        switch (event->type())
        {
        case QEvent::MouseButtonPress:
        {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton)
            {
                if (windowHandle() && windowHandle()->startSystemMove())
                    return true;
                m_dragging = true;
                m_dragOffset = me->globalPos() - frameGeometry().topLeft();
                return true;
            }
            break;
        }
        case QEvent::MouseMove:
            if (m_dragging)
            {
                move(static_cast<QMouseEvent *>(event)->globalPos() - m_dragOffset);
                return true;
            }
            break;
        case QEvent::MouseButtonRelease:
            m_dragging = false;
            break;
        default:
            break;
        }
    }
    return QDialog::eventFilter(watched, event);
}

#ifdef Q_OS_WIN
// 无边框窗口的四周拉伸：把可视边框（阴影内缩 kShadowMargin）外沿 6px 带标成
// 原生缩放区。走 WM_NCHITTEST 而不是事件过滤器，这样即使指针压在树/表格等
// 子控件贴边的位置也能拉伸；光标与拖拽行为都由系统接管，与主窗口一致。
bool FramelessDialog::nativeEvent(const QByteArray &eventType, void *message, long *result)
{
    if (eventType == "windows_generic_MSG")
    {
        MSG *msg = static_cast<MSG *>(message);
        if (msg->message == WM_NCHITTEST && !isMaximized() && !isFullScreen())
        {
            const POINT pt = {GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
            const QPoint local = mapFromGlobal(QPoint(pt.x, pt.y));
            const QRect f =
                rect().adjusted(kShadowMargin, kShadowMargin, -kShadowMargin, -kShadowMargin);
            const int band = 6;
            const bool left = local.x() < f.left() + band;
            const bool right = local.x() > f.right() - band;
            const bool top = local.y() < f.top() + band;
            const bool bottom = local.y() > f.bottom() - band;
            // 关闭按钮贴右上角，右缘命中带不能吃掉它的点击
            const bool nearClose = right && local.y() < f.top() + kTitleHeight;
            LRESULT hit = HTCLIENT;
            if (left && top)
                hit = HTTOPLEFT;
            else if (left && bottom)
                hit = HTBOTTOMLEFT;
            else if (right && bottom)
                hit = HTBOTTOMRIGHT;
            else if (right && !nearClose)
                hit = top ? HTTOPRIGHT : HTRIGHT;
            else if (left)
                hit = HTLEFT;
            else if (top && !nearClose)
                hit = HTTOP;
            else if (bottom)
                hit = HTBOTTOM;
            if (hit != HTCLIENT)
            {
                *result = hit;
                return true;
            }
        }
    }
    return QDialog::nativeEvent(eventType, message, result);
}
#endif

// ---------------------------------------------------------------------------
// 消息框
// ---------------------------------------------------------------------------

namespace
{

class MessageDialog : public FramelessDialog
{
public:
    MessageDialog(QWidget *parent, const QString &title, const QString &text, bool withCancel,
                  bool danger)
        : FramelessDialog(parent)
    {
        setTitleText(title);

        auto *label = new QLabel(text, this);
        label->setTextFormat(Qt::RichText);
        label->setWordWrap(true);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        label->setMaximumWidth(460);
        bodyLayout()->addWidget(label);

        auto *row = new QHBoxLayout();
        row->addStretch(1);
        if (withCancel)
        {
            auto *cancel = new QPushButton(QStringLiteral("取消"), this);
            row->addWidget(cancel);
            connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        }
        auto *ok = new QPushButton(danger ? QStringLiteral("继续") : QStringLiteral("确定"), this);
        ok->setProperty("accent", true);
        row->addWidget(ok);
        connect(ok, &QPushButton::clicked, this, &QDialog::accept);
        ok->setDefault(true);
        ok->setFocus();
        bodyLayout()->addLayout(row);
    }
};

void show(QWidget *parent, const QString &title, const QString &text)
{
    MessageDialog dlg(parent, title, text, false, false);
    dlg.exec();
}

} // namespace

void msgbox::info(QWidget *parent, const QString &title, const QString &text)
{
    show(parent, title, text);
}

void msgbox::warning(QWidget *parent, const QString &title, const QString &text)
{
    show(parent, title, text);
}

bool msgbox::confirm(QWidget *parent, const QString &title, const QString &text)
{
    MessageDialog dlg(parent, title, text, true, true);
    return dlg.exec() == QDialog::Accepted;
}
