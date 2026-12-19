#include "screenshot.h"

#include "ui/theme.h"

#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>

ScreenshotOverlay::ScreenshotOverlay(QWidget *parent)
    : QWidget(parent)
{
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setCursor(Qt::CrossCursor);
    setMouseTracking(true);
}

void ScreenshotOverlay::start()
{
    QScreen *screen = QGuiApplication::primaryScreen();
    if (!screen)
        return;
    m_screen = screen->grabWindow(0);
    setGeometry(screen->geometry());
    showFullScreen();
    raise();
    activateWindow();
    setFocus();
}

void ScreenshotOverlay::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.drawPixmap(0, 0, m_screen);

    const QRect sel = selectionRect();
    p.fillRect(rect(), QColor(0, 0, 0, 110));
    if (!sel.isEmpty()) {
        p.drawPixmap(sel, m_screen, QRectF(sel.x() * m_screen.devicePixelRatio(),
                                          sel.y() * m_screen.devicePixelRatio(),
                                          sel.width() * m_screen.devicePixelRatio(),
                                          sel.height() * m_screen.devicePixelRatio()));
        p.setPen(QPen(theme::accent(), 1));
        p.drawRect(sel.adjusted(0, 0, -1, -1));

        const QString info = QStringLiteral("%1 × %2").arg(sel.width()).arg(sel.height());
        QFont f = font();
        f.setPointSizeF(f.pointSizeF() * 1.1);
        p.setFont(f);
        const QFontMetrics fm(f);
        const QSize box = fm.size(Qt::TextSingleLine, info) + QSize(12, 6);
        QPoint pos = sel.topLeft() + QPoint(0, -box.height() - 4);
        if (pos.y() < 0)
            pos = sel.bottomLeft() + QPoint(0, 4);
        const QRect label(pos, box);
        p.fillRect(label, QColor(0, 0, 0, 180));
        p.setPen(Qt::white);
        p.drawText(label, Qt::AlignCenter, info);
    } else {
        p.setPen(QColor(255, 255, 255, 200));
        QFont f = font();
        f.setPointSizeF(f.pointSizeF() * 1.3);
        p.setFont(f);
        p.drawText(rect(), Qt::AlignCenter,
                   QStringLiteral("拖动鼠标框选区域　·　Esc 取消"));
    }
}

QRect ScreenshotOverlay::selectionRect() const
{
    if (!m_selecting && m_start.isNull())
        return QRect();
    return QRect(m_start, m_current).normalized();
}

void ScreenshotOverlay::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::RightButton) {
        close();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        m_selecting = true;
        m_start = event->pos();
        m_current = m_start;
        update();
    }
}

void ScreenshotOverlay::mouseMoveEvent(QMouseEvent *event)
{
    if (m_selecting) {
        m_current = event->pos();
        update();
    }
}

void ScreenshotOverlay::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !m_selecting)
        return;
    m_selecting = false;
    const QRect sel = selectionRect();
    if (sel.width() < 2 || sel.height() < 2) {
        update();
        return;
    }
    const qreal dpr = m_screen.devicePixelRatio();
    QImage shot = m_screen.toImage().copy(QRect(int(sel.x() * dpr), int(sel.y() * dpr),
                                                int(sel.width() * dpr), int(sel.height() * dpr)));
    shot.setDevicePixelRatio(1.0);
    close();
    emit captured(shot);
}

void ScreenshotOverlay::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        close();
        return;
    }
    QWidget::keyPressEvent(event);
}
