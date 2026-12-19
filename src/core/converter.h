#pragma once

#include <QMap>
#include <QString>

#include "imaging.h"

struct FormatInfo
{
    QString ext;
    QString label;
    bool quality = false;
};

struct ConvertOptions
{
    QString targetFormat = QStringLiteral("png");
    int quality = 92;
    int scalePercent = 100;
    QString outDir;
    QString nameSuffix;
    bool overwrite = false;

    QString yuvFormat = QStringLiteral("I420");
    QString yuvMatrix = QStringLiteral("bt709");
    bool yuvFullRange = false;

    bool hasSrcSpec = false;
    YuvSpec srcSpec;

    QString outputPath(const QString &src) const;
};

QMap<QString, FormatInfo> exportFormats();
QString convertOne(const QString &src, const ConvertOptions &opts, QString *error);
QStringList yuvExportFormats();

// 位图 → SVG：Qt 只能把位图当作内嵌 PNG 写进 SVG 容器（合法 SVG，
// 但不是矢量描摹）。真正的矢量化需要 potrace 之类的描摹库。
bool writeSvg(const QImage &image, const QString &path, QString *error = nullptr);
