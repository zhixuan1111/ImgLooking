#include "core/lanshare/protocol.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QTcpSocket>

namespace lanshare
{

void tuneTcpSocket(QTcpSocket *sock)
{
    if (!sock)
        return;
    // TCP_NODELAY：hello / accept / file / ack / done 都是几十字节的小帧，
    // 开启 Nagle 时容易与 Windows 延迟 ACK 叠加出 40ms 一跳的停顿
    sock->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    // 1 MB 接收缓冲：Windows Qt 默认仅 64 KB，Wi-Fi 高延迟链路上会让 9 MB 照片批传
    // 反复等待窗口确认（SO_SNDBUF 在 Windows Qt5 上被固定为 64 KB，设置会被忽略）
    sock->setSocketOption(QAbstractSocket::SendBufferSizeSocketOption, 1024 * 1024);
    sock->setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, 1024 * 1024);
}

QByteArray encodeFrame(const QJsonObject &obj)
{
    const QByteArray body = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    QByteArray out;
    quint32 len = quint32(body.size());
    char head[4] = {char((len >> 24) & 0xFF), char((len >> 16) & 0xFF), char((len >> 8) & 0xFF),
                    char(len & 0xFF)};
    out.append(head, 4);
    out.append(body);
    return out;
}

bool decodeFrame(QByteArray &buf, QJsonObject *out)
{
    if (buf.size() < 4)
        return false;
    const uchar *p = reinterpret_cast<const uchar *>(buf.constData());
    const quint32 len =
        (quint32(p[0]) << 24) | (quint32(p[1]) << 16) | (quint32(p[2]) << 8) | quint32(p[3]);
    if (len == 0 || len > quint32(kMaxFrame))
    {
        buf.clear(); // 协议错误：调用方应断开
        if (out)
            *out = QJsonObject();
        return true;
    }
    if (quint32(buf.size() - 4) < len)
        return false; // 还没收齐，继续等
    if (out)
        *out = QJsonDocument::fromJson(buf.mid(4, int(len))).object();
    buf.remove(0, 4 + int(len));
    return true;
}

QString sanitizeFileName(const QString &raw)
{
    // 只取最后一段：把 / 和 \ 都当分隔符，丢弃任何路径成分
    QString base = raw;
    base.replace(QLatin1Char('\\'), QLatin1Char('/'));
    base = QFileInfo(base).fileName();

    static const QString bad = QStringLiteral("\\/:<>\"|?*");
    QString out;
    out.reserve(base.size());
    for (const QChar c : base)
    {
        if (bad.contains(c) || c.unicode() < 32 || c.unicode() == 127)
            out += QLatin1Char('_');
        else
            out += c;
    }
    out = out.trimmed();
    while (out.startsWith(QLatin1Char('.'))) // 首尾的点不能要（隐藏文件 / 尾点非法）
        out.remove(0, 1);
    while (out.endsWith(QLatin1Char('.')))
        out.chop(1);
    if (out.isEmpty())
        out = QStringLiteral("未命名");

    // Windows 保留名（CON、PRN、AUX、NUL、COM1-9、LPT1-9，含带扩展名的形式）
    const QString stem = out.section(QLatin1Char('.'), 0, 0).toUpper();
    static const QStringList reserved = {
        QStringLiteral("CON"),  QStringLiteral("PRN"),  QStringLiteral("AUX"),
        QStringLiteral("NUL"),  QStringLiteral("COM1"), QStringLiteral("COM2"),
        QStringLiteral("COM3"), QStringLiteral("COM4"), QStringLiteral("COM5"),
        QStringLiteral("COM6"), QStringLiteral("COM7"), QStringLiteral("COM8"),
        QStringLiteral("COM9"), QStringLiteral("LPT1"), QStringLiteral("LPT2"),
        QStringLiteral("LPT3"), QStringLiteral("LPT4"), QStringLiteral("LPT5"),
        QStringLiteral("LPT6"), QStringLiteral("LPT7"), QStringLiteral("LPT8"),
        QStringLiteral("LPT9")};
    if (reserved.contains(stem))
        out = QStringLiteral("文件_") + out;

    // 截断到 120 字符，保留扩展名
    if (out.size() > 120)
    {
        const int dot = out.lastIndexOf(QLatin1Char('.'));
        const int extLen = (dot > 0) ? out.size() - dot : 0;
        out = out.left(120 - extLen) + (extLen ? out.right(extLen) : QString());
    }
    return out;
}

QString conflictFreePath(const QString &dir, const QString &name)
{
    QString path = dir + QLatin1Char('/') + name;
    if (!QFileInfo::exists(path))
        return path;
    const QString stem = name.section(QLatin1Char('.'), 0, -2);
    const QString ext = name.section(QLatin1Char('.'), -1);
    const QString base = ext.isEmpty() || stem.isEmpty() ? name : stem;
    const QString suffix = (ext.isEmpty() || stem.isEmpty()) ? QString() : QLatin1Char('.') + ext;
    for (int i = 1; i < 10000; ++i)
    {
        path = dir + QLatin1Char('/') + base + QStringLiteral(" (%1)").arg(i) + suffix;
        if (!QFileInfo::exists(path))
            return path;
    }
    return dir + QLatin1Char('/') + base + QStringLiteral("_重复") + suffix;
}

bool parseFileList(const QJsonObject &hello, QVector<IncomingFile> *out)
{
    if (!out)
        return false;
    out->clear();
    const QJsonArray arr = hello.value(QStringLiteral("files")).toArray();
    if (arr.isEmpty() || arr.size() > kMaxFiles)
        return false;
    qint64 total = 0;
    for (const QJsonValue &v : arr)
    {
        const QJsonObject o = v.toObject();
        const QString name = o.value(QStringLiteral("name")).toString();
        const qint64 size = qint64(o.value(QStringLiteral("size")).toDouble());
        if (name.isEmpty() || size <= 0 || size > kMaxFileSize)
            return false;
        IncomingFile f;
        f.name = name;
        f.size = size;
        out->append(f);
        total += size;
    }
    return true;
}

} // namespace lanshare
