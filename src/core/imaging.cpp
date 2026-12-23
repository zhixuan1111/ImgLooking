#include "imaging.h"

#include "h264.h"
#include "mermaid.h"
#include "wicimage.h"

#include <QCache>
#include <QColorSpace>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QMutex>
#include <QPainter>
#include <QSet>
#include <QSvgRenderer>

#include <algorithm>

namespace
{

bool isY4m(const QString &path)
{
    return QFileInfo(path).suffix().compare(QStringLiteral("y4m"), Qt::CaseInsensitive) == 0;
}

bool isHeif(const QString &path)
{
    const QString s = QFileInfo(path).suffix().toLower();
    return s == QLatin1String("heic") || s == QLatin1String("heif") || s == QLatin1String("hif");
}

bool isSvgFile(const QString &path)
{
    return QFileInfo(path).suffix().compare(QStringLiteral("svg"), Qt::CaseInsensitive) == 0;
}

QString formatDisplayName(const QString &suffix)
{
    const QString s = suffix.toLower();
    if (s == QLatin1String("heic") || s == QLatin1String("heif") || s == QLatin1String("hif"))
        return QStringLiteral("HEIF");
    if (s == QLatin1String("jpg") || s == QLatin1String("jpeg"))
        return QStringLiteral("JPEG");
    if (s == QLatin1String("png"))
        return QStringLiteral("PNG");
    if (s == QLatin1String("gif"))
        return QStringLiteral("GIF");
    if (s == QLatin1String("webp"))
        return QStringLiteral("WebP");
    if (s == QLatin1String("bmp"))
        return QStringLiteral("BMP");
    if (s == QLatin1String("tif") || s == QLatin1String("tiff"))
        return QStringLiteral("TIFF");
    if (s == QLatin1String("svg"))
        return QStringLiteral("SVG");
    if (s == QLatin1String("ico"))
        return QStringLiteral("ICO");
    return s.toUpper();
}

LoadedImage loadYuv(const QString &path, const YuvSpec *spec, bool withHistogram)
{
    LoadedImage out;
    out.path = path;
    out.isYuv = true;
    out.fileSize = yuv::fileByteSize(path);

    // 裸 RGB / RGBA 像素流：不走 YUV 管线，这里直接解包
    if (spec && spec->isRgb)
    {
        const yuv::RgbFormat &rf = yuv::rgbFormat(spec->fmt);
        const qint64 frameBytes = qint64(spec->width) * spec->height * rf.bytesPerPixel;
        if (frameBytes <= 0)
        {
            out.error = QStringLiteral("RGB 参数无效");
            return out;
        }
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
        {
            out.error = QStringLiteral("无法读取文件");
            return out;
        }
        const qint64 total = std::max<qint64>(1, out.fileSize / frameBytes);
        const int idx = int(qBound<qint64>(0, spec->frame, total - 1));
        if (!f.seek(idx * frameBytes))
        {
            out.error = QStringLiteral("帧定位失败");
            return out;
        }
        const QImage img = yuv::decodeRgb(f.read(frameBytes), spec->width, spec->height, spec->fmt);
        if (img.isNull())
        {
            out.error = QStringLiteral("RGB 解码失败（文件大小不足或宽高不对）");
            return out;
        }
        out.image = img;
        out.spec = *spec;
        out.spec.frame = idx;
        out.formatName = QStringLiteral("raw/") + spec->fmt;
        out.frameCount = int(total);
        out.width = img.width();
        out.height = img.height();
        out.bitDepth = 8;
        out.thumbnail = makeThumb(img, QSize(208, 156));
        out.ok = true;
        if (withHistogram)
            out.histogram = computeHistogram(img);
        return out;
    }

    yuv::Frame frame;
    if (isY4m(path))
    {
        yuv::Y4mHeader hdr;
        if (!yuv::parseY4mHeader(path, &hdr))
        {
            out.error = QStringLiteral("Y4M 文件头解析失败");
            return out;
        }
        const int idx = spec ? spec->frame : 0;
        frame = yuv::readY4mFrame(path, hdr, idx, spec ? spec->matrix : QStringLiteral("auto"),
                                  spec ? spec->fullRange : false);
        out.formatName = QStringLiteral("y4m");
        out.spec = {hdr.width,
                    hdr.height,
                    yuv::y4mFormatKey(hdr),
                    spec ? spec->matrix : QStringLiteral("auto"),
                    spec ? spec->fullRange : false,
                    idx};
        const int fs = yuv::frameSize(hdr.width, hdr.height, yuv::format(out.spec.fmt));
        out.frameCount =
            fs > 0 ? int(std::max<qint64>(1, (out.fileSize - hdr.dataOffset) / (fs + 6))) : 1;
    }
    else
    {
        if (!spec)
        {
            out.error = QStringLiteral("NEED_YUV_SPEC");
            return out;
        }
        frame = yuv::readFrame(path, spec->width, spec->height, spec->fmt, spec->frame,
                               spec->matrix, spec->fullRange);
        out.spec = *spec;
        out.formatName = QStringLiteral("yuv/") + spec->fmt;
        const int fs = yuv::frameSize(spec->width, spec->height, yuv::format(spec->fmt));
        out.frameCount = fs > 0 ? int(std::max<qint64>(1, out.fileSize / fs)) : 1;
    }

    if (frame.data.isEmpty())
    {
        out.error = QStringLiteral("无法读取 YUV 帧数据");
        return out;
    }

    out.image = frame.toImage();
    out.thumbnail = makeThumb(out.image, QSize(208, 156));
    if (out.image.isNull())
    {
        out.error = QStringLiteral("YUV 解码失败");
        return out;
    }
    out.width = out.image.width();
    out.height = out.image.height();
    out.ok = true;
    if (withHistogram)
        out.histogram = computeHistogram(out.image);
    return out;
}

} // namespace

QStringList imageExtensions()
{
    QStringList exts;
    for (const QByteArray &b : QImageReader::supportedImageFormats())
        exts << QString::fromLatin1(b).toLower();
    exts << QStringLiteral("heic") << QStringLiteral("heif") << QStringLiteral("hif");
    exts << QStringLiteral("svg"); // 不依赖 qsvg 插件也能打开（走 QSvgRenderer）
    // Mermaid 要外部渲染器，没装就不把 .mmd 混进文件夹列表
    if (mermaid::canRender())
        exts << QStringLiteral("mmd") << QStringLiteral("mermaid");
    exts << QStringLiteral("yuv") << QStringLiteral("y4m") << QStringLiteral("raw")
         << QStringLiteral("i420") << QStringLiteral("nv12") << QStringLiteral("yuyv")
         << QStringLiteral("uyvy") << QStringLiteral("yuv420p");
    // 裸 RGB 像素流（扩展名只是约定，实际格式由打开时的参数对话框决定）
    exts << QStringLiteral("rgb") << QStringLiteral("rgba") << QStringLiteral("bgr")
         << QStringLiteral("bgra") << QStringLiteral("argb") << QStringLiteral("abgr")
         << QStringLiteral("rgb565") << QStringLiteral("bgr565") << QStringLiteral("rgb555")
         << QStringLiteral("bgr555");
    // H.264/H.265 裸 I 帧（Annex-B 流；264 软解系统自带，265 需 HEVC 扩展）
    exts << h264::extensions();
    exts.removeDuplicates();
    return exts;
}

bool isSvgPath(const QString &path)
{
    return isSvgFile(path);
}

QImage renderSvg(const QString &path, const QSize &target, QString *error)
{
    QSvgRenderer renderer(path);
    if (!renderer.isValid())
    {
        if (error)
            *error = QStringLiteral("SVG 解析失败（文件损坏或含不支持的 SVG 特性）");
        return QImage();
    }

    QSize natural = renderer.defaultSize();
    if (natural.isEmpty())
    {
        const QRectF vb = renderer.viewBoxF();
        if (vb.isValid())
            natural = vb.size().toSize();
    }
    if (natural.isEmpty())
        natural = QSize(512, 512);

    QSize size;
    if (target.isValid() && !target.isEmpty())
    {
        // 缩略图等场景：按目标框等比缩放
        size = natural.scaled(target, Qt::KeepAspectRatio);
    }
    else
    {
        // 查看大图：小图标放大到 1024、中等尺寸到 2048，大图保持原尺寸。
        // 矢量放大不损失信息，只为「缩放到 100% 以上」留出余量。
        const int side = qMax(natural.width(), natural.height());
        const int aim = side <= 1024 ? 1024 : (side <= 2048 ? 2048 : side);
        size = natural.scaled(aim, aim, Qt::KeepAspectRatio);
    }
    size = size.expandedTo(QSize(1, 1));

    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    if (img.isNull())
    {
        if (error)
            *error = QStringLiteral("SVG 栅格化失败：内存不足");
        return QImage();
    }
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    renderer.render(&p, QRectF(QPointF(0, 0), QSizeF(size)));
    p.end();
    return img;
}

namespace
{

// SVG 走「先栅格化、再复用通用流程」，因此直方图/胶片条/格式转换全都自动支持
LoadedImage loadSvg(const QString &path, bool withHistogram)
{
    LoadedImage out;
    out.path = path;
    out.fileSize = QFileInfo(path).size();

    QString error;
    const QImage img = renderSvg(path, QSize(), &error);
    if (img.isNull())
    {
        out.error = error.isEmpty() ? QStringLiteral("SVG 读取失败") : error;
        return out;
    }
    out.image = img;
    out.width = img.width();
    out.height = img.height();
    out.formatName = QStringLiteral("SVG");
    out.bitDepth = 8;
    out.hasAlpha = img.hasAlphaChannel();
    out.ok = true;
    out.thumbnail = makeThumb(img, QSize(208, 156));
    if (withHistogram)
        out.histogram = computeHistogram(img);
    return out;
}

// Mermaid：外部渲染成图后走通用流程（缓存由 mermaid 模块负责）。
// 显示用 PNG（Qt 的 SVG 引擎不认 mermaid 的 <style> CSS，直接栅格化会黑块）。
LoadedImage loadMermaid(const QString &path, bool withHistogram)
{
    LoadedImage out;
    out.path = path;
    out.fileSize = QFileInfo(path).size();

    QString pngPath;
    QString error;
    if (!mermaid::renderForDisplay(path, &pngPath, &error))
    {
        out.error = error; // NEED_MMDC 由界面翻成安装指引
        return out;
    }
    QImageReader reader(pngPath);
    const QImage img = reader.read();
    if (img.isNull())
    {
        out.error = QStringLiteral("Mermaid 渲染结果读取失败");
        return out;
    }
    out.image = img;
    out.width = img.width();
    out.height = img.height();
    out.formatName = QStringLiteral("Mermaid");
    out.bitDepth = 8;
    out.hasAlpha = img.hasAlphaChannel();
    out.ok = true;
    out.thumbnail = makeThumb(img, QSize(208, 156));
    if (withHistogram)
        out.histogram = computeHistogram(img);
    return out;
}

QString annexbHumanSize(qint64 bytes)
{
    if (bytes >= 1024 * 1024)
        return QStringLiteral("%.1f MB").arg(bytes / 1048576.0);
    if (bytes >= 1024)
        return QStringLiteral("%.1f KB").arg(bytes / 1024.0);
    return QStringLiteral("%1 B").arg(bytes);
}

LoadedImage loadAnnexB(const QString &path, const YuvSpec *spec, bool withHistogram)
{
    LoadedImage out;
    out.path = path;
    out.fileSize = QFileInfo(path).size();

    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
    {
        out.error = QStringLiteral("无法读取文件");
        return out;
    }
    const QByteArray data = f.readAll();

    // 扩展名直接给出编码格式的就采信；.iframe / .raw 之类没有信息的内容嗅探
    const QString sfx = QFileInfo(path).suffix().toLower();
    h264::Kind kind = h264::Kind::H264;
    bool kindOk = true;
    if (sfx == QLatin1String("265") || sfx == QLatin1String("h265") || sfx == QLatin1String("hevc"))
        kind = h264::Kind::H265;
    else if (sfx == QLatin1String("264") || sfx == QLatin1String("h264"))
        kind = h264::Kind::H264;
    else
        kind = h264::sniff(data, &kindOk);
    if (!kindOk)
    {
        out.error = QStringLiteral("无法识别 264/265 码流（没有 Annex-B 起始码）");
        return out;
    }

    const QVector<QByteArray> frames = h264::extractIDRFrames(data, kind);
    if (frames.isEmpty())
    {
        out.error = QStringLiteral("没有找到 I 帧数据（本程序只解 IDR 帧）");
        return out;
    }
    // 两遍扫描：先从请求的帧开始逐帧严格尝试（出错帧不出图），
    // 全部失败再宽松扫一遍（允许带错出图），最大化救出图像的概率
    const int start = spec ? qBound(0, spec->frame, frames.size() - 1) : 0;
    QImage img;
    QString err;
    int idx = -1;
    for (int pass = 0; pass < 2 && img.isNull(); ++pass)
    {
        for (int attempt = 0; attempt < frames.size() && img.isNull(); ++attempt)
        {
            idx = (start + attempt) % frames.size();
            err.clear();
            img = h264::decodeFrame(frames.at(idx), kind, &err, pass == 1);
        }
    }
    if (img.isNull())
    {
        out.error = err.isEmpty() ? QStringLiteral("解码失败") : err;
        return out;
    }

    out.image = img;
    out.width = img.width();
    out.height = img.height();
    out.frameCount = frames.size();
    out.formatName =
        kind == h264::Kind::H265 ? QStringLiteral("H.265 I 帧") : QStringLiteral("H.264 I 帧");
    out.bitDepth = 8;
    out.ok = true;
    out.thumbnail = makeThumb(img, QSize(208, 156));
    if (withHistogram)
        out.histogram = computeHistogram(img);

    // 码流元信息（QP / Profile / Level / NAL 数）：直接从码流头解析，
    // 不依赖解码器，264/265 都有
    const h264::FrameMeta meta = h264::parseFrameMeta(frames.at(idx), kind);
    ExifGroup stream;
    stream.name = QStringLiteral("码流信息");
    if (meta.qp >= 0)
        stream.entries << ExifEntry{QStringLiteral("量化参数 (QP)"), QString::number(meta.qp)};
    if (meta.profile >= 0)
    {
        QString name;
        if (kind == h264::Kind::H264)
        {
            switch (meta.profile)
            {
            case 66:
                name = QStringLiteral("Baseline");
                break;
            case 77:
                name = QStringLiteral("Main");
                break;
            case 88:
                name = QStringLiteral("Extended");
                break;
            case 100:
                name = QStringLiteral("High");
                break;
            case 110:
                name = QStringLiteral("High 10");
                break;
            case 122:
                name = QStringLiteral("High 4:2:2");
                break;
            case 244:
                name = QStringLiteral("High 4:4:4");
                break;
            default:
                break;
            }
        }
        else
        {
            switch (meta.profile)
            {
            case 1:
                name = QStringLiteral("Main");
                break;
            case 2:
                name = QStringLiteral("Main 10");
                break;
            case 3:
                name = QStringLiteral("Main Still");
                break;
            default:
                break;
            }
        }
        stream.entries << ExifEntry{QStringLiteral("Profile"),
                                    name.isEmpty()
                                        ? QString::number(meta.profile)
                                        : QStringLiteral("%1 (%2)").arg(name).arg(meta.profile)};
    }
    if (meta.level >= 0)
    {
        // 264 的 level_idc 直接是级别×10；265 同样（如 120 → 4.0）
        stream.entries << ExifEntry{
            QStringLiteral("Level"),
            QStringLiteral("%1 (%2)").arg(meta.level).arg(meta.level / 30.0, 0, 'f', 1)};
    }
    stream.entries << ExifEntry{QStringLiteral("I 帧序号"),
                                QStringLiteral("%1 / %2").arg(idx + 1).arg(frames.size())};
    stream.entries << ExifEntry{QStringLiteral("I 帧数据"),
                                QStringLiteral("%1（含 %2 个 NAL 单元）")
                                    .arg(annexbHumanSize(meta.frameBytes))
                                    .arg(meta.nalCount)};
    out.exif.append(stream);
    return out;
}

} // namespace

QStringList listImages(const QString &dir)
{
    QDir d(dir);
    if (!d.exists())
        return {};
    const QStringList exts = imageExtensions();
    QStringList out;
    const QFileInfoList entries = d.entryInfoList(QDir::Files | QDir::Readable, QDir::NoSort);
    for (const QFileInfo &fi : entries)
    {
        if (exts.contains(fi.suffix().toLower()))
            out << fi.absoluteFilePath();
    }
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b)
              { return QString::compare(a, b, Qt::CaseInsensitive) < 0; });
    return out;
}

QStringList listImagesRecursive(const QString &dir, int maxFiles, int *outDirCount,
                                bool *outTruncated)
{
    if (outDirCount)
        *outDirCount = 0;
    if (outTruncated)
        *outTruncated = false;
    QDir root(dir);
    if (!root.exists())
        return {};
    const QString rootAbs = QDir::cleanPath(root.absolutePath());
    const QStringList exts = imageExtensions();
    // 跳过版本控制、依赖缓存与系统回收目录；隐藏目录（以 . 开头）一并跳过
    static const QSet<QString> skipDirs = {
        QStringLiteral(".git"),         QStringLiteral(".svn"),
        QStringLiteral("node_modules"), QStringLiteral("__pycache__"),
        QStringLiteral("$recycle.bin"), QStringLiteral("system volume information"),
    };

    // 用纯路径栈迭代（避免深目录递归爆栈，也不在容器里放含 QString 的聚合结构）
    QStringList stack{rootAbs};
    QSet<QString> visited;
    QStringList out;
    QSet<QString> dirsWithImages;
    bool truncated = false;
    while (!stack.isEmpty())
    {
        const QString curAbs = stack.takeLast();
        const QFileInfo cur(curAbs);
        if (cur.isSymLink())
            continue; // 不跟随符号链接 / junction，避免循环与越界扫描
        const QString canon = cur.canonicalFilePath();
        if (!canon.isEmpty())
        {
            if (visited.contains(canon))
                continue;
            visited.insert(canon);
        }
        const QFileInfoList entries = QDir(curAbs).entryInfoList(
            QDir::Dirs | QDir::Files | QDir::Readable | QDir::NoDotAndDotDot, QDir::Name);
        bool hasImage = false;
        for (const QFileInfo &fi : entries)
        {
            if (fi.isDir())
            {
                const QString name = fi.fileName();
                if (name.startsWith(QLatin1Char('.')) || skipDirs.contains(name.toLower()) ||
                    fi.isSymLink())
                    continue;
                stack.append(fi.absoluteFilePath());
            }
            else if (fi.isFile() && exts.contains(fi.suffix().toLower()))
            {
                hasImage = true;
                if (maxFiles > 0 && out.size() >= maxFiles)
                {
                    truncated = true;
                    break;
                }
                out.append(fi.absoluteFilePath());
            }
        }
        if (hasImage)
            dirsWithImages.insert(curAbs);
        if (truncated)
            break;
    }
    // 按相对根目录的路径排序：同一文件夹的图片连续，目录顺序也可预测
    std::sort(out.begin(), out.end(),
              [&rootAbs](const QString &a, const QString &b)
              {
                  const QString ra = a.mid(rootAbs.size() + 1);
                  const QString rb = b.mid(rootAbs.size() + 1);
                  return QString::compare(ra, rb, Qt::CaseInsensitive) < 0;
              });
    if (outDirCount)
        *outDirCount = dirsWithImages.size();
    if (outTruncated)
        *outTruncated = truncated;
    return out;
}

QImage makeThumb(const QImage &image, const QSize &box)
{
    if (image.isNull() || box.isEmpty())
        return QImage();
    if (image.width() <= box.width() && image.height() <= box.height())
        return image;
    // 大图先按 4 倍箱式快速缩一次（每像素只采样一次，几乎不值一提），
    // 再做一次平滑缩放，比直接对几千万像素做平滑缩放快一个数量级。
    const QImage reduced = (image.width() > box.width() * 4 || image.height() > box.height() * 4)
                               ? image.scaled(box * 2, Qt::KeepAspectRatio, Qt::FastTransformation)
                               : image;
    return reduced.scaled(box, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

QVector<int> computeHistogram(const QImage &image)
{
    QVector<int> hist(4 * 256, 0);
    if (image.isNull())
        return hist;

    // 直方图只是统计量，大图上按 2×2 / 3×3 抽样对形状几乎没有影响，
    // 却能把数千万次像素访问降一个数量级。计数按 step² 加权保持比例。
    const qint64 pixels = qint64(image.width()) * image.height();
    int step = 1;
    if (pixels > 16000000)
        step = 3;
    else if (pixels > 5000000)
        step = 2;
    const int weight = step * step;

    QImage img = image;
    const QImage::Format fmt = img.format();
    if (fmt != QImage::Format_RGB32 && fmt != QImage::Format_ARGB32 &&
        fmt != QImage::Format_ARGB32_Premultiplied && fmt != QImage::Format_RGB888 &&
        fmt != QImage::Format_Grayscale8)
    {
        img = image.convertToFormat(QImage::Format_RGB32);
    }

    int *hr = hist.data();
    int *hg = hr + 256;
    int *hb = hg + 256;
    int *hl = hb + 256;

    const int w = img.width();
    const int h = img.height();

    auto add = [&](int r, int g, int b)
    {
        hr[r] += weight;
        hg[g] += weight;
        hb[b] += weight;
        hl[(r * 299 + g * 587 + b * 114) / 1000] += weight;
    };

    switch (img.format())
    {
    case QImage::Format_RGB888:
        for (int y = 0; y < h; y += step)
        {
            const uchar *line = img.constScanLine(y);
            for (int x = 0; x < w; x += step)
                add(line[x * 3], line[x * 3 + 1], line[x * 3 + 2]);
        }
        break;
    case QImage::Format_Grayscale8:
        for (int y = 0; y < h; y += step)
        {
            const uchar *line = img.constScanLine(y);
            for (int x = 0; x < w; x += step)
            {
                const int v = line[x];
                add(v, v, v);
            }
        }
        break;
    default: // 32 位/像素：直接按字节取，省掉 qRed/qGreen/qBlue 的调用开销
        for (int y = 0; y < h; y += step)
        {
            const uchar *line = img.constScanLine(y);
            for (int x = 0; x < w; x += step)
            {
                const uchar *p = line + x * 4;
                add(p[2], p[1], p[0]);
            }
        }
        break;
    }
    return hist;
}

LoadedImage loadImage(const QString &path, const YuvSpec *spec, bool withHistogram)
{
    if (yuv::isYuvPath(path))
        return loadYuv(path, spec, withHistogram);
    if (isSvgFile(path))
        return loadSvg(path, withHistogram);
    if (mermaid::isMermaidPath(path))
        return loadMermaid(path, withHistogram);
    if (h264::isAnnexBPath(path))
        return loadAnnexB(path, spec, withHistogram);

    LoadedImage out;
    out.path = path;
    out.fileSize = QFileInfo(path).size();

    QImageReader reader(path);
    reader.setAutoTransform(true);
    QImage img;
    QString readError;
    if (reader.canRead())
    {
        img = reader.read();
        if (img.isNull())
        {
            readError = reader.errorString();
            if (readError.isEmpty())
                readError = QStringLiteral("读取失败");
        }
    }
    // Qt 没有内置 HEIF 插件，交给系统 WIC（Windows HEIF 图像扩展）
    if (img.isNull() && isHeif(path))
        img = wic::load(path, &readError);
    if (img.isNull())
    {
        out.error = readError.isEmpty() ? QStringLiteral("不支持的文件格式或文件损坏") : readError;
        return out;
    }

    out.image = img;
    out.width = img.width();
    out.height = img.height();
    out.frameCount = std::max(1, reader.imageCount());
    out.animated = reader.supportsAnimation() && out.frameCount > 1;
    out.formatName = formatDisplayName(QFileInfo(path).suffix());
    out.bitDepth = img.depth();
    out.hasAlpha = img.hasAlphaChannel();
    const QColorSpace cs = img.colorSpace();
    if (cs.isValid())
        out.colorSpace =
            (cs == QColorSpace(QColorSpace::SRgb)) ? QStringLiteral("sRGB") : QStringLiteral("ICC");
    out.ok = true;
    out.thumbnail = makeThumb(img, QSize(208, 156));
    out.exif = readExif(path);
    if (withHistogram)
        out.histogram = computeHistogram(img);
    return out;
}

namespace
{

QString fmtFromExtension(const QString &path)
{
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == QLatin1String("i420") || ext == QLatin1String("yuv420p"))
        return QStringLiteral("I420");
    if (ext == QLatin1String("nv12"))
        return QStringLiteral("NV12");
    if (ext == QLatin1String("yuyv"))
        return QStringLiteral("YUYV");
    if (ext == QLatin1String("uyvy"))
        return QStringLiteral("UYVY");
    return QString();
}

// 缩略图缓存：胶片条来回翻页、切换目录时不必重复解码。
// 键里带上修改时间与规格，文件一变自然失效。
QMutex &thumbMutex()
{
    static QMutex m;
    return m;
}

QCache<QString, QImage> &thumbCache()
{
    static QCache<QString, QImage> cache(160);
    return cache;
}

QString thumbKey(const QString &path, int size, const YuvSpec *spec)
{
    QString key = QStringLiteral("%1|%2|%3").arg(path).arg(size).arg(QFileInfo(path).size());
    if (spec && spec->width > 0)
        key += QStringLiteral("|%1x%2|%3|%4|%5")
                   .arg(spec->width)
                   .arg(spec->height)
                   .arg(spec->fmt)
                   .arg(spec->matrix)
                   .arg(spec->fullRange ? 1 : 0);
    return key;
}

} // namespace

static QImage decodeThumbnail(const QString &path, int size, const YuvSpec *spec)
{
    if (h264::isAnnexBPath(path))
    {
        // I 帧缩略图：解码首帧（首帧永远是 IDR，不解错）
        const LoadedImage li = loadAnnexB(path, nullptr, false);
        if (!li.ok || li.image.isNull())
            return QImage();
        return li.image.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    if (yuv::isYuvPath(path))
    {
        YuvSpec local;
        if (isY4m(path))
        {
            yuv::Y4mHeader hdr;
            if (!yuv::parseY4mHeader(path, &hdr))
                return QImage();
            local = {hdr.width, hdr.height, yuv::y4mFormatKey(hdr), QStringLiteral("auto"),
                     false,     0};
        }
        else if (spec && spec->width > 0 && spec->height > 0)
        {
            local = *spec;
            local.frame = 0;
            // 只有当文件大小能被「当前参数的帧大小」整除时才可信；
            // 否则尝试扩展名命名的格式，仍不行就放弃（宁可占位也不猜错）
            const qint64 total = yuv::fileByteSize(path);
            if (total % yuv::frameSize(local.width, local.height, yuv::format(local.fmt)) != 0)
            {
                const QString extFmt = fmtFromExtension(path);
                if (extFmt.isEmpty() ||
                    total % yuv::frameSize(local.width, local.height, yuv::format(extFmt)) != 0)
                    return QImage();
                local.fmt = extFmt;
            }
        }
        else
        {
            return QImage();
        }
        const yuv::Frame f = yuv::readFrame(path, local.width, local.height, local.fmt, 0,
                                            local.matrix, local.fullRange);
        if (f.data.isEmpty())
            return QImage();
        return f.toImage().scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

    if (isSvgFile(path))
        return renderSvg(path, QSize(size, size));

    if (mermaid::isMermaidPath(path))
    {
        QString pngPath;
        if (!mermaid::renderForDisplay(path, &pngPath, nullptr))
            return QImage();
        QImageReader r(pngPath);
        const QSize natural = r.size();
        QImage img = r.read();
        if (img.isNull())
            return QImage();
        if (natural.isValid())
            return img.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return img;
    }

    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize src = reader.size();
    if (src.isValid())
    {
        const QSize target = src.scaled(size, size, Qt::KeepAspectRatio);
        reader.setScaledSize(target);
    }
    QImage img = reader.read();
    if (img.isNull() && isHeif(path))
    {
        img = wic::load(path);
        if (!img.isNull())
            return img.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    return img;
}

QImage readThumbnail(const QString &path, int size, const YuvSpec *spec)
{
    const QString key = thumbKey(path, size, spec);
    {
        QMutexLocker lock(&thumbMutex());
        if (const QImage *hit = thumbCache().object(key))
            return *hit;
    }

    const QImage thumb = decodeThumbnail(path, size, spec);
    if (!thumb.isNull())
    {
        QMutexLocker lock(&thumbMutex());
        thumbCache().insert(key, new QImage(thumb));
    }
    return thumb;
}
