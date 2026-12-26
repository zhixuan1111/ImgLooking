#pragma once

#include <QByteArray>
#include <QImage>
#include <QVector>

// ---------------------------------------------------------------------------
// 无第三方依赖的 QR Code Model 2 编码器（ISO/IEC 18004，Byte 模式，纠错 M）。
// 支持版本 1-6，单条容量 14-106 字节，足以编码局域网上传网址。
// 矩阵含 4 模块静区；true 表示黑色模块。
// ---------------------------------------------------------------------------
namespace qrcode
{

// 编码失败（超出容量或空输入）返回空矩阵
QVector<QVector<bool>> encode(const QByteArray &text);

// 把矩阵按最近邻缩放到 size × size 的白底黑块图片
QImage toImage(const QVector<QVector<bool>> &matrix, int size = 168);

// 一步生成二维码图片
QImage makeImage(const QByteArray &text, int size = 168);

} // namespace qrcode
