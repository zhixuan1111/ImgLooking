// 生成应用图标 resources/app.ico（多尺寸，PNG 载荷）
// 用法：makeicon <输出路径>

#include <QBuffer>
#include <QDataStream>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QTextStream>

static QImage renderIcon(int size)
{
    QImage img(size, size, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    const qreal s = size;

    // 底板：圆角方块 + 蓝色渐变
    QLinearGradient bg(0, 0, s * 0.35, s);
    bg.setColorAt(0.0, QColor(0x4c, 0x9d, 0xf5));
    bg.setColorAt(1.0, QColor(0x1d, 0x4f, 0xa8));
    QPainterPath plate;
    plate.addRoundedRect(QRectF(0, 0, s, s), s * 0.225, s * 0.225);
    p.fillPath(plate, bg);

    // 顶部高光，让图标在小尺寸下也有立体感
    QLinearGradient gloss(0, 0, 0, s * 0.55);
    gloss.setColorAt(0.0, QColor(255, 255, 255, 46));
    gloss.setColorAt(1.0, QColor(255, 255, 255, 0));
    QPainterPath topHalf;
    topHalf.addRoundedRect(QRectF(0, 0, s, s * 0.55), s * 0.225, s * 0.225);
    p.fillPath(topHalf, gloss);

    // 相框
    const QRectF frame(s * 0.175, s * 0.245, s * 0.65, s * 0.51);
    p.setPen(QPen(QColor(255, 255, 255), s * 0.075, Qt::SolidLine, Qt::RoundCap,
                  Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(frame, s * 0.075, s * 0.075);

    // 山与太阳
    QPainterPath hills;
    hills.moveTo(s * 0.235, s * 0.675);
    hills.lineTo(s * 0.395, s * 0.475);
    hills.lineTo(s * 0.505, s * 0.600);
    hills.lineTo(s * 0.600, s * 0.500);
    hills.lineTo(s * 0.765, s * 0.675);
    p.setPen(QPen(QColor(255, 255, 255), s * 0.065, Qt::SolidLine, Qt::RoundCap,
                  Qt::RoundJoin));
    p.drawPath(hills);

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255));
    p.drawEllipse(QPointF(s * 0.640, s * 0.375), s * 0.058, s * 0.058);

    p.end();
    return img;
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QTextStream out(stdout);

    const QString path = argc > 1 ? QString::fromLocal8Bit(argv[1])
                                  : QStringLiteral("resources/app.ico");
    const QVector<int> sizes{16, 20, 24, 32, 40, 48, 64, 128, 256};

    QVector<QByteArray> blobs;
    for (int size : sizes) {
        QImage img = renderIcon(size);
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "PNG");
        buf.close();
        blobs << png;
    }

    QByteArray out_bytes;
    QDataStream ds(&out_bytes, QIODevice::WriteOnly);
    ds.setByteOrder(QDataStream::LittleEndian);
    ds << quint16(0) << quint16(1) << quint16(sizes.size()); // ICONDIR

    quint32 offset = 6 + 16 * quint32(sizes.size());
    for (int i = 0; i < sizes.size(); ++i) {
        const int s = sizes.at(i);
        ds << quint8(s >= 256 ? 0 : s) << quint8(s >= 256 ? 0 : s);
        ds << quint8(0) << quint8(0);
        ds << quint16(1) << quint16(32);
        ds << quint32(blobs.at(i).size()) << offset;
        offset += quint32(blobs.at(i).size());
    }
    for (const QByteArray &b : blobs)
        out_bytes.append(b);

    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        out << "无法写入 " << path << "\n";
        return 1;
    }
    f.write(out_bytes);
    f.close();
    out << "已生成 " << path << "（" << sizes.size() << " 个尺寸，" << out_bytes.size()
        << " 字节）\n";
    out.flush();
    return 0;
}
