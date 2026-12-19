#include "ui/widgets/toggleswitch.h"

#include "ui/theme.h"

#include <QPainter>
#include <QVariantAnimation>

namespace
{

QColor mix(const QColor &a, const QColor &b, qreal k)
{
    const qreal t = qBound(0.0, k, 1.0);
    return QColor(int(a.red() + (b.red() - a.red()) * t),
                  int(a.green() + (b.green() - a.green()) * t),
                  int(a.blue() + (b.blue() - a.blue()) * t));
}

} // namespace

ToggleSwitch::ToggleSwitch(QWidget *parent) : QAbstractButton(parent)
{
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus); // 面板里的开关不该抢 Tab 焦点
    setFixedSize(sizeHint());

    m_anim = new QVariantAnimation(this);
    m_anim->setDuration(140);
    m_anim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_anim, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &v)
            {
                m_pos = v.toReal();
                update();
            });
    connect(this, &QAbstractButton::toggled, this,
            [this](bool on)
            {
                m_anim->stop();
                m_anim->setStartValue(m_pos);
                m_anim->setEndValue(on ? 1.0 : 0.0);
                m_anim->start();
            });
    connect(theme::notifier(), &theme::Notifier::changed, this, [this]() { update(); });
}

QSize ToggleSwitch::sizeHint() const
{
    return QSize(34, 20);
}

void ToggleSwitch::enterEvent(QEvent *event)
{
    m_hover = true;
    update();
    QAbstractButton::enterEvent(event);
}

void ToggleSwitch::leaveEvent(QEvent *event)
{
    m_hover = false;
    update();
    QAbstractButton::leaveEvent(event);
}

void ToggleSwitch::paintEvent(QPaintEvent *)
{
    const style::Tokens &t = theme::tokens();

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (!isEnabled())
        p.setOpacity(0.45);

    const qreal h = height();
    const qreal w = width();
    const qreal r = h / 2.0;

    // 关：描边色轨道（悬停稍深一档）；开：主操作绿
    QColor off = t.borderStrong;
    if (m_hover)
        off = mix(off, t.textFaint, 0.4);
    const QColor track = mix(off, t.primary, m_pos);

    p.setPen(Qt::NoPen);
    p.setBrush(track);
    p.drawRoundedRect(QRectF(0.5, 0.5, w - 1.0, h - 1.0), r - 0.5, r - 0.5);

    // 滑块：白圆 + 一圈极淡描边，避免在浅色轨道上边界糊掉
    const qreal d = h - 4.0;
    const qreal x = 2.0 + m_pos * (w - 4.0 - d);
    const QRectF knob(x, 2.0, d, d);
    p.setBrush(t.dark ? QColor(0xf4, 0xf4, 0xf2) : QColor(0xff, 0xff, 0xff));
    p.setPen(QPen(QColor(0, 0, 0, 28), 1.0));
    p.drawEllipse(knob);
}
