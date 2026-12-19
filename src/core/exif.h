#pragma once

#include <QString>
#include <QVector>

struct ExifEntry
{
    QString name;
    QString value;
};

struct ExifGroup
{
    QString name;
    QVector<ExifEntry> entries;
};

// 支持 JPEG(APP1) 与 PNG(eXIf)；没有 EXIF 返回空
QVector<ExifGroup> readExif(const QString &path);
