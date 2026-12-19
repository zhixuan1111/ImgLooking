#pragma once

#include <QByteArray>
#include <QImage>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

namespace yuv
{

enum class Layout
{
    Planar,
    Semi,
    Packed,
    Grey
};
enum class Order
{
    YUV,
    YVU,
    UV,
    VU,
    YUYV,
    UYVY,
    YVYU,
    Y
};

struct Format
{
    QString key;
    QString label;
    QString note;
    Layout layout;
    Order order;
    int sx;
    int sy;
};

const QVector<Format> &formats();

// RGB(A) 打包格式：裸像素数据（无文件头），显示器/采集卡/帧缓冲常见
struct RgbFormat
{
    QString key;
    QString label;
    int bytesPerPixel;
    bool alpha;      // 是否含 alpha 分量
    bool bgr;        // 通道顺序是否 BGR
    bool alphaFirst; // ARGB / ABGR（alpha 在最高字节）
};

const QVector<RgbFormat> &rgbFormats();
const RgbFormat &rgbFormat(const QString &key);
const QStringList &rgbFormatKeys();

// 扩展名 → 是否为裸 RGB 像素流（rgb / rgba / bgra / rgb565 …，不含 .raw）
bool isRgbExtension(const QString &ext);
const Format &format(const QString &key);
const QStringList &formatKeys();
int frameSize(int width, int height, const Format &f);

struct ColorMatrix
{
    QString key;
    QString label;
    double kr;
    double kb;
    double kg() const
    {
        return 1.0 - kr - kb;
    }
};

const QVector<ColorMatrix> &matrices();
ColorMatrix resolveMatrix(const QString &key);

QStringList yuvExtensions();
bool isYuvPath(const QString &path);
qint64 fileByteSize(const QString &path);

// 裸 RGB / RAW 像素流也需要宽高；isRgb 区分 YUV 与 RGB 两套参数
struct RawSpec
{
    int width = 0;
    int height = 0;
    QString fmt = QStringLiteral("RGB888");
    bool isRgb = false;
    int frame = 0;
};

struct Frame
{
    QByteArray data;
    int width = 0;
    int height = 0;
    Format fmt;
    QString matrix = QStringLiteral("auto");
    bool fullRange = false;
    int index = 0;

    QImage toImage() const;
};

struct Y4mHeader
{
    int width = 0;
    int height = 0;
    int fpsNum = 25;
    int fpsDen = 1;
    QString colorspace = QStringLiteral("420");
    qint64 dataOffset = 0;
};

bool parseY4mHeader(const QString &path, Y4mHeader *out);
QString y4mFormatKey(const Y4mHeader &hdr);

Frame readFrame(const QString &path, int width, int height, const QString &fmtKey, int index,
                const QString &matrix, bool fullRange);
Frame readY4mFrame(const QString &path, const Y4mHeader &hdr, int index, const QString &matrix,
                   bool fullRange);

// 根据文件大小反推可能的 (宽, 高, 帧数)
QVector<QPair<QPair<int, int>, int>> guessSizes(qint64 fileSize, const Format &f, int limit = 6);

// 裸 RGB/RGBA 数据（无文件头）解码为图像。数据长度不足返回空图。
QImage decodeRgb(const QByteArray &raw, int width, int height, const QString &fmtKey);

// RGB888（紧密排列）编码为裸 RGB 像素流（与 decodeRgb 互逆）
QByteArray encodeRgb(const uchar *rgb, int width, int height, const QString &fmtKey);

// RGB888（紧密排列）编码为指定布局的单帧 YUV
QByteArray encodeRgb888(const uchar *rgb, int width, int height, const QString &fmtKey,
                        const QString &matrix, bool fullRange);

} // namespace yuv
