#include "yuv.h"

#include <QHash>
#include <QFile>
#include <QFileInfo>
#include <QtMath>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace yuv
{

// ---------------------------------------------------------------------------
// 格式表
// ---------------------------------------------------------------------------

const QVector<Format> &formats()
{
    static const QVector<Format> list = {
        {QStringLiteral("I420"), QStringLiteral("I420 / YU12 (4:2:0 planar)"),
         QStringLiteral("最通用的 4:2:0 平面格式"), Layout::Planar, Order::YUV, 2, 2},
        {QStringLiteral("YV12"), QStringLiteral("YV12 (4:2:0 planar, V 在前)"),
         QStringLiteral("与 I420 相同但 U/V 顺序相反"), Layout::Planar, Order::YVU, 2, 2},
        {QStringLiteral("NV12"), QStringLiteral("NV12 (4:2:0 semi-planar)"),
         QStringLiteral("Windows / 硬件解码常用"), Layout::Semi, Order::UV, 2, 2},
        {QStringLiteral("NV21"), QStringLiteral("NV21 (4:2:0 semi-planar, V 在前)"),
         QStringLiteral("Android 相机常用"), Layout::Semi, Order::VU, 2, 2},
        {QStringLiteral("I422"), QStringLiteral("I422 / YU16 (4:2:2 planar)"),
         QStringLiteral("水平方向不降采样"), Layout::Planar, Order::YUV, 2, 1},
        {QStringLiteral("NV16"), QStringLiteral("NV16 (4:2:2 semi-planar)"),
         QStringLiteral("4:2:2 交错色度"), Layout::Semi, Order::UV, 2, 1},
        {QStringLiteral("I444"), QStringLiteral("I444 / YU24 (4:4:4 planar)"),
         QStringLiteral("无色度损失"), Layout::Planar, Order::YUV, 1, 1},
        {QStringLiteral("YUYV"), QStringLiteral("YUYV / YUY2 (packed 4:2:2)"),
         QStringLiteral("采集卡 / USB 摄像头常用"), Layout::Packed, Order::YUYV, 2, 1},
        {QStringLiteral("UYVY"), QStringLiteral("UYVY (packed 4:2:2)"),
         QStringLiteral("DirectShow 常用"), Layout::Packed, Order::UYVY, 2, 1},
        {QStringLiteral("YVYU"), QStringLiteral("YVYU (packed 4:2:2)"),
         QStringLiteral("较少见，U/V 互换"), Layout::Packed, Order::YVYU, 2, 1},
        {QStringLiteral("GREY"), QStringLiteral("GREY / Y800 (单通道)"),
         QStringLiteral("仅亮度平面"), Layout::Grey, Order::Y, 1, 1},
    };
    return list;
}

const Format &format(const QString &key)
{
    const QString k = key.toUpper();
    for (const Format &f : formats())
    {
        if (f.key == k)
            return f;
    }
    return formats().first();
}

const QStringList &formatKeys()
{
    static QStringList keys;
    if (keys.isEmpty())
    {
        for (const Format &f : formats())
            keys << f.key;
    }
    return keys;
}

int frameSize(int width, int height, const Format &f)
{
    const int cw = (width + f.sx - 1) / f.sx;
    const int ch = (height + f.sy - 1) / f.sy;
    switch (f.layout)
    {
    case Layout::Grey:
        return width * height;
    case Layout::Planar:
    case Layout::Semi:
        return width * height + 2 * cw * ch;
    case Layout::Packed:
        return width * height * 2;
    }
    return width * height;
}

const QVector<ColorMatrix> &matrices()
{
    static const QVector<ColorMatrix> list = {
        {QStringLiteral("bt601"), QStringLiteral("BT.601  SD"), 0.299, 0.114},
        {QStringLiteral("bt709"), QStringLiteral("BT.709  HD"), 0.2126, 0.0722},
        {QStringLiteral("bt2020"), QStringLiteral("BT.2020 UHD"), 0.2627, 0.0593},
    };
    return list;
}

ColorMatrix resolveMatrix(const QString &key)
{
    const QString k = key.toLower();
    for (const ColorMatrix &m : matrices())
    {
        if (m.key == k)
            return m;
    }
    return matrices().first();
}

namespace
{

// 格式 key ↔ 文件扩展名 的唯一映射表（yuvExtensions / isRgbExtension 共用）
const QHash<QString, QString> &rgbExtMap()
{
    static const QHash<QString, QString> m = {
        {QStringLiteral("RGB888"), QStringLiteral("rgb")},
        {QStringLiteral("BGR888"), QStringLiteral("bgr")},
        {QStringLiteral("RGBA8888"), QStringLiteral("rgba")},
        {QStringLiteral("BGRA8888"), QStringLiteral("bgra")},
        {QStringLiteral("ARGB8888"), QStringLiteral("argb")},
        {QStringLiteral("ABGR8888"), QStringLiteral("abgr")},
        {QStringLiteral("RGB565"), QStringLiteral("rgb565")},
        {QStringLiteral("BGR565"), QStringLiteral("bgr565")},
        {QStringLiteral("RGB555"), QStringLiteral("rgb555")},
        {QStringLiteral("BGR555"), QStringLiteral("bgr555")},
    };
    return m;
}

} // namespace

QStringList yuvExtensions()
{
    QStringList exts = {QStringLiteral("yuv"),  QStringLiteral("y4m"),    QStringLiteral("raw"),
                        QStringLiteral("i420"), QStringLiteral("nv12"),   QStringLiteral("yuyv"),
                        QStringLiteral("uyvy"), QStringLiteral("yuv420p")};
    // 裸 RGB 像素流也走同一条"需要宽高参数"的管线
    for (const QString &e : rgbExtMap())
        exts << e;
    exts.removeDuplicates();
    return exts;
}

bool isRgbExtension(const QString &ext)
{
    if (ext.isEmpty())
        return false;
    return rgbExtMap().values().contains(ext.toLower());
}

bool isYuvPath(const QString &path)
{
    return yuvExtensions().contains(QFileInfo(path).suffix().toLower());
}

qint64 fileByteSize(const QString &path)
{
    return QFileInfo(path).size();
}

// ---------------------------------------------------------------------------
// 查找表
// ---------------------------------------------------------------------------

namespace
{

inline uchar clamp8(int v)
{
    return static_cast<uchar>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

struct Luts
{
    std::array<int, 256> yt{};
    std::array<int, 256> rv{};
    std::array<int, 256> bu{};
    std::array<int, 256> gu{};
    std::array<int, 256> gv{};
};

Luts buildLuts(const ColorMatrix &m, bool fullRange)
{
    const double ys = fullRange ? 1.0 : 255.0 / 219.0;
    const double yOff = fullRange ? 0.0 : 16.0;
    const double cs = fullRange ? 1.0 : 255.0 / 224.0;
    const double kr = m.kr, kb = m.kb, kg = m.kg();

    Luts t;
    for (int i = 0; i < 256; ++i)
    {
        t.yt[i] = clamp8(static_cast<int>(std::lround((i - yOff) * ys)));
        const double c = i - 128.0;
        t.rv[i] = static_cast<int>(std::lround(2.0 * (1.0 - kr) * c * cs));
        t.bu[i] = static_cast<int>(std::lround(2.0 * (1.0 - kb) * c * cs));
        t.gu[i] = static_cast<int>(std::lround(-2.0 * kb * (1.0 - kb) / kg * c * cs));
        t.gv[i] = static_cast<int>(std::lround(-2.0 * kr * (1.0 - kr) / kg * c * cs));
    }
    return t;
}

// 下标 = 实际值 + 512
const int *clipTable()
{
    static int table[1024];
    static bool ready = false;
    if (!ready)
    {
        for (int i = 0; i < 1024; ++i)
            table[i] = clamp8(i - 512);
        ready = true;
    }
    return table;
}

inline int clip(int v)
{
    static const int *t = clipTable();
    if (v < -512)
        v = -512;
    if (v > 511)
        v = 511;
    return t[v + 512];
}

struct Planes
{
    const uchar *y = nullptr;
    const uchar *u = nullptr;
    const uchar *v = nullptr;
    int cw = 0;
    int ch = 0;
    int step = 1; // semi-planar 的 UV 交错步长是 2
};

Planes splitPlanes(const QByteArray &data, int w, int h, const Format &f)
{
    Planes p;
    const uchar *base = reinterpret_cast<const uchar *>(data.constData());
    p.y = base;
    p.cw = (w + f.sx - 1) / f.sx;
    p.ch = (h + f.sy - 1) / f.sy;

    if (f.layout == Layout::Planar)
    {
        const uchar *c0 = base + w * h;
        const uchar *c1 = c0 + p.cw * p.ch;
        if (f.order == Order::YVU)
        {
            p.v = c0;
            p.u = c1;
        }
        else
        {
            p.u = c0;
            p.v = c1;
        }
    }
    else if (f.layout == Layout::Semi)
    {
        const uchar *c = base + w * h;
        p.step = 2;
        if (f.order == Order::VU)
        {
            p.v = c;
            p.u = c + 1;
        }
        else
        {
            p.u = c;
            p.v = c + 1;
        }
    }
    return p;
}

} // namespace

// ---------------------------------------------------------------------------
// 解码
// ---------------------------------------------------------------------------

QImage Frame::toImage() const
{
    if (width <= 0 || height <= 0 || fmt.key.isEmpty())
        return QImage();

    const int need = frameSize(width, height, fmt);
    QByteArray padded;
    const QByteArray *src = &data;
    if (data.size() < need)
    {
        padded = data;
        padded.append(QByteArray(need - data.size(), '\0'));
        src = &padded;
    }

    const Luts t = buildLuts(resolveMatrix(matrix), fullRange);
    QImage img(width, height, QImage::Format_RGB888);
    const uchar *bytes = reinterpret_cast<const uchar *>(src->constData());

    if (fmt.layout == Layout::Grey)
    {
        for (int j = 0; j < height; ++j)
        {
            uchar *line = img.scanLine(j);
            const uchar *row = bytes + j * width;
            for (int i = 0; i < width; ++i)
            {
                const int yy = t.yt[row[i]];
                line[i * 3] = static_cast<uchar>(yy);
                line[i * 3 + 1] = static_cast<uchar>(yy);
                line[i * 3 + 2] = static_cast<uchar>(yy);
            }
        }
        return img;
    }

    if (fmt.layout == Layout::Packed)
    {
        const Order order = fmt.order;
        for (int j = 0; j < height; ++j)
        {
            uchar *line = img.scanLine(j);
            const uchar *row = bytes + j * width * 2;
            for (int i = 0; i < width; i += 2)
            {
                const uchar *p = row + i * 2;
                uchar y0, y1, uu, vv;
                if (order == Order::YUYV)
                {
                    y0 = p[0];
                    uu = p[1];
                    y1 = p[2];
                    vv = p[3];
                }
                else if (order == Order::UYVY)
                {
                    uu = p[0];
                    y0 = p[1];
                    vv = p[2];
                    y1 = p[3];
                }
                else
                { // YVYU
                    y0 = p[0];
                    vv = p[1];
                    y1 = p[2];
                    uu = p[3];
                }
                const int rv = t.rv[vv], bu = t.bu[uu];
                const int gy = t.gu[uu] + t.gv[vv];
                const int a = t.yt[y0], b = t.yt[y1];
                line[i * 3] = static_cast<uchar>(clip(a + rv));
                line[i * 3 + 1] = static_cast<uchar>(clip(a + gy));
                line[i * 3 + 2] = static_cast<uchar>(clip(a + bu));
                line[i * 3 + 3] = static_cast<uchar>(clip(b + rv));
                line[i * 3 + 4] = static_cast<uchar>(clip(b + gy));
                line[i * 3 + 5] = static_cast<uchar>(clip(b + bu));
            }
        }
        return img;
    }

    const Planes p = splitPlanes(*src, width, height, fmt);
    for (int j = 0; j < height; ++j)
    {
        uchar *line = img.scanLine(j);
        const uchar *yrow = p.y + j * width;
        const uchar *urow = p.u + qint64(j / fmt.sy) * p.cw * p.step;
        const uchar *vrow = p.v + qint64(j / fmt.sy) * p.cw * p.step;
        for (int i = 0; i < width; ++i)
        {
            const int c = (i / fmt.sx) * p.step;
            const int rv = t.rv[vrow[c]];
            const int bu = t.bu[urow[c]];
            const int gy = t.gu[urow[c]] + t.gv[vrow[c]];
            const int yy = t.yt[yrow[i]];
            line[i * 3] = static_cast<uchar>(clip(yy + rv));
            line[i * 3 + 1] = static_cast<uchar>(clip(yy + gy));
            line[i * 3 + 2] = static_cast<uchar>(clip(yy + bu));
        }
    }
    return img;
}

// ---------------------------------------------------------------------------
// 读取
// ---------------------------------------------------------------------------

Frame readFrame(const QString &path, int width, int height, const QString &fmtKey, int index,
                const QString &matrix, bool fullRange)
{
    Frame f;
    f.width = width;
    f.height = height;
    f.fmt = format(fmtKey);
    f.matrix = matrix;
    f.fullRange = fullRange;

    const int fs = frameSize(width, height, f.fmt);
    if (fs <= 0)
        return f;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return f;

    const qint64 total = std::max<qint64>(1, file.size() / fs);
    f.index = static_cast<int>(qBound<qint64>(0, index, total - 1));
    if (!file.seek(static_cast<qint64>(f.index) * fs))
        return f;
    f.data = file.read(fs);
    return f;
}

bool parseY4mHeader(const QString &path, Y4mHeader *out)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray head = file.read(256);
    if (!head.startsWith("YUV4MPEG2"))
        return false;
    const int end = head.indexOf('\n');
    if (end < 0)
        return false;

    Y4mHeader hdr;
    hdr.dataOffset = end + 1;
    const QList<QByteArray> tokens = head.left(end).split(' ');
    for (int i = 1; i < tokens.size(); ++i)
    {
        const QByteArray &tok = tokens.at(i);
        if (tok.size() < 2)
            continue;
        const char tag = tok.at(0);
        const QByteArray val = tok.mid(1);
        switch (tag)
        {
        case 'W':
            hdr.width = val.toInt();
            break;
        case 'H':
            hdr.height = val.toInt();
            break;
        case 'F':
        {
            const QList<QByteArray> parts = val.split(':');
            hdr.fpsNum = parts.value(0).toInt();
            hdr.fpsDen = parts.size() > 1 ? parts.value(1).toInt() : 1;
            if (hdr.fpsDen <= 0)
                hdr.fpsDen = 1;
            break;
        }
        case 'C':
            hdr.colorspace = QString::fromLatin1(val);
            break;
        default:
            break;
        }
    }
    if (hdr.width <= 0 || hdr.height <= 0)
        return false;
    if (out)
        *out = hdr;
    return true;
}

QString y4mFormatKey(const Y4mHeader &hdr)
{
    const QString cs = hdr.colorspace.toLower();
    if (cs.startsWith(QStringLiteral("444")))
        return QStringLiteral("I444");
    if (cs.startsWith(QStringLiteral("422")))
        return QStringLiteral("I422");
    if (cs.startsWith(QStringLiteral("mono")))
        return QStringLiteral("GREY");
    return QStringLiteral("I420");
}

Frame readY4mFrame(const QString &path, const Y4mHeader &hdr, int index, const QString &matrix,
                   bool fullRange)
{
    Frame f;
    f.width = hdr.width;
    f.height = hdr.height;
    f.fmt = format(y4mFormatKey(hdr));
    f.matrix = matrix;
    f.fullRange = fullRange;
    const int fs = frameSize(f.width, f.height, f.fmt);
    if (fs <= 0)
        return f;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return f;
    if (!file.seek(hdr.dataOffset))
        return f;

    int seen = 0;
    while (!file.atEnd())
    {
        const QByteArray marker = file.readLine(256);
        if (marker.isEmpty())
            break;
        if (marker.startsWith("FRAME"))
        {
            if (seen == index)
            {
                f.data = file.read(fs);
                f.index = index;
                return f;
            }
            ++seen;
            file.seek(file.pos() + fs);
            continue;
        }
        // 非 FRAME 行（部分文件有空行/注释）：跳过
    }
    return f;
}

QVector<QPair<QPair<int, int>, int>> guessSizes(qint64 fileSize, const Format &f, int limit)
{
    static const QVector<QPair<int, int>> common = {
        {320, 240},   {352, 288},   {640, 360},   {640, 480},   {720, 480},   {720, 576},
        {800, 600},   {1024, 576},  {1024, 768},  {1280, 720},  {1280, 800},  {1280, 1024},
        {1440, 1080}, {1600, 900},  {1600, 1200}, {1920, 1080}, {1920, 1200}, {2048, 1080},
        {2560, 1440}, {2560, 1600}, {3840, 2160}, {4096, 2160}, {7680, 4320},
    };

    QVector<QPair<QPair<int, int>, int>> out;
    if (fileSize <= 0)
        return out;
    for (const auto &wh : common)
    {
        const int fs = frameSize(wh.first, wh.second, f);
        if (fs > 0 && fileSize % fs == 0)
        {
            out.append(qMakePair(wh, static_cast<int>(fileSize / fs)));
            if (out.size() >= limit)
                break;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// 编码
// ---------------------------------------------------------------------------

QByteArray encodeRgb888(const uchar *rgb, int width, int height, const QString &fmtKey,
                        const QString &matrix, bool fullRange)
{
    const Format f = format(fmtKey);
    if (!rgb || width <= 0 || height <= 0)
        return QByteArray();
    if (f.layout == Layout::Packed && (width % 2))
        return QByteArray();

    const ColorMatrix m = resolveMatrix(matrix);
    const double kr = m.kr, kb = m.kb, kg = m.kg();
    const double ys = fullRange ? 255.0 : 219.0;
    const double cs = fullRange ? 255.0 : 224.0;
    const int yBase = fullRange ? 0 : 16;

    std::array<int, 256> yR{}, yG{}, yB{}, uR{}, uG{}, uB{}, vR{}, vG{}, vB{};
    const double ku = cs / (2.0 * (1.0 - kb));
    const double kv = cs / (2.0 * (1.0 - kr));
    for (int i = 0; i < 256; ++i)
    {
        const double v = i / 255.0;
        yR[i] = static_cast<int>(std::lround(kr * ys * v)) + yBase;
        yG[i] = static_cast<int>(std::lround(kg * ys * v));
        yB[i] = static_cast<int>(std::lround(kb * ys * v));
        uB[i] = static_cast<int>(std::lround(cs / 2.0 * v)) + 128;
        uR[i] = static_cast<int>(std::lround(-kr * ku * v));
        uG[i] = static_cast<int>(std::lround(-kg * ku * v));
        vR[i] = static_cast<int>(std::lround(cs / 2.0 * v)) + 128;
        vB[i] = static_cast<int>(std::lround(-kb * kv * v));
        vG[i] = static_cast<int>(std::lround(-kg * kv * v));
    }

    const int n = width * height;
    QByteArray yPlane(n, '\0');
    QByteArray uFull(n, '\0');
    QByteArray vFull(n, '\0');
    uchar *yp = reinterpret_cast<uchar *>(yPlane.data());
    uchar *up = reinterpret_cast<uchar *>(uFull.data());
    uchar *vp = reinterpret_cast<uchar *>(vFull.data());

    for (int i = 0; i < n; ++i)
    {
        const int r = rgb[i * 3], g = rgb[i * 3 + 1], b = rgb[i * 3 + 2];
        yp[i] = static_cast<uchar>(clip(yR[r] + yG[g] + yB[b]));
        up[i] = static_cast<uchar>(clip(uR[r] + uG[g] + uB[b]));
        vp[i] = static_cast<uchar>(clip(vR[r] + vG[g] + vB[b]));
    }

    if (f.layout == Layout::Grey)
        return yPlane;

    const int cw = (width + f.sx - 1) / f.sx;
    const int ch = (height + f.sy - 1) / f.sy;

    // 盒式平均下采样
    QByteArray uPlane(cw * ch, '\0');
    QByteArray vPlane(cw * ch, '\0');
    uchar *uc = reinterpret_cast<uchar *>(uPlane.data());
    uchar *vc = reinterpret_cast<uchar *>(vPlane.data());
    const int count = f.sx * f.sy;
    for (int j = 0; j < ch; ++j)
    {
        for (int i = 0; i < cw; ++i)
        {
            int su = 0, sv = 0;
            for (int dy = 0; dy < f.sy; ++dy)
            {
                const int yy = std::min(height - 1, j * f.sy + dy);
                for (int dx = 0; dx < f.sx; ++dx)
                {
                    const int xx = std::min(width - 1, i * f.sx + dx);
                    const int idx = yy * width + xx;
                    su += up[idx];
                    sv += vp[idx];
                }
            }
            uc[j * cw + i] = static_cast<uchar>((su + count / 2) / count);
            vc[j * cw + i] = static_cast<uchar>((sv + count / 2) / count);
        }
    }

    switch (f.layout)
    {
    case Layout::Planar:
    {
        QByteArray out = yPlane;
        if (f.order == Order::YVU)
        {
            out += vPlane;
            out += uPlane;
        }
        else
        {
            out += uPlane;
            out += vPlane;
        }
        return out;
    }
    case Layout::Semi:
    {
        QByteArray out = yPlane;
        QByteArray inter(cw * ch * 2, '\0');
        uchar *p = reinterpret_cast<uchar *>(inter.data());
        for (int k = 0; k < cw * ch; ++k)
        {
            if (f.order == Order::VU)
            {
                p[k * 2] = vc[k];
                p[k * 2 + 1] = uc[k];
            }
            else
            {
                p[k * 2] = uc[k];
                p[k * 2 + 1] = vc[k];
            }
        }
        out += inter;
        return out;
    }
    case Layout::Packed:
    {
        QByteArray out(width * height * 2, '\0');
        uchar *p = reinterpret_cast<uchar *>(out.data());
        for (int j = 0; j < height; ++j)
        {
            for (int i = 0; i < width; i += 2)
            {
                const int k = (j * width + i) * 2;
                const uchar y0 = yp[j * width + i];
                const uchar y1 = yp[j * width + i + 1];
                const uchar uu = uc[j * cw + i / 2];
                const uchar vv = vc[j * cw + i / 2];
                if (f.order == Order::YUYV)
                {
                    p[k] = y0;
                    p[k + 1] = uu;
                    p[k + 2] = y1;
                    p[k + 3] = vv;
                }
                else if (f.order == Order::UYVY)
                {
                    p[k] = uu;
                    p[k + 1] = y0;
                    p[k + 2] = vv;
                    p[k + 3] = y1;
                }
                else
                {
                    p[k] = y0;
                    p[k + 1] = vv;
                    p[k + 2] = y1;
                    p[k + 3] = uu;
                }
            }
        }
        return out;
    }
    case Layout::Grey:
        break;
    }
    return yPlane;
}

// ---------------------------------------------------------------------------
// 裸 RGB / RGBA
// ---------------------------------------------------------------------------

const QVector<RgbFormat> &rgbFormats()
{
    static const QVector<RgbFormat> v = {
        {QStringLiteral("RGB888"), QStringLiteral("RGB  8-8-8（3 字节/像素）"), 3, false, false,
         false},
        {QStringLiteral("BGR888"), QStringLiteral("BGR  8-8-8（3 字节/像素）"), 3, false, true,
         false},
        {QStringLiteral("RGBA8888"), QStringLiteral("RGBA 8-8-8-8（4 字节/像素）"), 4, true, false,
         false},
        {QStringLiteral("BGRA8888"), QStringLiteral("BGRA 8-8-8-8（4 字节/像素）"), 4, true, true,
         false},
        {QStringLiteral("ARGB8888"), QStringLiteral("ARGB 8-8-8-8（alpha 在前）"), 4, true, false,
         true},
        {QStringLiteral("ABGR8888"), QStringLiteral("ABGR 8-8-8-8（alpha 在前）"), 4, true, true,
         true},
        {QStringLiteral("RGB565"), QStringLiteral("RGB  5-6-5（2 字节/像素，低字节在前）"), 2,
         false, false, false},
        {QStringLiteral("BGR565"), QStringLiteral("BGR  5-6-5（2 字节/像素，低字节在前）"), 2,
         false, true, false},
        {QStringLiteral("RGB555"), QStringLiteral("RGB  5-5-5（2 字节/像素，16bit）"), 2, false,
         false, false},
        {QStringLiteral("BGR555"), QStringLiteral("BGR  5-5-5（2 字节/像素，16bit）"), 2, false,
         true, false},
    };
    return v;
}

const RgbFormat &rgbFormat(const QString &key)
{
    QString k = key.trimmed();
    // 允许调用方带 rgb: 前缀（对话框下拉框的数据项就是这样存的）
    if (k.startsWith(QLatin1String("rgb:"), Qt::CaseInsensitive))
        k = k.mid(4);
    // 支持简写：rgba / bgr / 565 之类，宽松匹配，避免静默回退成 RGB888
    static const QHash<QString, QString> alias = {
        {QStringLiteral("rgb"), QStringLiteral("RGB888")},
        {QStringLiteral("bgr"), QStringLiteral("BGR888")},
        {QStringLiteral("rgba"), QStringLiteral("RGBA8888")},
        {QStringLiteral("bgra"), QStringLiteral("BGRA8888")},
        {QStringLiteral("argb"), QStringLiteral("ARGB8888")},
        {QStringLiteral("abgr"), QStringLiteral("ABGR8888")},
        {QStringLiteral("rgb565"), QStringLiteral("RGB565")},
        {QStringLiteral("bgr565"), QStringLiteral("BGR565")},
        {QStringLiteral("rgb555"), QStringLiteral("RGB555")},
        {QStringLiteral("bgr555"), QStringLiteral("BGR555")},
    };
    const QString low = k.toLower();
    if (alias.contains(low))
        k = alias.value(low);

    for (const RgbFormat &f : rgbFormats())
    {
        if (f.key.compare(k, Qt::CaseInsensitive) == 0)
            return f;
    }
    // 再宽松一层：允许 "rgba8888" / "RGBA" 这类前后缀差异
    for (const RgbFormat &f : rgbFormats())
    {
        if (f.key.startsWith(k, Qt::CaseInsensitive) || k.startsWith(f.key, Qt::CaseInsensitive))
            return f;
    }
    return rgbFormats().first();
}

const QStringList &rgbFormatKeys()
{
    static QStringList keys;
    if (keys.isEmpty())
    {
        for (const RgbFormat &f : rgbFormats())
            keys << f.key;
    }
    return keys;
}

namespace
{

// 把格式名解析成 R/G/B/(A) 各通道在字节里的位置，3 字节与 4 字节共用
struct RgbLayout
{
    int ri = 0, gi = 1, bi = 2, ai = -1;
};

RgbLayout layoutOf(const RgbFormat &f)
{
    RgbLayout l;
    const QString k = f.key.toUpper();
    const int scan = qMin(4, k.size());
    for (int i = 0; i < scan; ++i)
    {
        const QChar c = k.at(i);
        if (c == QLatin1Char('R'))
            l.ri = i;
        else if (c == QLatin1Char('G'))
            l.gi = i;
        else if (c == QLatin1Char('B'))
            l.bi = i;
        else if (c == QLatin1Char('A'))
            l.ai = i;
    }
    return l;
}

} // namespace

QImage decodeRgb(const QByteArray &raw, int width, int height, const QString &fmtKey)
{
    if (width <= 0 || height <= 0 || raw.isEmpty())
        return QImage();
    const RgbFormat &f = rgbFormat(fmtKey);
    const qint64 need = qint64(width) * height * f.bytesPerPixel;
    if (raw.size() < need)
        return QImage();

    const uchar *src = reinterpret_cast<const uchar *>(raw.constData());
    // 用 RGB888 输出：Qt 内部按 4 字节对齐，后续直方图/取色路径最快
    QImage img(width, height, QImage::Format_RGB888);
    if (img.isNull())
        return QImage();
    uchar *dst = img.bits();
    const int bpl = img.bytesPerLine();

    if (f.bytesPerPixel == 3)
    {
        for (int y = 0; y < height; ++y)
        {
            const uchar *s = src + qint64(y) * width * 3;
            uchar *d = dst + qint64(y) * bpl;
            if (!f.bgr)
            {
                memcpy(d, s, size_t(width) * 3);
            }
            else
            {
                for (int x = 0; x < width; ++x, s += 3, d += 3)
                {
                    d[0] = s[2];
                    d[1] = s[1];
                    d[2] = s[0];
                }
            }
        }
    }
    else if (f.bytesPerPixel == 4)
    {
        // 通道顺序直接由格式名决定（RGBA / BGRA / ARGB / ABGR），
        // 从 key 里查出每个通道落在第几个字节（见 layoutOf）。
        const RgbLayout l = layoutOf(f);
        const int ri = l.ri, gi = l.gi, bi = l.bi;
        for (int y = 0; y < height; ++y)
        {
            const uchar *s = src + qint64(y) * width * 4;
            uchar *d = dst + qint64(y) * bpl;
            for (int x = 0; x < width; ++x, s += 4, d += 3)
            {
                d[0] = s[ri];
                d[1] = s[gi];
                d[2] = s[bi];
            }
        }
    }
    else if (f.bytesPerPixel == 2)
    {
        const bool is565 = f.key.endsWith(QLatin1String("565"));
        for (int y = 0; y < height; ++y)
        {
            const uchar *s = src + qint64(y) * width * 2;
            uchar *d = dst + qint64(y) * bpl;
            for (int x = 0; x < width; ++x, s += 2, d += 3)
            {
                // 小端：低字节在前
                const quint16 v = quint16(s[0]) | (quint16(s[1]) << 8);
                int r, g, b;
                if (is565)
                {
                    r = (v >> 11) & 0x1F;
                    g = (v >> 5) & 0x3F;
                    b = v & 0x1F;
                    r = r * 255 / 31;
                    g = g * 255 / 63;
                    b = b * 255 / 31;
                }
                else
                {
                    r = (v >> 10) & 0x1F;
                    g = (v >> 5) & 0x1F;
                    b = v & 0x1F;
                    r = r * 255 / 31;
                    g = g * 255 / 31;
                    b = b * 255 / 31;
                }
                if (f.bgr)
                {
                    d[0] = uchar(b);
                    d[1] = uchar(g);
                    d[2] = uchar(r);
                }
                else
                {
                    d[0] = uchar(r);
                    d[1] = uchar(g);
                    d[2] = uchar(b);
                }
            }
        }
    }
    return img;
}

QByteArray encodeRgb(const uchar *rgb, int width, int height, const QString &fmtKey)
{
    if (!rgb || width <= 0 || height <= 0)
        return QByteArray();
    const RgbFormat &f = rgbFormat(fmtKey);
    const int bpp = f.bytesPerPixel;
    const RgbLayout l = layoutOf(f);

    QByteArray out;
    out.resize(width * height * bpp);
    uchar *dst = reinterpret_cast<uchar *>(out.data());
    const bool is565 = f.key.endsWith(QLatin1String("565"));

    for (int i = 0, n = width * height; i < n; ++i)
    {
        const uchar r = rgb[i * 3 + 0];
        const uchar g = rgb[i * 3 + 1];
        const uchar b = rgb[i * 3 + 2];
        uchar *d = dst + qint64(i) * bpp;
        if (bpp == 3)
        {
            d[l.ri] = r;
            d[l.gi] = g;
            d[l.bi] = b;
        }
        else if (bpp == 4)
        {
            d[l.ri] = r;
            d[l.gi] = g;
            d[l.bi] = b;
            if (l.ai >= 0)
                d[l.ai] = 255; // 无源 alpha，按不透明写出
        }
        else
        {
            // 16bit：RGB 与 BGR 的差别只在位域的排列顺序
            const int r5 = r >> 3;
            const int b5 = b >> 3;
            const int gBits = is565 ? (g >> 2) : (g >> 3);
            const int gShift = is565 ? 5 : 5;
            const int hiShift = is565 ? 11 : 10;
            const int hiBits = f.bgr ? b5 : r5; // 高位字段
            const int loBits = f.bgr ? r5 : b5; // 低位字段
            quint16 v = quint16((hiBits << hiShift) | (gBits << gShift) | loBits);
            // 小端：低字节在前（与 decodeRgb 一致）
            d[0] = uchar(v & 0xFF);
            d[1] = uchar(v >> 8);
        }
    }
    return out;
}

} // namespace yuv
