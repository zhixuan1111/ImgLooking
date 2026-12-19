// 性能基准：拆开统计「加载一张图」的各阶段耗时，以及画布绘制的帧耗时。
// 用法：bench [目录] [--gen]
//   --gen 时先在该目录生成测试图片（6000x4000 PNG / JPEG）

#include "core/exif.h"
#include "core/imaging.h"

#include <QGuiApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>
#include <QRandomGenerator>
#include <QTextStream>

#include <cmath>

namespace
{

QTextStream &out()
{
    static QTextStream s(stdout);
    return s;
}

QImage makeSynthetic(int w, int h, int seed)
{
    QImage img(w, h, QImage::Format_RGB32);
    QRandomGenerator rng{quint32(seed)};
    for (int y = 0; y < h; ++y)
    {
        QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        const int g = y * 255 / (h - 1);
        for (int x = 0; x < w; ++x)
        {
            const int r = x * 255 / (w - 1);
            const int n = int(rng.generate() & 0x1F);
            line[x] = qRgb(qBound(0, (r + n) >> 1, 255), qBound(0, (g + n) >> 1, 255),
                           qBound(0, 128 + ((r ^ g) >> 2), 255));
        }
    }
    return img;
}

double ms(qint64 ns)
{
    return double(ns) / 1e6;
}

void generate(const QString &dir)
{
    QDir().mkpath(dir);
    const QString png = dir + QStringLiteral("/big.png");
    const QString jpg = dir + QStringLiteral("/big.jpg");
    if (!QFileInfo::exists(png))
    {
        const QImage img = makeSynthetic(6000, 4000, 7);
        QImageWriter w(png, "png");
        w.setQuality(90);
        w.write(img);
        QImageWriter j(jpg, "jpeg");
        j.setQuality(90);
        j.write(img);
        out() << "生成测试图片: " << png << " / " << jpg << "\n";
    }
    // 胶片条缩略图测试集
    for (int i = 0; i < 12; ++i)
    {
        const QString p = dir + QStringLiteral("/thumb_%1.jpg").arg(i, 2, 10, QChar('0'));
        if (QFileInfo::exists(p))
            continue;
        const QImage img = makeSynthetic(3000, 2000, 100 + i);
        QImageWriter w(p, "jpeg");
        w.setQuality(85);
        w.write(img);
    }
    out().flush();
}

void benchOne(const QString &path)
{
    const QFileInfo fi(path);
    out() << "\n=== " << fi.fileName() << "  (" << ms(fi.size()) << " ...) " << fi.size() / 1024
          << " KB ===\n";

    // 1) 纯解码
    qint64 bestDecode = LLONG_MAX;
    QImage decoded;
    for (int i = 0; i < 3; ++i)
    {
        QElapsedTimer t;
        t.start();
        QImageReader reader(path);
        reader.setAutoTransform(true);
        decoded = reader.read();
        bestDecode = qMin(bestDecode, t.nsecsElapsed());
    }
    out() << QStringLiteral("  解码          %1 ms  (%2x%3)\n")
                 .arg(ms(bestDecode), 0, 'f', 1)
                 .arg(decoded.width())
                 .arg(decoded.height());

    // 2) EXIF
    qint64 bestExif = LLONG_MAX;
    for (int i = 0; i < 5; ++i)
    {
        QElapsedTimer t;
        t.start();
        const auto groups = readExif(path);
        Q_UNUSED(groups)
        bestExif = qMin(bestExif, t.nsecsElapsed());
    }
    out() << QStringLiteral("  EXIF          %1 ms\n").arg(ms(bestExif), 0, 'f', 2);

    // 3) 直方图
    qint64 bestHist = LLONG_MAX;
    for (int i = 0; i < 3; ++i)
    {
        QElapsedTimer t;
        t.start();
        const QVector<int> h = computeHistogram(decoded);
        Q_UNUSED(h)
        bestHist = qMin(bestHist, t.nsecsElapsed());
    }
    out() << QStringLiteral("  直方图        %1 ms\n").arg(ms(bestHist), 0, 'f', 1);

    // 4) 完整 loadImage
    qint64 bestFull = LLONG_MAX;
    for (int i = 0; i < 3; ++i)
    {
        QElapsedTimer t;
        t.start();
        const LoadedImage li = loadImage(path, nullptr, true);
        bestFull = qMin(bestFull, t.nsecsElapsed());
        if (!li.ok)
            out() << "  加载失败: " << li.error << "\n";
    }
    out() << QStringLiteral("  loadImage 合计 %1 ms\n").arg(ms(bestFull), 0, 'f', 1);

    // 4b) 降采样预览（JPEG 走 DCT 缩放才便宜）
    if (QFileInfo(path).suffix().compare(QStringLiteral("jpg"), Qt::CaseInsensitive) == 0 ||
        QFileInfo(path).suffix().compare(QStringLiteral("jpeg"), Qt::CaseInsensitive) == 0)
    {
        for (const QSize target : {QSize(1600, 1600), QSize(1500, 1000), QSize(750, 500)})
        {
            qint64 best = LLONG_MAX;
            QSize got;
            for (int i = 0; i < 3; ++i)
            {
                QElapsedTimer t;
                t.start();
                QImageReader r(path);
                r.setScaledSize(target);
                const QImage prev = r.read();
                got = prev.size();
                best = qMin(best, t.nsecsElapsed());
            }
            out() << QStringLiteral("  预览 %1x%2 → 实际 %3x%4   %5 ms\n")
                         .arg(target.width())
                         .arg(target.height())
                         .arg(got.width())
                         .arg(got.height())
                         .arg(ms(best), 0, 'f', 1);
        }
    }

    // 5) 绘制一帧（模拟画布：把整幅图平滑缩到视口大小）
    const QSize view(1400, 900);
    QImage back(view, QImage::Format_RGB32);
    qint64 bestPaint = LLONG_MAX;
    for (int i = 0; i < 5; ++i)
    {
        QElapsedTimer t;
        t.start();
        QPainter p(&back);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(QRect(QPoint(0, 0), view), decoded, decoded.rect());
        p.end();
        bestPaint = qMin(bestPaint, t.nsecsElapsed());
    }
    out() << QStringLiteral("  绘制一帧      %1 ms （整幅平滑缩放到 1400x900）\n")
                 .arg(ms(bestPaint), 0, 'f', 1);
    out().flush();
}

void benchThumbs(const QString &dir)
{
    const QStringList files = QDir(dir).entryList({QStringLiteral("thumb_*.jpg")}, QDir::Files);
    if (files.isEmpty())
        return;
    qint64 best = LLONG_MAX;
    for (int round = 0; round < 3; ++round)
    {
        QElapsedTimer t;
        t.start();
        for (const QString &f : files)
            readThumbnail(QDir(dir).filePath(f), 120, nullptr);
        best = qMin(best, t.nsecsElapsed());
    }
    out() << QStringLiteral(
                 "\n=== 缩略图 %1 张（3000x2000 JPEG → 120px）合计 %2 ms，平均 %3 ms/张 ===\n")
                 .arg(files.size())
                 .arg(ms(best), 0, 'f', 1)
                 .arg(ms(best) / files.size(), 0, 'f', 2);
    out().flush();
}

} // namespace

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);

    QString dir = QStringLiteral("bench_data");
    bool gen = false;
    for (int i = 1; i < argc; ++i)
    {
        const QString a = QString::fromLocal8Bit(argv[i]);
        if (a == QLatin1String("--gen"))
            gen = true;
        else if (!a.startsWith('-'))
            dir = a;
    }

    if (gen)
        generate(dir);

    const QString png = dir + QStringLiteral("/big.png");
    const QString jpg = dir + QStringLiteral("/big.jpg");
    if (QFileInfo::exists(jpg))
        benchOne(jpg);
    if (QFileInfo::exists(png))
        benchOne(png);
    benchThumbs(dir);
    return 0;
}
