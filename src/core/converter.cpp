#include "converter.h"

#include "mermaid.h"
#include "wicimage.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageWriter>
#include <QPainter>
#include <QSvgGenerator>

namespace
{

const QMap<QString, FormatInfo> &formatTable()
{
    static const QMap<QString, FormatInfo> table = {
        {QStringLiteral("png"),
         {QStringLiteral(".png"), QStringLiteral("PNG   无损 / 支持透明"), true}},
        {QStringLiteral("heif"),
         {QStringLiteral(".heif"), QStringLiteral("HEIF  高效图像格式（HEVC）"), true}},
        {QStringLiteral("jpeg"),
         {QStringLiteral(".jpg"), QStringLiteral("JPEG  有损 / 体积小"), true}},
        {QStringLiteral("webp"),
         {QStringLiteral(".webp"), QStringLiteral("WebP  现代有损/无损"), true}},
        {QStringLiteral("bmp"),
         {QStringLiteral(".bmp"), QStringLiteral("BMP   无压缩位图"), false}},
        {QStringLiteral("tiff"),
         {QStringLiteral(".tiff"), QStringLiteral("TIFF  无损归档"), false}},
        {QStringLiteral("ppm"), {QStringLiteral(".ppm"), QStringLiteral("PPM   裸位图"), false}},
        {QStringLiteral("ico"),
         {QStringLiteral(".ico"), QStringLiteral("ICO   图标（最大 256）"), false}},
        {QStringLiteral("svg"),
         {QStringLiteral(".svg"), QStringLiteral("SVG   矢量容器（位图以内嵌 PNG 写入）"), false}},
        {QStringLiteral("yuv"),
         {QStringLiteral(".yuv"), QStringLiteral("YUV   裸流 / 交给编码器或算法"), false}},
        {QStringLiteral("rgb"),
         {QStringLiteral(".rgb"), QStringLiteral("RGB   裸像素流（RGB888，无文件头）"), false}},
    };
    return table;
}

QImage flattenAlpha(const QImage &img, const QColor &background)
{
    if (!img.hasAlphaChannel())
        return img;
    QImage flat(img.size(), QImage::Format_RGB32);
    flat.fill(background);
    QPainter p(&flat);
    p.drawImage(0, 0, img);
    p.end();
    return flat;
}

QByteArray imageToRgb888(const QImage &src)
{
    const QImage img =
        src.format() == QImage::Format_RGB888 ? src : src.convertToFormat(QImage::Format_RGB888);
    const int w = img.width();
    const int h = img.height();
    QByteArray out;
    out.reserve(w * h * 3);
    for (int y = 0; y < h; ++y)
        out.append(reinterpret_cast<const char *>(img.scanLine(y)), w * 3);
    return out;
}

} // namespace

QString ConvertOptions::outputPath(const QString &src) const
{
    const FormatInfo info =
        formatTable().value(targetFormat, {QStringLiteral(".") + targetFormat, {}, false});
    const QString stem = QFileInfo(src).completeBaseName() + nameSuffix;
    const QString dir = outDir.isEmpty() ? QFileInfo(src).absolutePath() : outDir;
    return QDir(dir).filePath(stem + info.ext);
}

QMap<QString, FormatInfo> exportFormats()
{
    // 注意：supportedImageFormats() 是按值返回的 QList，
    // 写成 QSet(f().begin(), f().end()) 会拿到两个不同临时对象的迭代器，
    // 区间构造直接越界读 → 崩溃。必须先落到一个具名变量。
    const QList<QByteArray> available = QImageWriter::supportedImageFormats();
    const QSet<QByteArray> supported(available.begin(), available.end());
    QMap<QString, FormatInfo> out;
    for (auto it = formatTable().constBegin(); it != formatTable().constEnd(); ++it)
    {
        // yuv / svg / rgb 由本程序自己写，不在 QImageWriter 的格式表里
        const bool inTable = it.key() == QLatin1String("yuv") || it.key() == QLatin1String("svg") ||
                             it.key() == QLatin1String("rgb") ||
                             supported.contains(it.key().toLatin1());
        // HEIF 依赖系统编码器（Windows 自带解码、通常不带编码）
        const bool heifOk = it.key() == QLatin1String("heif") && wic::canEncodeHeif();
        if (inTable || heifOk)
            out.insert(it.key(), it.value());
    }
    return out;
}

QStringList yuvExportFormats()
{
    return {QStringLiteral("I420"), QStringLiteral("YV12"), QStringLiteral("NV12"),
            QStringLiteral("NV21"), QStringLiteral("I422"), QStringLiteral("NV16"),
            QStringLiteral("I444"), QStringLiteral("YUYV"), QStringLiteral("UYVY"),
            QStringLiteral("YVYU"), QStringLiteral("GREY")};
}

bool writeSvg(const QImage &image, const QString &path, QString *error)
{
    if (image.isNull())
    {
        if (error)
            *error = QStringLiteral("没有可写入的图像");
        return false;
    }
    QSvgGenerator gen;
    gen.setFileName(path);
    gen.setSize(image.size());
    gen.setViewBox(QRect(QPoint(0, 0), image.size()));
    gen.setResolution(96);
    gen.setTitle(QFileInfo(path).completeBaseName());
    gen.setDescription(QStringLiteral("ImgLooking：位图以内嵌 PNG 写入的 SVG 容器，未做矢量描摹"));

    QPainter p;
    if (!p.begin(&gen))
    {
        if (error)
            *error = QStringLiteral("无法写入 SVG 文件");
        return false;
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.drawImage(0, 0, image);
    p.end();

    if (QFileInfo(path).size() <= 0)
    {
        if (error)
            *error = QStringLiteral("SVG 写入失败（文件为空）");
        return false;
    }
    return true;
}

QString convertOne(const QString &src, const ConvertOptions &opts, QString *error)
{
    const QString dst = opts.outputPath(src);
    if (QFileInfo(dst).absoluteFilePath() == QFileInfo(src).absoluteFilePath())
    {
        if (error)
            *error = QStringLiteral("输出路径与原文件相同");
        return QString();
    }
    if (QFileInfo::exists(dst) && !opts.overwrite)
    {
        if (error)
            *error = QStringLiteral("目标文件已存在");
        return QString();
    }

    const YuvSpec *spec = opts.hasSrcSpec ? &opts.srcSpec : nullptr;
    const LoadedImage loaded = loadImage(src, spec, false);
    if (!loaded.ok)
    {
        if (error)
        {
            *error = loaded.error == QLatin1String("NEED_YUV_SPEC")
                         ? QStringLiteral("裸 YUV 需要先指定尺寸参数")
                         : loaded.error;
        }
        return QString();
    }

    QImage img = loaded.image;
    if (opts.scalePercent != 100)
    {
        const int pct = qBound(1, opts.scalePercent, 1000);
        const QSize size(qMax(1, img.width() * pct / 100), qMax(1, img.height() * pct / 100));
        img = img.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }

    QDir().mkpath(QFileInfo(dst).absolutePath());

    if (opts.targetFormat == QLatin1String("svg"))
    {
        // 能拿到矢量源就原样复制，保住矢量信息：SVG 直接复制，
        // Mermaid 复制的是渲染出来的那份 SVG（不是内嵌位图）。
        QString vectorSrc;
        if (isSvgPath(src))
        {
            vectorSrc = src;
        }
        else if (mermaid::isMermaidPath(src))
        {
            QString mErr;
            if (!mermaid::renderVector(src, &vectorSrc, &mErr))
            {
                if (error)
                    *error = mErr;
                return QString();
            }
        }
        if (!vectorSrc.isEmpty() && opts.scalePercent == 100)
        {
            if (QFile::exists(dst) && !QFile::remove(dst))
            {
                if (error)
                    *error = QStringLiteral("无法覆盖目标文件");
                return QString();
            }
            if (!QFile::copy(vectorSrc, dst))
            {
                if (error)
                    *error = QStringLiteral("复制 SVG 失败");
                return QString();
            }
            return dst;
        }
        if (!writeSvg(img, dst, error))
            return QString();
        return dst;
    }

    if (opts.targetFormat == QLatin1String("rgb"))
    {
        // 裸像素流没有文件头，写出时固定 RGB888（3 字节/像素），
        // 下次打开只要给出宽高就能还原。
        img = flattenAlpha(img, Qt::black);
        const QByteArray rgb = imageToRgb888(img);
        const QByteArray data = yuv::encodeRgb(reinterpret_cast<const uchar *>(rgb.constData()),
                                               img.width(), img.height(), QStringLiteral("RGB888"));
        if (data.isEmpty())
        {
            if (error)
                *error = QStringLiteral("RGB 编码失败");
            return QString();
        }
        QFile file(dst);
        if (!file.open(QIODevice::WriteOnly))
        {
            if (error)
                *error = QStringLiteral("无法写入文件：") + file.errorString();
            return QString();
        }
        file.write(data);
        file.close();
        return dst;
    }

    if (opts.targetFormat == QLatin1String("yuv"))
    {
        img = flattenAlpha(img, Qt::black);
        const yuv::Format f = yuv::format(opts.yuvFormat);
        if (f.layout == yuv::Layout::Packed && (img.width() % 2))
        {
            if (error)
                *error =
                    QStringLiteral("YUYV / UYVY / YVYU 需要偶数宽度（可先用百分比缩放到偶数宽）");
            return QString();
        }
        const QByteArray rgb = imageToRgb888(img);
        const QByteArray data =
            yuv::encodeRgb888(reinterpret_cast<const uchar *>(rgb.constData()), img.width(),
                              img.height(), opts.yuvFormat, opts.yuvMatrix, opts.yuvFullRange);
        if (data.isEmpty())
        {
            if (error)
                *error = QStringLiteral("YUV 编码失败");
            return QString();
        }
        QFile file(dst);
        if (!file.open(QIODevice::WriteOnly))
        {
            if (error)
                *error = QStringLiteral("无法写入文件：") + file.errorString();
            return QString();
        }
        file.write(data);
        file.close();
        return dst;
    }

    if (opts.targetFormat == QLatin1String("ico") && (img.width() > 256 || img.height() > 256))
    {
        img = img.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    if (opts.targetFormat == QLatin1String("jpeg"))
        img = flattenAlpha(img, Qt::white);

    if (opts.targetFormat == QLatin1String("heif"))
    {
        img = flattenAlpha(img, Qt::black);
        QString heifError;
        if (!wic::saveHeif(img, dst, &heifError))
        {
            if (error)
                *error = heifError;
            return QString();
        }
        return dst;
    }

    QImageWriter writer(dst, opts.targetFormat.toLatin1());
    const FormatInfo info = formatTable().value(opts.targetFormat);
    if (info.quality)
        writer.setQuality(opts.quality);
    if (!writer.write(img))
    {
        if (error)
            *error = writer.errorString();
        return QString();
    }
    return dst;
}
