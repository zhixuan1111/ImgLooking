#include "canvas.h"

#include "icons.h"
#include "theme.h"

#include <QFontMetrics>
#include <QMovie>
#include <QContextMenuEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <QTransform>
#include <QtMath>

#include <cmath>
#include <functional>

namespace
{
constexpr double kMinScale = 0.02;
constexpr double kMaxScale = 32.0;
// 「适应窗口」时四周留白（像素）：让图片浮在画布上，而不是贴着边框
constexpr int kFitMargin = 18;
}

Canvas::Canvas(QWidget *parent) : QWidget(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::OpenHandCursor);
    setMinimumSize(200, 150);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    m_sharpenTimer.setSingleShot(true);
    m_sharpenTimer.setInterval(160);
    connect(&m_sharpenTimer, &QTimer::timeout, this, &Canvas::buildScaledCache);
}

// 交互停止后生成「平滑预缩放」显示缓存再重绘：drawImage 的单趟双线性在
// 大比例缩小（如 4800px 的 mermaid 图缩到窗口大小）下明显发虚，
// QImage::scaled(SmoothTransformation) 的两趟缩放锐利得多
void Canvas::buildScaledCache()
{
    if (m_image.isNull() || m_scale >= 1.0)
        return;
    const QRectF target = imageRect();
    if (target.isEmpty())
        return;
    const qreal dpr = devicePixelRatioF();
    const QSize want(int(target.width() * dpr + 0.5), int(target.height() * dpr + 0.5));
    if (want.width() <= 0 || want.height() <= 0 || want.width() >= m_image.width())
        return;
    if (want == m_scaledKey && m_scaledCache.cacheKey() == m_image.cacheKey())
        return; // 已经是最新缓存
    m_scaledCache = m_image.scaled(want, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    m_scaledKey = want;
    update();
}

QSize Canvas::contentSize() const
{
    if (!m_image.isNull())
        return m_image.size();
    return QSize();
}

QRectF Canvas::imageRect() const
{
    const QSize s = contentSize();
    if (s.isEmpty())
        return QRectF();
    return QRectF(m_origin, QSizeF(s.width() * m_scale, s.height() * m_scale));
}

QPoint Canvas::imagePos(const QPointF &widgetPos) const
{
    if (m_scale <= 0)
        return QPoint(-1, -1);
    return QPoint(int(std::floor((widgetPos.x() - m_origin.x()) / m_scale)),
                  int(std::floor((widgetPos.y() - m_origin.y()) / m_scale)));
}

QColor Canvas::colorAt(const QPoint &pos) const
{
    if (m_image.isNull() || !m_image.rect().contains(pos))
        return QColor();
    return m_image.pixelColor(pos);
}

void Canvas::setImage(const QImage &image, bool keepZoom)
{
    const bool keep = keepZoom && !m_image.isNull() && !m_fitMode;
    const double prevScale = m_scale;
    m_image = image;
    if (m_movie)
    {
        m_movie->stop();
        m_movie->deleteLater();
        m_movie = nullptr;
    }
    if (keep)
    {
        // 沿用上一张的缩放比例，新图居中摆放
        m_scale = qBound(kMinScale, prevScale, kMaxScale);
        centerOrigin();
        m_fitMode = false;
        emit zoomChanged(m_scale);
    }
    else
    {
        m_fitMode = true;
        fit();
    }
    update();
    emit imageChanged();
}

void Canvas::setMovie(QMovie *movie, bool keepZoom)
{
    const bool keep = keepZoom && !m_image.isNull() && !m_fitMode;
    const double prevScale = m_scale;
    if (m_movie)
    {
        m_movie->stop();
        m_movie->deleteLater();
    }
    m_movie = movie;
    if (!m_movie)
    {
        clear();
        return;
    }
    m_movie->setParent(this);
    connect(m_movie, &QMovie::frameChanged, this, &Canvas::onMovieFrame);
    m_movie->start();
    m_image = m_movie->currentImage();
    if (keep)
    {
        m_scale = qBound(kMinScale, prevScale, kMaxScale);
        centerOrigin();
        m_fitMode = false;
        emit zoomChanged(m_scale);
    }
    else
    {
        m_fitMode = true;
        fit();
    }
    update();
    emit imageChanged();
}

void Canvas::onMovieFrame(int frameNumber)
{
    Q_UNUSED(frameNumber)
    if (!m_movie)
        return;
    const QImage frame = m_movie->currentImage();
    if (!frame.isNull())
    {
        m_image = frame;
        update();
    }
}

void Canvas::clear()
{
    if (m_movie)
    {
        m_movie->stop();
        m_movie->deleteLater();
        m_movie = nullptr;
    }
    m_image = QImage();
    m_origin = QPointF(0, 0);
    m_scale = 1.0;
    m_fitMode = true;
    update();
    emit imageChanged();
}

void Canvas::fit()
{
    const QSize s = contentSize();
    if (s.isEmpty() || s.width() <= 0 || s.height() <= 0)
        return;
    // 自适应时留一圈呼吸边距：图不贴边，画布底色才不会变成一圈细缝
    const double availW = qMax(1, width() - 2 * kFitMargin);
    const double availH = qMax(1, height() - 2 * kFitMargin);
    const double sx = availW / s.width();
    const double sy = availH / s.height();
    m_scale = qBound(kMinScale, qMin(sx, sy), kMaxScale);
    if (m_scale > 1.0)
        m_scale = 1.0; // 小图不放大
    centerOrigin();
    m_fitMode = true;
    update();
    emit zoomChanged(m_scale);
}

void Canvas::actualSize()
{
    if (contentSize().isEmpty())
        return;
    m_scale = 1.0;
    centerOrigin();
    m_fitMode = false;
    update();
    emit zoomChanged(m_scale);
}

void Canvas::centerOrigin()
{
    const QSize s = contentSize();
    if (s.isEmpty())
        return;
    m_origin =
        QPointF((width() - s.width() * m_scale) / 2.0, (height() - s.height() * m_scale) / 2.0);
}

void Canvas::clampOrigin()
{
    const QSize s = contentSize();
    if (s.isEmpty())
        return;
    const double iw = s.width() * m_scale;
    const double ih = s.height() * m_scale;

    if (iw <= width())
        m_origin.setX((width() - iw) / 2.0);
    else
        m_origin.setX(qBound(double(width()) - iw, m_origin.x(), 0.0));

    if (ih <= height())
        m_origin.setY((height() - ih) / 2.0);
    else
        m_origin.setY(qBound(double(height()) - ih, m_origin.y(), 0.0));
}

void Canvas::applyScale(double scale, const QPointF &anchor)
{
    const double target = qBound(kMinScale, scale, kMaxScale);
    if (qFuzzyCompare(target, m_scale))
        return;
    const QPointF imgPt = (anchor - m_origin) / m_scale;
    m_scale = target;
    m_origin = anchor - imgPt * m_scale;
    m_fitMode = false;
    clampOrigin();
    update();
    emit zoomChanged(m_scale);
}

void Canvas::setScale(double scale, const QPointF &anchor)
{
    applyScale(scale, anchor);
}

void Canvas::zoomBy(double factor)
{
    applyScale(m_scale * factor, QPointF(width() / 2.0, height() / 2.0));
}

void Canvas::rotate(int degrees)
{
    if (m_image.isNull())
        return;
    QTransform t;
    t.rotate(degrees);
    m_image = m_image.transformed(t, Qt::SmoothTransformation);
    m_fitMode ? fit() : (centerOrigin(), clampOrigin(), update());
    emit imageChanged();
}

void Canvas::flip(bool horizontal)
{
    if (m_image.isNull())
        return;
    m_image = m_image.mirrored(horizontal, !horizontal);
    update();
    emit imageChanged();
}

void Canvas::setLoading(bool on)
{
    if (m_loading == on)
        return;
    m_loading = on;
    update();
}

void Canvas::setPickerEnabled(bool on)
{
    m_picker = on;
    setCursor(on ? Qt::CrossCursor : (m_dragging ? Qt::ClosedHandCursor : Qt::OpenHandCursor));
    if (!on)
        m_hover = QPoint(-1, -1);
    update();
}

void Canvas::setPixelGrid(bool on)
{
    m_grid = on;
    update();
}

void Canvas::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (m_fitMode)
        fit();
    else
        clampOrigin();
}

void Canvas::wheelEvent(QWheelEvent *event)
{
    if (m_image.isNull())
    {
        event->ignore();
        return;
    }
    const double steps = event->angleDelta().y() / 120.0;
    if (qFuzzyIsNull(steps))
    {
        event->ignore();
        return;
    }
    const double factor = std::pow(1.2, steps);
    applyScale(m_scale * factor, event->posF());
    event->accept();
}

void Canvas::mousePressEvent(QMouseEvent *event)
{
    if (m_image.isNull())
    {
        QWidget::mousePressEvent(event);
        return;
    }
    if (m_navEnabled && event->button() == Qt::LeftButton)
    {
        if (navButtonRect(-1).contains(event->pos()))
        {
            emit navRequested(-1);
            event->accept();
            return;
        }
        if (navButtonRect(+1).contains(event->pos()))
        {
            emit navRequested(+1);
            event->accept();
            return;
        }
    }
    if (m_picker && event->button() == Qt::LeftButton)
    {
        const QPoint imgPos = imagePos(event->localPos());
        const QColor color = colorAt(imgPos);
        if (color.isValid())
            emit pixelPicked(imgPos, color);
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton)
    {
        m_dragging = true;
        m_moved = false;
        m_lastMouse = event->pos();
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void Canvas::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragging)
    {
        const QPoint delta = event->pos() - m_lastMouse;
        if (delta.manhattanLength() > 1)
            m_moved = true;
        m_lastMouse = event->pos();
        m_origin += delta;
        m_fitMode = false;
        clampOrigin();
        update();
    }

    updateHoverZone(event->pos());
    const QPoint imgPos = imagePos(event->localPos());
    m_hover = event->pos();
    if (m_image.isNull() || !m_image.rect().contains(imgPos))
    {
        emit pixelHovered(QPoint(-1, -1), QColor());
        emit relativeHovered(QPointF(-1, -1));
    }
    else
    {
        emit pixelHovered(imgPos, m_image.pixelColor(imgPos));
        // 相对坐标：把显示中的图像区域当作 [0,1]×[0,1]，按精确鼠标位置算
        // （不用整数像素位置，放大时小数位更平滑）
        const QRectF r = imageRect();
        if (r.width() > 0 && r.height() > 0)
        {
            const QPointF d = event->localPos() - r.topLeft();
            emit relativeHovered(QPointF(d.x() / r.width(), d.y() / r.height()));
        }
    }
    if (m_picker || m_grid)
        update();
}

void Canvas::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_dragging)
    {
        m_dragging = false;
        setCursor(m_picker ? Qt::CrossCursor : Qt::OpenHandCursor);
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void Canvas::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (m_image.isNull())
        return;
    if (m_fitMode)
        actualSize();
    else
        fit();
    event->accept();
}

// 按钮几何：贴画布左右边缘垂直居中，直径随控件高度自适应（40-56px）
QRect Canvas::navButtonRect(int side) const
{
    const int d = qBound(40, height() / 9, 56);
    const int margin = 12;
    const int cx = side < 0 ? margin + d / 2 : width() - margin - d / 2;
    return QRect(cx - d / 2, height() / 2 - d / 2, d, d);
}

void Canvas::setNavButtonsEnabled(bool on)
{
    if (m_navEnabled == on)
        return;
    m_navEnabled = on;
    if (!on)
    {
        m_leftHover = m_rightHover = false;
    }
    update();
}

// 鼠标靠近到按钮周围一圈（约 26px）就开始浮现，离开后收起
void Canvas::updateHoverZone(const QPoint &pos)
{
    if (!m_navEnabled)
    {
        if (m_leftHover || m_rightHover)
        {
            m_leftHover = m_rightHover = false;
            update();
        }
        return;
    }
    const int pad = 26;
    const bool l = navButtonRect(-1).adjusted(-pad, -pad, pad, pad).contains(pos);
    const bool r = navButtonRect(+1).adjusted(-pad, -pad, pad, pad).contains(pos);
    if (l != m_leftHover || r != m_rightHover)
    {
        m_leftHover = l;
        m_rightHover = r;
        setCursor((l || r) ? Qt::ArrowCursor : (m_picker ? Qt::CrossCursor : Qt::OpenHandCursor));
        update();
    }
}

void Canvas::drawNavButtons(QPainter &p)
{
    if (!m_navEnabled)
        return;
    const int d = qBound(40, height() / 9, 56);
    m_leftRect = navButtonRect(-1);
    m_rightRect = navButtonRect(+1);

    auto drawOne = [&](const QRectF &rf, bool hovered, int dir)
    {
        // 平时不显示，鼠标靠近（悬停区含 26px 外圈）才浮现
        if (!hovered)
            return;
        const QRect r = rf.toRect();
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        // 半透明底板：不遮挡图像内容，仍能看出底下是什么
        QColor bg = theme::panel();
        bg.setAlpha(235);
        p.setPen(QPen(QColor(255, 255, 255, 70), 1));
        p.setBrush(bg);
        p.drawEllipse(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5));

        // 箭头：向左 / 向右的 V 形（和高 DPI 无关，全部按半径比例算）
        const QPointF c = QRectF(r).center();
        const qreal u = d * 0.16; // 半宽
        const qreal v = d * 0.22; // 半高
        QPolygonF arrow;
        if (dir < 0)
        {
            arrow << QPointF(c.x() + u, c.y() - v) << QPointF(c.x() - u, c.y())
                  << QPointF(c.x() + u, c.y() + v);
        }
        else
        {
            arrow << QPointF(c.x() - u, c.y() - v) << QPointF(c.x() + u, c.y())
                  << QPointF(c.x() - u, c.y() + v);
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(
            QPen(theme::text(), qMax(2.0, d * 0.075), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(arrow);
        p.restore();
    };

    drawOne(m_leftRect, m_leftHover, -1);
    drawOne(m_rightRect, m_rightHover, +1);
}

void Canvas::contextMenuEvent(QContextMenuEvent *event)
{
    // 菜单内容与当前图的状态有关（临时图可移除 / 真实文件可定位），
    // 组装放在 MainWindow；画布只报告位置
    emit contextMenuRequested(event->globalPos());
    event->accept();
}

void Canvas::leaveEvent(QEvent *event)
{
    m_hover = QPoint(-1, -1);
    m_leftHover = m_rightHover = false;
    emit pixelHovered(QPoint(-1, -1), QColor());
    emit relativeHovered(QPointF(-1, -1));
    update();
    QWidget::leaveEvent(event);
}

void Canvas::repaintNow()
{
    update();
}

void Canvas::drawChecker(QPainter &p, const QRectF &target)
{
    // 棋盘格随主题重建（深色 / 浅色两套）
    static QPixmap tile;
    static int tileMode = -1;
    const int modeKey = int(theme::mode());
    if (tile.isNull() || tileMode != modeKey)
    {
        const int cell = 12;
        tile = QPixmap(cell * 2, cell * 2);
        tile.fill(theme::checkerA());
        QPainter tp(&tile);
        tp.fillRect(0, 0, cell, cell, theme::checkerB());
        tp.fillRect(cell, cell, cell, cell, theme::checkerB());
        tp.end();
        tileMode = modeKey;
    }
    p.save();
    p.setClipRect(target);
    p.fillRect(target, QBrush(tile));
    p.restore();
}

void Canvas::drawGrid(QPainter &p)
{
    // 注意：这里的 m_grid 判断就是「像素网格」开关本体。
    // 之前漏了它，6 倍以上无论如何都画网格，开关点了等于没点
    if (!m_grid || m_scale < 6.0)
        return;
    const QRectF target = imageRect();
    const QRectF visible = target.intersected(QRectF(rect()));
    if (visible.isEmpty())
        return;

    // 网格线是压在图片上的 1px 细线，用固定颜色必然在某类底子上消失：
    // 半透明黑在浅色图上看得见、深色图上看不见（半透明白反之）。
    // 改成按线上的像素亮度决定墨色——亮处画深线、暗处画浅线；
    // 一段内明暗差异大（线正好跨过内容边界）就再拆两半，各自取色。
    constexpr double kSeg = 48.0;   // 初段长度：每 48 设备像素判一次
    constexpr double kMinSeg = 8.0; // 拆分下限，避免在边界上无限切
    // 两个 alpha 让「黑底上的白线」和「白底上的黑线」落到同一档灰度（≈128），
    // 深浅两种图上的视觉重量一致，不会一边刺眼一边发灰
    const QColor inkDark(0, 0, 0, 128);
    const QColor inkLight(255, 255, 255, 120);

    // 采样段内的亮度：返回 min / max / 平均
    auto sampleLum = [&](bool vertical, double fixed, double a, double b, int *mn, int *mx)
    {
        int sum = 0, n = 0;
        *mn = 255;
        *mx = 0;
        for (int k = 1; k <= 3; ++k)
        {
            const double t = a + (b - a) * k / 4.0;
            // fixed 已经是「边界右侧那一格的中心」，直接取该格颜色
            const QPointF pt = vertical ? QPointF(fixed, t) : QPointF(t, fixed);
            const QPoint ip = imagePos(pt);
            if (!m_image.rect().contains(ip))
                continue;
            const QColor c = m_image.pixelColor(ip);
            const int lum = (c.red() * 299 + c.green() * 587 + c.blue() * 114) / 1000;
            sum += lum;
            *mn = qMin(*mn, lum);
            *mx = qMax(*mx, lum);
            ++n;
        }
        return n > 0 ? sum / n : 255;
    };

    p.save();
    p.setClipRect(visible);
    p.setRenderHint(QPainter::Antialiasing, false);

    std::function<void(bool, double, double, double)> paintSpan =
        [&](bool vertical, double fixed, double a, double b)
    {
        int mn = 255, mx = 0;
        const int avg = sampleLum(vertical, fixed, a, b, &mn, &mx);
        if (mx - mn > 90 && (b - a) > kMinSeg)
        {
            const double mid = (a + b) / 2.0;
            paintSpan(vertical, fixed, a, mid);
            paintSpan(vertical, fixed, mid, b);
            return;
        }
        p.setPen(avg > 140 ? inkDark : inkLight);
        if (vertical)
            p.drawLine(QPointF(fixed, a), QPointF(fixed, b));
        else
            p.drawLine(QPointF(a, fixed), QPointF(b, fixed));
    };

    const double step = m_scale;
    int first = int(std::ceil((visible.left() - target.left()) / step));
    int last = int(std::floor((visible.right() - target.left()) / step));
    if (last - first < 4000)
    {
        for (int i = first; i <= last; ++i)
        {
            // 边界画在「右侧那一格的中心」（+0.5）：1px 线落在整数坐标上会
            // 跨两列、被 Qt 光栅到左边那格，墨色就和采样对不上了
            const double x = target.left() + i * step + 0.5;
            for (double y = visible.top(); y < visible.bottom(); y += kSeg)
                paintSpan(true, x, y, qMin(y + kSeg, visible.bottom()));
        }
    }
    first = int(std::ceil((visible.top() - target.top()) / step));
    last = int(std::floor((visible.bottom() - target.top()) / step));
    if (last - first < 4000)
    {
        for (int i = first; i <= last; ++i)
        {
            const double y = target.top() + i * step + 0.5;
            for (double x = visible.left(); x < visible.right(); x += kSeg)
                paintSpan(false, y, x, qMin(x + kSeg, visible.right()));
        }
    }
    p.restore();
}

void Canvas::drawMagnifier(QPainter &p)
{
    if (m_image.isNull() || !m_image.rect().contains(imagePos(m_hover)))
        return;

    const int side = 132;
    const int zoom = 8;
    QPoint pos = m_hover + QPoint(20, 20);
    if (pos.x() + side > width())
        pos.setX(m_hover.x() - side - 20);
    if (pos.y() + side > height())
        pos.setY(m_hover.y() - side - 20);
    if (pos.x() < 0)
        pos.setX(2);
    if (pos.y() < 0)
        pos.setY(2);

    const QPoint imgPos = imagePos(m_hover);
    const int srcSide = side / zoom;
    const QRect src(imgPos.x() - srcSide / 2, imgPos.y() - srcSide / 2, srcSide, srcSide);
    const QImage sample = m_image.copy(src);

    const QRect box(pos, QSize(side, side));
    p.save();
    p.setRenderHint(QPainter::SmoothPixmapTransform, false);
    p.fillRect(box, theme::plotBg());
    p.drawImage(box.adjusted(2, 2, -2, -2), sample);
    p.setPen(QPen(theme::border(), 1));
    p.drawRect(box.adjusted(0, 0, -1, -1));

    // 中心十字
    const QPoint c = box.center();
    p.setPen(QPen(QColor(255, 255, 255, 150), 1));
    p.drawLine(QPoint(box.left() + 1, c.y()), QPoint(box.right() - 1, c.y()));
    p.drawLine(QPoint(c.x(), box.top() + 1), QPoint(c.x(), box.bottom() - 1));
    p.restore();
}

void Canvas::drawLoading(QPainter &p)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const QString text = QStringLiteral("正在加载…");
    QFont f = font();
    f.setPointSizeF(f.pointSizeF() * 1.02);
    p.setFont(f);
    const QFontMetrics fm(f);
    const int tw = fm.horizontalAdvance(text) + 34;
    const int th = fm.height() + 18;
    const QRect box(width() / 2 - tw / 2, height() / 2 - th / 2, tw, th);
    p.setPen(Qt::NoPen);
    QColor boxBg = theme::panel();
    boxBg.setAlpha(238);
    p.setBrush(boxBg);
    p.drawRoundedRect(box, 7, 7);
    p.setPen(QPen(theme::accent(), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(box.adjusted(0, 0, -1, -1), 7, 7);
    p.setPen(theme::text());
    p.drawText(box, Qt::AlignCenter, text);
    p.restore();
}

void Canvas::drawPlaceholder(QPainter &p)
{
    p.save();
    const QRect r = rect();
    QPixmap icon = icons::pixmap(QStringLiteral("app"), 64, theme::placeholderIcon());
    p.drawPixmap(QPoint(r.center().x() - 32, r.center().y() - 58), icon);

    QFont f = font();
    f.setPointSizeF(f.pointSizeF() * 1.05);
    p.setFont(f);
    p.setPen(theme::textDim());
    p.drawText(QRect(r.left(), r.center().y() + 12, r.width(), 26), Qt::AlignCenter,
               QStringLiteral("拖入图片，或按 Ctrl+O 打开"));
    QColor faint = theme::textDim();
    faint.setAlpha(150);
    p.setPen(faint);
    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.92);
    p.setFont(small);
    p.drawText(QRect(r.left(), r.center().y() + 38, r.width(), 22), Qt::AlignCenter,
               QStringLiteral("支持 JPEG / PNG / GIF / WebP / TIFF / YUV / Y4M"));
    p.restore();
}

void Canvas::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    QPainter p(this);
    p.fillRect(rect(), theme::canvasBg());

    if (m_image.isNull())
    {
        drawPlaceholder(p);
        drawNavButtons(p);
        if (m_loading)
            drawLoading(p);
        return;
    }

    const QRectF target = imageRect();
    drawChecker(p, target);

    const QRectF visible = target.intersected(QRectF(rect()));
    if (!visible.isEmpty() && target.width() > 0 && target.height() > 0)
    {
        // 缩小显示（自适应模式）：先按设备像素尺寸把原图预缩放再绘制。
        // 直接 drawImage 是单趟双线性采样，4800px 缩到 1100px 会明显发虚；
        // QImage::scaled(SmoothTransformation) 的两趟缩放锐利得多。
        // 显示尺寸随缩放变化，缓存按目标尺寸 + 图像内容键失效。
        QImage draw = m_image;
        double ratioX = 1.0;
        double ratioY = 1.0;
        if (m_scale < 1.0)
        {
            const qreal dpr = devicePixelRatioF();
            const QSize want(int(target.width() * dpr + 0.5), int(target.height() * dpr + 0.5));
            if (want.width() > 0 && want.height() > 0 && want.width() < m_image.width())
            {
                const bool cacheHit =
                    want == m_scaledKey && m_scaledCache.cacheKey() == m_image.cacheKey();
                if (cacheHit)
                {
                    draw = m_scaledCache;
                    // x/y 分别取比例：目标尺寸有像素取整，宽高比有极小偏差
                    ratioX = double(draw.width()) / double(m_image.width());
                    ratioY = double(draw.height()) / double(m_image.height());
                }
                else
                {
                    // 缓存未命中：先走快速路径保证缩放跟手，停止操作后
                    // 再用平滑预缩放重绘一次（大图 scaled 要几十毫秒，
                    // 放在滚轮/拖拽的每一帧里会卡）
                    m_sharpenTimer.start();
                }
            }
        }
        const QRectF src((visible.left() - target.left()) / m_scale * ratioX,
                         (visible.top() - target.top()) / m_scale * ratioY,
                         visible.width() / m_scale * ratioX, visible.height() / m_scale * ratioY);
        p.setRenderHint(QPainter::SmoothPixmapTransform, m_scale < 1.0);
        p.drawImage(visible, draw, src);
    }

    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(QPen(QColor(0, 0, 0, 110), 1));
    p.drawRect(target.adjusted(0, 0, -1, -1));

    drawGrid(p);
    if (m_picker)
        drawMagnifier(p);
    drawNavButtons(p);
    if (m_loading)
        drawLoading(p);
}
