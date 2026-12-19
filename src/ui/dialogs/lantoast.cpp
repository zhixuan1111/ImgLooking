#include "ui/dialogs/lantoast.h"

#include "ui/theme.h"

#include <QApplication>
#include <QCursor>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QPropertyAnimation>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>

namespace
{

constexpr int kToastW = 340;
constexpr int kToastH = 86;
constexpr qint64 kCountdownMs = 30 * 1000; // 与面板内请求卡片倒计时一致

QString humanSize(qint64 bytes)
{
    if (bytes >= 1024 * 1024)
        return QStringLiteral("%1 MB").arg(QString::number(bytes / 1048576.0, 'f', 1));
    return QStringLiteral("%1 KB").arg(int(bytes / 1024));
}

} // namespace

LanToast::LanToast(QWidget *parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint)
{
    setAttribute(Qt::WA_ShowWithoutActivating); // 不抢焦点
    setFixedSize(kToastW, kToastH);
    setObjectName(QStringLiteral("lanToast"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 10, 14, 10);
    root->setSpacing(4);

    m_title = new QLabel(this);
    QFont f = m_title->font();
    f.setWeight(QFont::Medium);
    m_title->setFont(f);
    m_detail = new QLabel(this);
    for (QLabel *l : {m_title, m_detail})
    {
        l->setWordWrap(false);
        l->setAttribute(Qt::WA_TransparentForMouseEvents);
    }

    auto *row = new QHBoxLayout;
    row->setSpacing(8);
    row->addStretch();
    m_accept = new QPushButton(QStringLiteral("接收"), this);
    m_accept->setProperty("accent", true); // 主操作：绿色实心
    m_inspect = new QPushButton(QStringLiteral("查看"), this);
    m_accept->setCursor(Qt::PointingHandCursor);
    m_inspect->setCursor(Qt::PointingHandCursor);
    row->addWidget(m_inspect);
    row->addWidget(m_accept);
    root->addWidget(m_title);
    root->addWidget(m_detail);
    root->addLayout(row);

    // 倒计时：50ms 一跳，进度条右边缘向左收缩
    m_tick = new QTimer(this);
    m_tick->setInterval(50);
    connect(m_tick, &QTimer::timeout, this,
            [this]()
            {
                m_left -= m_tick->interval();
                if (m_left <= 0)
                {
                    m_tick->stop();
                    hide();
                    emit autoRejected(); // 缩到 0 = 默认拒绝
                    return;
                }
                update(); // 重画进度条
            });

    connect(m_accept, &QPushButton::clicked, this,
            [this]()
            {
                dismiss();
                emit accepted();
            });
    connect(m_inspect, &QPushButton::clicked, this,
            [this]()
            {
                dismiss();
                emit inspectRequested();
            });

    // 主题切换时重画（accent / surface 都来自皮肤）
    connect(theme::notifier(), &theme::Notifier::changed, this, [this]() { update(); });
}

void LanToast::present(const QString &peer, int fileCount, qint64 totalBytes)
{
    m_title->setText(QStringLiteral("%1 想发来 %2 张照片").arg(peer).arg(fileCount));
    m_detail->setText(QStringLiteral("共 %1 · %2 秒后自动拒绝")
                          .arg(humanSize(totalBytes))
                          .arg(int(kCountdownMs / 1000)));
    m_total = kCountdownMs;
    m_left = kCountdownMs;
    reposition();
    show();
    update();
    m_tick->start();
}

void LanToast::dismiss()
{
    m_tick->stop();
    hide();
}

void LanToast::reposition()
{
    QScreen *cur = QApplication::screenAt(QCursor::pos());
    if (!cur)
        cur = QApplication::primaryScreen();
    if (cur)
    {
        const QRect avail = cur->availableGeometry();
        // 从右下角屏幕外滑入
        const QPoint finalPos(avail.right() - kToastW - 16, avail.bottom() - kToastH - 16);
        move(finalPos + QPoint(kToastW + 20, 0));
        auto *anim = new QPropertyAnimation(this, "pos", this);
        anim->setDuration(220);
        anim->setStartValue(pos());
        anim->setEndValue(finalPos);
        anim->setEasingCurve(QEasingCurve::OutCubic);
        anim->start(QAbstractAnimation::DeleteWhenStopped);
    }
}

void LanToast::paintEvent(QPaintEvent * /*event*/)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    const QColor bg = theme::tokens().surface;
    const QColor border = theme::tokens().border;

    // 卡片底 + 1px 描边，圆角与皮肤 radiusControl 一致的观感
    QRectF card = rect().adjusted(0.5, 0.5, -0.5, -0.5);
    p.setPen(border);
    p.setBrush(bg);
    p.drawRoundedRect(card, 10, 10);

    // 细进度条：右边缘向左收缩（右端从满宽退到 0）
    const int barH = 3;
    const int inset = 10;
    const qreal fullW = width() - inset * 2;
    const qreal frac = qreal(m_left) / qreal(m_total);
    QRectF bar(inset, height() - barH - 2, fullW * frac, barH);
    p.setPen(Qt::NoPen);
    p.setBrush(theme::tokens().accent);
    p.drawRoundedRect(bar, 1.5, 1.5);
}
