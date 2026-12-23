#pragma once

#include <QImage>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>

#include "exif.h"
#include "yuv.h"

struct YuvSpec
{
    int width = 0;
    int height = 0;
    QString fmt = QStringLiteral("I420");
    QString matrix = QStringLiteral("auto");
    bool fullRange = false;
    int frame = 0;
    // true 时 fmt 取 RGB 格式键（RGB888 / RGBA8888 / RGB565 …），走裸像素解码
    bool isRgb = false;
};

struct LoadedImage
{
    bool ok = false;
    QString error;
    QString path;
    QImage image;
    QImage thumbnail; // 208px 左右的小图，给胶片条直接用（在后台线程算好）
    QString formatName;
    int width = 0;
    int height = 0;
    int frameCount = 1;
    bool animated = false;
    bool isYuv = false;
    YuvSpec spec;
    QVector<int> histogram; // 4 × 256：R/G/B/亮度
    QVector<ExifGroup> exif;
    qint64 fileSize = 0;
    int bitDepth = 8;
    bool hasAlpha = false;
    QString colorSpace;
};

LoadedImage loadImage(const QString &path, const YuvSpec *spec = nullptr,
                      bool withHistogram = false);
QImage readThumbnail(const QString &path, int size, const YuvSpec *spec = nullptr);
QStringList listImages(const QString &dir);
// 递归列出 dir 及其子目录里的图片；maxFiles <= 0 表示不设上限。
// outDirCount 输出含有图片的目录数（含根目录），outTruncated 输出是否因上限截断。
QStringList listImagesRecursive(const QString &dir, int maxFiles = 5000, int *outDirCount = nullptr,
                                bool *outTruncated = nullptr);
QStringList imageExtensions();
QVector<int> computeHistogram(const QImage &image);
// 快速生成缩略图：先整数倍快速缩小再做一次平滑，避免大图直接平滑缩放的开销
QImage makeThumb(const QImage &image, const QSize &box);

// SVG 是矢量：先栅格化到合适分辨率再交给后面的通用流程。
// target 为空时按「小图放大到 1024、中等图到 2048、大图保持原尺寸」自动选。
bool isSvgPath(const QString &path);
QImage renderSvg(const QString &path, const QSize &target = QSize(), QString *error = nullptr);

Q_DECLARE_METATYPE(LoadedImage)
