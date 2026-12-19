// SVG 回归自测：显示（栅格化）与转换（SVG→PNG/JPEG、PNG→SVG 内嵌）
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QTextStream>

#include "core/converter.h"
#include "core/imaging.h"

static QTextStream out(stdout);
static int g_fail = 0;

static void check(bool cond, const QString &what)
{
    out << (cond ? "PASS  " : "FAIL  ") << what << "\n";
    if (!cond)
        ++g_fail;
}

static bool writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(data);
    f.close();
    return true;
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);

    const QString outDir =
        argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral("build/svg_out");
    QDir().mkpath(outDir);

    const QString svgPath = QDir(outDir).filePath(QStringLiteral("sample.svg"));
    const QByteArray svg = R"(<?xml version="1.0" encoding="UTF-8"?>
<svg xmlns="http://www.w3.org/2000/svg" width="400" height="300" viewBox="0 0 400 300">
  <rect width="400" height="300" fill="#c81e1e"/>
  <circle cx="300" cy="80" r="60" fill="#1e64c8"/>
  <rect x="20" y="220" width="120" height="60" fill="#1ec864"/>
</svg>
)";
    if (!writeFile(svgPath, svg))
    {
        out << "cannot write fixture\n";
        return 1;
    }

    // 1) 显示路径：loadImage 应走 QSvgRenderer 栅格化
    const LoadedImage loaded = loadImage(svgPath, nullptr, true);
    check(loaded.ok, QStringLiteral("SVG 加载成功"));
    check(loaded.width == 1024 && loaded.height == 768,
          QStringLiteral("按长边 1024 栅格化（实际 %1x%2）").arg(loaded.width).arg(loaded.height));
    check(loaded.formatName == QLatin1String("SVG"), QStringLiteral("格式识别为 SVG"));
    check(!loaded.histogram.isEmpty(), QStringLiteral("直方图可用"));

    const QColor corner = loaded.image.pixelColor(loaded.width / 2, loaded.height / 2);
    check(corner.red() > 150 && corner.green() < 90, QStringLiteral("像素颜色正确（%1,%2,%3）")
                                                         .arg(corner.red())
                                                         .arg(corner.green())
                                                         .arg(corner.blue()));

    const QImage thumb = readThumbnail(svgPath, 208, nullptr);
    check(!thumb.isNull() && thumb.width() <= 208 && thumb.height() <= 208,
          QStringLiteral("SVG 缩略图可生成（%1x%2）").arg(thumb.width()).arg(thumb.height()));

    // 2) SVG → PNG
    ConvertOptions toPng;
    toPng.targetFormat = QStringLiteral("png");
    toPng.outDir = outDir;
    toPng.overwrite = true;
    QString err;
    const QString pngPath = convertOne(svgPath, toPng, &err);
    check(!pngPath.isEmpty() && QFileInfo(pngPath).size() > 0,
          QStringLiteral("SVG → PNG：%1").arg(pngPath.isEmpty() ? err : pngPath));
    const QImage png = QImage(pngPath);
    check(png.width() == loaded.width && png.height() == loaded.height,
          QStringLiteral("PNG 尺寸与渲染尺寸一致（%1x%2）").arg(png.width()).arg(png.height()));

    // 3) SVG → JPEG
    ConvertOptions toJpg;
    toJpg.targetFormat = QStringLiteral("jpeg");
    toJpg.outDir = outDir;
    toJpg.overwrite = true;
    const QString jpgPath = convertOne(svgPath, toJpg, &err);
    check(!jpgPath.isEmpty() && QFileInfo(jpgPath).size() > 0,
          QStringLiteral("SVG → JPEG：%1").arg(jpgPath.isEmpty() ? err : jpgPath));

    // 4) 位图 → SVG（内嵌 PNG，非矢量描摹）
    ConvertOptions toSvg;
    toSvg.targetFormat = QStringLiteral("svg");
    toSvg.outDir = outDir;
    toSvg.nameSuffix = QStringLiteral("_frompng"); // 避免与 fixture 同名
    toSvg.overwrite = true;
    const QString backSvg = convertOne(pngPath, toSvg, &err);
    check(!backSvg.isEmpty(),
          QStringLiteral("PNG → SVG：%1").arg(backSvg.isEmpty() ? err : backSvg));
    QFile f(backSvg);
    f.open(QIODevice::ReadOnly);
    const QByteArray body = f.readAll();
    f.close();
    check(body.contains("<svg") && body.contains("base64"),
          QStringLiteral("输出包含 SVG 头与内嵌位图数据（%1 KB）").arg(body.size() / 1024));

    const LoadedImage reLoaded = loadImage(backSvg);
    check(reLoaded.ok, QStringLiteral("内嵌位图的 SVG 能被重新打开"));
    if (reLoaded.ok)
    {
        const QColor a = reLoaded.image.pixelColor(reLoaded.width / 2, reLoaded.height / 2);
        const QColor b = png.pixelColor(png.width() / 2, png.height() / 2);
        const int diff =
            qAbs(a.red() - b.red()) + qAbs(a.green() - b.green()) + qAbs(a.blue() - b.blue());
        check(diff <= 6, QStringLiteral("往返颜色一致（差值 %1）").arg(diff));
    }

    // 5) SVG → SVG：应原样复制，保住矢量
    ConvertOptions svgToSvg;
    svgToSvg.targetFormat = QStringLiteral("svg");
    svgToSvg.outDir = QDir(outDir).filePath(QStringLiteral("copy"));
    svgToSvg.overwrite = true;
    const QString copied = convertOne(svgPath, svgToSvg, &err);
    QFile cf(copied);
    cf.open(QIODevice::ReadOnly);
    const QByteArray copyBody = cf.readAll();
    cf.close();
    check(copied.endsWith(QStringLiteral("sample.svg")) && copyBody == svg,
          QStringLiteral("SVG → SVG 原样复制，未重新编码"));

    out << (g_fail == 0 ? "ALL PASS" : QStringLiteral("%1 FAILED").arg(g_fail)) << "\n";
    out.flush();
    return g_fail == 0 ? 0 : 1;
}
