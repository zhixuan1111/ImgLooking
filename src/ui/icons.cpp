#include "icons.h"

#include "theme.h"

#include <QFont>
#include <QPainter>
#include <QPainterPath>

#include <cmath>
#include <QPixmap>

namespace icons
{

namespace
{

QPixmap render(const QString &name, int size, const QColor &color)
{
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);

    const qreal s = size;
    QPen pen(color, s * 0.075, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    auto line = [&](qreal x1, qreal y1, qreal x2, qreal y2)
    { p.drawLine(QPointF(x1 * s, y1 * s), QPointF(x2 * s, y2 * s)); };
    auto poly = [&](const QVector<QPointF> &pts, bool fill = false)
    {
        QPolygonF pg;
        for (const QPointF &pt : pts)
            pg << QPointF(pt.x() * s, pt.y() * s);
        if (fill)
        {
            p.setBrush(color);
            p.drawPolygon(pg);
            p.setBrush(Qt::NoBrush);
        }
        else
        {
            p.drawPolyline(pg);
        }
    };

    if (name == QLatin1String("prev"))
    {
        poly({{0.62, 0.22}, {0.38, 0.5}, {0.62, 0.78}});
    }
    else if (name == QLatin1String("next"))
    {
        poly({{0.38, 0.22}, {0.62, 0.5}, {0.38, 0.78}});
    }
    else if (name == QLatin1String("zoom_in") || name == QLatin1String("zoom_out"))
    {
        p.drawEllipse(QPointF(0.44 * s, 0.44 * s), 0.24 * s, 0.24 * s);
        line(0.62, 0.62, 0.80, 0.80);
        line(0.33, 0.44, 0.55, 0.44);
        if (name == QLatin1String("zoom_in"))
            line(0.44, 0.33, 0.44, 0.55);
    }
    else if (name == QLatin1String("fit"))
    {
        line(0.20, 0.36, 0.20, 0.20);
        line(0.20, 0.20, 0.36, 0.20);
        line(0.80, 0.36, 0.80, 0.20);
        line(0.80, 0.20, 0.64, 0.20);
        line(0.20, 0.64, 0.20, 0.80);
        line(0.20, 0.80, 0.36, 0.80);
        line(0.80, 0.64, 0.80, 0.80);
        line(0.80, 0.80, 0.64, 0.80);
        p.drawRect(QRectF(0.38 * s, 0.38 * s, 0.24 * s, 0.24 * s));
    }
    else if (name == QLatin1String("actual"))
    {
        QFont f = p.font();
        f.setPixelSize(int(s * 0.36));
        f.setBold(true);
        p.setFont(f);
        p.drawText(QRectF(0, 0, s, s), Qt::AlignCenter, QStringLiteral("1:1"));
    }
    else if (name == QLatin1String("rotate_left") || name == QLatin1String("rotate_right"))
    {
        const bool left = name == QLatin1String("rotate_left");
        p.drawArc(QRectF(0.24 * s, 0.24 * s, 0.52 * s, 0.52 * s), left ? 60 * 16 : 300 * 16,
                  left ? 240 * 16 : -240 * 16);
        if (left)
            poly({{0.24, 0.36}, {0.40, 0.46}, {0.22, 0.56}}, true);
        else
            poly({{0.76, 0.36}, {0.60, 0.46}, {0.78, 0.56}}, true);
    }
    else if (name == QLatin1String("flip_h"))
    {
        line(0.5, 0.18, 0.5, 0.82);
        poly({{0.36, 0.28}, {0.36, 0.72}, {0.14, 0.72}}, true);
        poly({{0.64, 0.28}, {0.64, 0.72}, {0.86, 0.72}}, false);
    }
    else if (name == QLatin1String("flip_v"))
    {
        line(0.18, 0.5, 0.82, 0.5);
        poly({{0.28, 0.36}, {0.72, 0.36}, {0.72, 0.14}}, true);
        poly({{0.28, 0.64}, {0.72, 0.64}, {0.72, 0.86}}, false);
    }
    else if (name == QLatin1String("picker"))
    {
        line(0.28, 0.72, 0.66, 0.34);
        p.drawEllipse(QPointF(0.70 * s, 0.30 * s), 0.11 * s, 0.11 * s);
        poly({{0.28, 0.72}, {0.22, 0.80}, {0.30, 0.78}}, true);
        line(0.60, 0.30, 0.70, 0.20);
    }
    else if (name == QLatin1String("grid"))
    {
        p.drawRect(QRectF(0.20 * s, 0.20 * s, 0.60 * s, 0.60 * s));
        line(0.50, 0.20, 0.50, 0.80);
        line(0.20, 0.50, 0.80, 0.50);
    }
    else if (name == QLatin1String("play"))
    {
        poly({{0.34, 0.24}, {0.34, 0.76}, {0.76, 0.50}}, true);
    }
    else if (name == QLatin1String("pause"))
    {
        p.fillRect(QRectF(0.33 * s, 0.26 * s, 0.11 * s, 0.48 * s), color);
        p.fillRect(QRectF(0.56 * s, 0.26 * s, 0.11 * s, 0.48 * s), color);
    }
    else if (name == QLatin1String("folder"))
    {
        QPainterPath path;
        path.moveTo(0.16 * s, 0.34 * s);
        path.lineTo(0.40 * s, 0.34 * s);
        path.lineTo(0.47 * s, 0.42 * s);
        path.lineTo(0.84 * s, 0.42 * s);
        path.lineTo(0.84 * s, 0.76 * s);
        path.lineTo(0.16 * s, 0.76 * s);
        path.closeSubpath();
        p.drawPath(path);
        line(0.16, 0.34, 0.16, 0.28);
    }
    else if (name == QLatin1String("save"))
    {
        QPainterPath path;
        path.moveTo(0.22 * s, 0.22 * s);
        path.lineTo(0.68 * s, 0.22 * s);
        path.lineTo(0.80 * s, 0.34 * s);
        path.lineTo(0.80 * s, 0.80 * s);
        path.lineTo(0.22 * s, 0.80 * s);
        path.closeSubpath();
        p.drawPath(path);
        p.drawRect(QRectF(0.34 * s, 0.50 * s, 0.32 * s, 0.28 * s));
        p.drawRect(QRectF(0.36 * s, 0.26 * s, 0.26 * s, 0.16 * s));
    }
    else if (name == QLatin1String("convert"))
    {
        poly({{0.24, 0.36}, {0.70, 0.36}});
        poly({{0.60, 0.26}, {0.72, 0.36}, {0.60, 0.46}}, true);
        poly({{0.76, 0.64}, {0.30, 0.64}});
        poly({{0.40, 0.54}, {0.28, 0.64}, {0.40, 0.74}}, true);
    }
    else if (name == QLatin1String("camera"))
    {
        QPainterPath body;
        body.addRoundedRect(QRectF(0.16 * s, 0.32 * s, 0.68 * s, 0.44 * s), s * 0.06, s * 0.06);
        p.drawPath(body);
        p.drawEllipse(QPointF(0.50 * s, 0.54 * s), 0.13 * s, 0.13 * s);
        p.drawRect(QRectF(0.36 * s, 0.24 * s, 0.20 * s, 0.09 * s));
    }
    else if (name == QLatin1String("fullscreen"))
    {
        line(0.20, 0.38, 0.20, 0.20);
        line(0.20, 0.20, 0.38, 0.20);
        line(0.80, 0.38, 0.80, 0.20);
        line(0.80, 0.20, 0.62, 0.20);
        line(0.20, 0.62, 0.20, 0.80);
        line(0.20, 0.80, 0.38, 0.80);
        line(0.80, 0.62, 0.80, 0.80);
        line(0.80, 0.80, 0.62, 0.80);
    }
    else if (name == QLatin1String("pin"))
    {
        // 图钉（置顶）：帽 + 颈 + 针，整体略斜，小尺寸下也能看出是"钉"
        p.save();
        p.translate(s * 0.5, s * 0.5);
        p.rotate(38);
        p.translate(-s * 0.5, -s * 0.5);
        p.setBrush(color);
        p.drawRoundedRect(QRectF(0.31 * s, 0.13 * s, 0.38 * s, 0.14 * s), s * 0.04, s * 0.04);
        p.setBrush(Qt::NoBrush);
        line(0.41, 0.27, 0.41, 0.50);
        line(0.59, 0.27, 0.59, 0.50);
        line(0.41, 0.50, 0.59, 0.50);
        line(0.50, 0.50, 0.50, 0.88);
        p.restore();
    }
    else if (name == QLatin1String("wallpaper"))
    {
        // 显示器 + 里面的山与太阳（桌面背景）
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(0.14 * s, 0.18 * s, 0.72 * s, 0.50 * s), s * 0.06, s * 0.06);
        line(0.36, 0.82, 0.64, 0.82);
        line(0.50, 0.68, 0.50, 0.82);
        // 太阳
        p.setBrush(color);
        p.drawEllipse(QPointF(0.34 * s, 0.32 * s), s * 0.05, s * 0.05);
        // 山
        p.setBrush(Qt::NoBrush);
        line(0.20, 0.60, 0.36, 0.42);
        line(0.36, 0.42, 0.50, 0.60);
        line(0.44, 0.60, 0.58, 0.46);
        line(0.58, 0.46, 0.80, 0.62);
    }
    else if (name == QLatin1String("paste"))
    {
        // 剪贴板：板子 + 顶部夹口
        p.drawRoundedRect(QRectF(0.22 * s, 0.24 * s, 0.56 * s, 0.60 * s), s * 0.07, s * 0.07);
        p.setBrush(color);
        p.drawRoundedRect(QRectF(0.36 * s, 0.14 * s, 0.28 * s, 0.14 * s), s * 0.05, s * 0.05);
        p.setBrush(Qt::NoBrush);
    }
    else if (name == QLatin1String("info"))
    {
        p.drawEllipse(QPointF(0.5 * s, 0.5 * s), 0.30 * s, 0.30 * s);
        line(0.50, 0.44, 0.50, 0.68);
        p.setBrush(color);
        p.drawEllipse(QPointF(0.50 * s, 0.34 * s), s * 0.035, s * 0.035);
        p.setBrush(Qt::NoBrush);
    }
    else if (name == QLatin1String("ai"))
    {
        // 四角星：AI 能力的通用意象
        p.setBrush(color);
        p.drawPolygon(QPolygonF() << QPointF(0.50 * s, 0.10 * s) << QPointF(0.62 * s, 0.38 * s)
                                  << QPointF(0.90 * s, 0.50 * s) << QPointF(0.62 * s, 0.62 * s)
                                  << QPointF(0.50 * s, 0.90 * s) << QPointF(0.38 * s, 0.62 * s)
                                  << QPointF(0.10 * s, 0.50 * s) << QPointF(0.38 * s, 0.38 * s));
        p.setBrush(Qt::NoBrush);
    }
    else if (name == QLatin1String("appearance"))
    {
        // 一个窗口 + 标题栏：最小可辨识的「窗口」符号（16px 下不糊）
        p.drawRoundedRect(QRectF(0.15 * s, 0.24 * s, 0.70 * s, 0.54 * s), s * 0.10, s * 0.10);
        line(0.15, 0.40, 0.85, 0.40);
    }
    else if (name == QLatin1String("binary"))
    {
        // 圆角框 + 三行短横：文件字节内容（与「像素网格」区分开）
        p.drawRoundedRect(QRectF(0.18 * s, 0.20 * s, 0.64 * s, 0.60 * s), s * 0.07, s * 0.07);
        line(0.30, 0.38, 0.70, 0.38);
        line(0.30, 0.50, 0.58, 0.50);
        line(0.30, 0.62, 0.48, 0.62);
    }
    else if (name == QLatin1String("lan"))
    {
        // 三点相连的网络拓扑（局域网）：点 + 连线。
        // 原先这里是双横箭头，与「格式转换」的 ⇄ 几乎一样，工具栏上分不清。
        // 点要够大（20px 下半径 ≈2px），否则只剩中间两条斜线、看着像个 V
        p.setBrush(color);
        p.drawEllipse(QPointF(0.23 * s, 0.25 * s), 0.105 * s, 0.105 * s);
        p.drawEllipse(QPointF(0.77 * s, 0.25 * s), 0.105 * s, 0.105 * s);
        p.drawEllipse(QPointF(0.50 * s, 0.77 * s), 0.105 * s, 0.105 * s);
        p.setBrush(Qt::NoBrush);
        line(0.278, 0.343, 0.452, 0.677);
        line(0.722, 0.343, 0.548, 0.677);
    }
    else if (name == QLatin1String("link"))
    {
        // 两个相扣的环：文件关联。圆弧在小尺寸下比直角矩形更清晰，
        // 不会糊成一块实心方块
        p.drawEllipse(QPointF(0.36 * s, 0.52 * s), 0.22 * s, 0.22 * s);
        p.drawEllipse(QPointF(0.64 * s, 0.48 * s), 0.22 * s, 0.22 * s);
    }
    else if (name == QLatin1String("imageurl"))
    {
        // 图片 + 外链箭头：图片 URL（相框里一座山，右上角箭头指出）
        p.drawRoundedRect(QRectF(0.14 * s, 0.30 * s, 0.58 * s, 0.52 * s), s * 0.08, s * 0.08);
        poly({{0.20, 0.73}, {0.34, 0.56}, {0.44, 0.66}, {0.54, 0.52}, {0.66, 0.73}});
        p.setBrush(color);
        p.drawEllipse(QPointF(0.29 * s, 0.43 * s), s * 0.045, s * 0.045);
        p.setBrush(Qt::NoBrush);
        // 外链箭头（留给相框右上角一个缺口，避免与框线糊在一起）
        line(0.58, 0.42, 0.86, 0.14);
        poly({{0.68, 0.14}, {0.86, 0.14}, {0.86, 0.32}});
    }
    else if (name == QLatin1String("copy"))
    {
        // 两个错位的圆角方框：复制链接
        p.drawRoundedRect(QRectF(0.34 * s, 0.34 * s, 0.44 * s, 0.44 * s), s * 0.09, s * 0.09);
        p.drawRoundedRect(QRectF(0.20 * s, 0.20 * s, 0.44 * s, 0.44 * s), s * 0.09, s * 0.09);
    }
    else if (name == QLatin1String("check"))
    {
        poly({{0.22, 0.52}, {0.42, 0.72}, {0.78, 0.30}});
    }
    else if (name == QLatin1String("settings"))
    {
        // 齿轮：外圈 8 齿 + 中孔
        for (int i = 0; i < 8; ++i)
        {
            const qreal a = i * M_PI / 4.0;
            line(0.5 + 0.30 * std::cos(a), 0.5 + 0.30 * std::sin(a), 0.5 + 0.42 * std::cos(a),
                 0.5 + 0.42 * std::sin(a));
        }
        p.drawEllipse(QPointF(0.5 * s, 0.5 * s), 0.30 * s, 0.30 * s);
        p.drawEllipse(QPointF(0.5 * s, 0.5 * s), 0.12 * s, 0.12 * s);
    }
    else if (name == QLatin1String("win_min") || name == QLatin1String("win_max") ||
             name == QLatin1String("win_restore") || name == QLatin1String("win_close"))
    {
        // 窗口控制按钮：线条更细，小尺寸下保持清晰
        p.setPen(QPen(color, s * 0.09, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (name == QLatin1String("win_min"))
        {
            line(0.26, 0.5, 0.74, 0.5);
        }
        else if (name == QLatin1String("win_max"))
        {
            p.setPen(QPen(color, s * 0.09));
            p.drawRect(QRectF(0.28 * s, 0.28 * s, 0.44 * s, 0.44 * s));
        }
        else if (name == QLatin1String("win_restore"))
        {
            p.drawRect(QRectF(0.32 * s, 0.26 * s, 0.40 * s, 0.40 * s));
            p.drawRect(QRectF(0.28 * s, 0.34 * s, 0.40 * s, 0.40 * s));
        }
        else
        { // win_close
            line(0.30, 0.30, 0.70, 0.70);
            line(0.70, 0.30, 0.30, 0.70);
        }
    }
    else
    {
        // app：相框 + 山
        p.drawRoundedRect(QRectF(0.16 * s, 0.22 * s, 0.68 * s, 0.56 * s), s * 0.07, s * 0.07);
        poly({{0.22, 0.70}, {0.40, 0.48}, {0.52, 0.62}, {0.62, 0.52}, {0.78, 0.70}});
        p.setBrush(color);
        p.drawEllipse(QPointF(0.64 * s, 0.36 * s), s * 0.05, s * 0.05);
        p.setBrush(Qt::NoBrush);
    }

    p.end();
    return pm;
}

} // namespace

QPixmap pixmap(const QString &name, int size, const QColor &color)
{
    const QColor c = color.isValid() ? color : theme::text();
    QPixmap pm = render(name, size * 2, c);
    pm.setDevicePixelRatio(2.0);
    return pm;
}

QIcon get(const QString &name, const QColor &color)
{
    const QColor c = color.isValid() ? color : theme::text();
    QIcon icon;
    icon.addPixmap(render(name, 24 * 2, c), QIcon::Normal);
    icon.addPixmap(render(name, 24 * 2, theme::textDim()), QIcon::Disabled);
    icon.addPixmap(render(name, 24 * 2, QColor(0xff, 0xff, 0xff)), QIcon::Selected);
    return icon;
}

} // namespace icons
