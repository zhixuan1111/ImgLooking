#pragma once

#include <QByteArray>
#include <QString>

// 图片 URL 功能的纯工具函数：输入校验、图片类型识别、元数据剥离、
// 人类可读的时长/大小文本。全部不依赖界面，便于单测。
namespace urlshare
{

struct UrlCheckResult
{
    bool ok = false;
    QString normalized;     // 可请求的地址（规整后）
    QString error;          // 不合法时给用户看的说明
    bool extracted = false; // 是否从粘贴的整段文字（如 Markdown）里抽出的链接
};

// 规整并校验用户粘贴的输入：
// - 去首尾空白、成对引号 / 尖括号
// - 若整段文字里恰好只有一个 http(s) 链接（如 ![](url)），抽出它
// - 只接受 http / https；给出「仅支持 http / https 链接」「链接格式不正确…」
UrlCheckResult checkUrlInput(const QString &raw);

// 按内容魔数识别图片 MIME（png/jpeg/gif/webp/bmp/tiff/ico/svg/heic/avif），
// 识别不出再退回 fallbackContentType（仅接受 image/*），仍不行返回空
QString sniffMime(const QByteArray &data, const QString &fallbackContentType = QString());

// MIME → 保存临时文件用扩展名（不带点）；未知返回 "img"
QString extensionForMime(const QString &mime);

// —— 元数据（目前覆盖 JPEG 的 APP1 Exif 与 PNG 的 eXIf 块）——
bool hasMetadata(const QByteArray &bytes);
bool hasGps(const QByteArray &bytes);
// 无损剥离：JPEG 删掉整段 APP1 Exif，PNG 删掉 eXIf 块；其它格式原样返回
QByteArray stripMetadata(const QByteArray &bytes);

// 本机可供局域网访问的 IPv4（默认路由出口；没有则退回第一个非回环地址）
QString localIPv4();

QString humanBytes(qint64 bytes);
// 剩余时间文案：「23 小时」「22 分钟」「不到 1 分钟」；<=0 返回「已过期」
QString remainingText(qint64 msRemaining);
// 从 URL / Content-Disposition 里取一个可展示的文件名（已解码、去路径）
QString fileNameFromResponse(const QString &url, const QString &contentDisposition);

QString htmlEscape(const QString &s);

} // namespace urlshare
