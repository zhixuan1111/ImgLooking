#pragma once

#include <QImage>
#include <QString>

// Windows WIC 通道：HEIF / HEIC 的显示（解码走系统「HEIF 图像扩展」）
// 与导出（仅当系统提供 HEIF 编码器时可用）。非 Windows 平台为空实现。
namespace wic {

// 尝试用 WIC 解码任意 WIC 支持的文件（当前用于 HEIF / HEIC / HIF）
QImage load(const QString &path, QString *error = nullptr);

// 系统是否提供 HEIF 编码器（决定导出列表里是否出现 HEIF）
bool canEncodeHeif();

// 以默认质量写出 HEIF
bool saveHeif(const QImage &image, const QString &path, QString *error = nullptr);

} // namespace wic
