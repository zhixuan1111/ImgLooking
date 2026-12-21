#include "core/urlshare/util.h"

#include <QBuffer>
#include <QImageReader>
#include <QNetworkInterface>
#include <QRegularExpression>
#include <QStringList>
#include <QUrl>
#include <QUdpSocket>

namespace urlshare
{
namespace
{

bool looksLikeSvg(const QByteArray &data)
{
    QByteArray head = data.left(2048);
    const QByteArray lower = head.toLower();
    if (lower.contains("<svg"))
        return true;
    return false;
}

QString extOfMime(const QString &mime)
{
    const QString m = mime.toLower();
    if (m == QLatin1String("image/png"))
        return QStringLiteral("png");
    if (m == QLatin1String("image/jpeg"))
        return QStringLiteral("jpg");
    if (m == QLatin1String("image/gif"))
        return QStringLiteral("gif");
    if (m == QLatin1String("image/webp"))
        return QStringLiteral("webp");
    if (m == QLatin1String("image/bmp"))
        return QStringLiteral("bmp");
    if (m == QLatin1String("image/tiff"))
        return QStringLiteral("tif");
    if (m == QLatin1String("image/x-icon") || m == QLatin1String("image/vnd.microsoft.icon"))
        return QStringLiteral("ico");
    if (m == QLatin1String("image/svg+xml"))
        return QStringLiteral("svg");
    if (m == QLatin1String("image/heic") || m == QLatin1String("image/heif"))
        return QStringLiteral("heic");
    if (m == QLatin1String("image/avif"))
        return QStringLiteral("avif");
    return QStringLiteral("img");
}

// —— JPEG 段遍历 ——
// 返回 APP1 Exif 的 TIFF 数据起始位置与长度（仅用于检测 / 判断 GPS）
bool findJpegExif(const QByteArray &b, int *tiffOff, int *tiffLen)
{
    if (b.size() < 4 || (quint8)b.at(0) != 0xFF || (quint8)b.at(1) != 0xD8)
        return false;
    int i = 2;
    while (i + 4 <= b.size())
    {
        if ((quint8)b.at(i) != 0xFF)
        {
            ++i;
            continue;
        }
        // 跳过填充的 0xFF
        while (i < b.size() && (quint8)b.at(i) == 0xFF)
            ++i;
        if (i >= b.size())
            return false;
        const int marker = (quint8)b.at(i);
        ++i;
        if (marker == 0xD9 || marker == 0xDA) // EOI / SOS：后面是压缩数据
            return false;
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7))
            continue; // 无长度字段
        if (i + 2 > b.size())
            return false;
        const int segLen = ((quint8)b.at(i) << 8) | (quint8)b.at(i + 1);
        if (segLen < 2 || i + segLen > b.size())
            return false;
        const int payload = i + 2;
        const int payloadLen = segLen - 2;
        if (marker == 0xE1 && payloadLen > 6 && b.mid(payload, 6) == QByteArray("Exif\0\0", 6))
        {
            if (tiffOff)
                *tiffOff = payload + 6;
            if (tiffLen)
                *tiffLen = payloadLen - 6;
            return true;
        }
        i += segLen;
    }
    return false;
}

// TIFF 头 + IFD0 里是否有 GPS IFD 指针（tag 0x8825）或 GPS 相关标签
bool tiffHasGps(const QByteArray &b, int off, int len)
{
    if (off < 0 || len < 8 || off + len > b.size())
        return false;
    const QByteArray t = b.mid(off, len);
    const bool little = t.startsWith("II");
    const bool big = t.startsWith("MM");
    if (!little && !big)
        return false;
    auto u16 = [&](int p) -> int
    {
        const auto *d = reinterpret_cast<const unsigned char *>(t.constData());
        return little ? (d[p] | (d[p + 1] << 8)) : ((d[p] << 8) | d[p + 1]);
    };
    auto u32 = [&](int p) -> quint32
    {
        const auto *d = reinterpret_cast<const unsigned char *>(t.constData());
        if (little)
            return quint32(d[p]) | (quint32(d[p + 1]) << 8) | (quint32(d[p + 2]) << 16) |
                   (quint32(d[p + 3]) << 24);
        return (quint32(d[p]) << 24) | (quint32(d[p + 1]) << 16) | (quint32(d[p + 2]) << 8) |
               quint32(d[p + 3]);
    };
    if (u16(2) != 42)
        return false;
    const quint32 ifd = u32(4);
    if (ifd > quint32(t.size() - 2))
        return false;
    const int n = u16(int(ifd));
    for (int i = 0; i < n; ++i)
    {
        const int e = int(ifd) + 2 + i * 12;
        if (e + 12 > t.size())
            break;
        if (u16(e) == 0x8825)
        {
            // GPS IFD 偏移非 0 才算真的带定位
            const quint32 gpsOff = u32(e + 8);
            return gpsOff != 0;
        }
    }
    return false;
}

bool pngExifChunk(const QByteArray &b, int *dataOff, int *dataLen)
{
    static const char sig[8] = {'\x89', 'P', 'N', 'G', '\r', '\n', '\x1a', '\n'};
    if (b.size() < 8 || memcmp(b.constData(), sig, 8) != 0)
        return false;
    int i = 8;
    while (i + 12 <= b.size())
    {
        auto be32 = [&](int p) -> quint32
        {
            const auto *d = reinterpret_cast<const unsigned char *>(b.constData());
            return (quint32(d[p]) << 24) | (quint32(d[p + 1]) << 16) | (quint32(d[p + 2]) << 8) |
                   quint32(d[p + 3]);
        };
        const quint32 len = be32(i);
        const QByteArray type = b.mid(i + 4, 4);
        if (len > quint32(b.size())) // 防御损坏文件
            return false;
        if (type == "eXIf")
        {
            if (dataOff)
                *dataOff = i + 8;
            if (dataLen)
                *dataLen = int(len);
            return true;
        }
        if (type == "IEND")
            return false;
        i += 12 + int(len);
    }
    return false;
}

} // namespace

UrlCheckResult checkUrlInput(const QString &raw)
{
    UrlCheckResult r;
    QString t = raw.trimmed();
    if (t.isEmpty())
    {
        r.error = QStringLiteral("请粘贴图片 URL");
        return r;
    }

    // 整段是 Markdown 图片 / 链接（![alt](url)、[text](url)）或成对包裹的链接时，抽出 URL。
    // 只认「整段恰好被一种包裹语法包住」的输入，避免把带空格的普通句子误当链接。
    static const QRegularExpression mdRx(
        QStringLiteral("^!?\\[[^\\]]*\\]\\(\\s*(https?://[^\\s\\)]+)\\s*\\)$"),
        QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatch mm = mdRx.match(t);
    if (mm.hasMatch())
    {
        t = mm.captured(1);
        r.extracted = true;
    }
    // 去成对引号 / 尖括号
    t = t.trimmed();
    auto stripPair = [&](QChar a, QChar b)
    {
        if (t.size() >= 2 && t.startsWith(a) && t.endsWith(b))
            t = t.mid(1, t.size() - 2).trimmed();
    };
    stripPair(QLatin1Char('"'), QLatin1Char('"'));
    stripPair(QLatin1Char('\''), QLatin1Char('\''));
    stripPair(QChar(0x2018), QChar(0x2019));
    stripPair(QChar(0x201C), QChar(0x201D));
    stripPair(QChar(0x300C), QChar(0x300D));
    stripPair(QLatin1Char('<'), QLatin1Char('>'));

    if (t.contains(QLatin1Char(' ')) || t.contains(QLatin1Char('\t')) ||
        t.contains(QLatin1Char('\n')))
    {
        r.error = QStringLiteral("链接格式不正确，请检查是否复制完整");
        return r;
    }

    const int colon = t.indexOf(QLatin1String("://"));
    if (colon <= 0 || t.contains(QLatin1Char(' ')))
    {
        // 可能带了别的协议（file: / ftp: / data: …）或根本不是链接
        static const QRegularExpression schemeRx(QStringLiteral("^[A-Za-z][A-Za-z0-9+.-]*:"));
        if (schemeRx.match(t).hasMatch())
            r.error = QStringLiteral("仅支持 http / https 链接");
        else
            r.error = QStringLiteral("链接格式不正确，请检查是否复制完整");
        return r;
    }
    const QString scheme = t.left(colon).toLower();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
    {
        r.error = QStringLiteral("仅支持 http / https 链接");
        return r;
    }

    QUrl url(t, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || url.host().contains(QLatin1Char(' ')))
    {
        r.error = QStringLiteral("链接格式不正确，请检查是否复制完整");
        return r;
    }
    // 规整 scheme / host 小写，保留路径与查询
    r.ok = true;
    r.normalized = url.toString(QUrl::FullyEncoded);
    return r;
}

QString sniffMime(const QByteArray &data, const QString &fallbackContentType)
{
    if (data.isEmpty())
        return QString();
    const auto *d = reinterpret_cast<const unsigned char *>(data.constData());
    const int n = data.size();
    if (n >= 8 && d[0] == 0x89 && d[1] == 0x50 && d[2] == 0x4E && d[3] == 0x47 && d[4] == 0x0D &&
        d[5] == 0x0A && d[6] == 0x1A && d[7] == 0x0A)
        return QStringLiteral("image/png");
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF)
        return QStringLiteral("image/jpeg");
    if (n >= 6 && data.startsWith("GIF87a"))
        return QStringLiteral("image/gif");
    if (n >= 6 && data.startsWith("GIF89a"))
        return QStringLiteral("image/gif");
    if (n >= 12 && data.startsWith("RIFF") && data.mid(8, 4) == "WEBP")
        return QStringLiteral("image/webp");
    if (n >= 2 && data.startsWith("BM"))
        return QStringLiteral("image/bmp");
    if (n >= 4 && (data.startsWith("II*\0") || data.startsWith("MM\0*")))
        return QStringLiteral("image/tiff");
    if (n >= 4 && d[0] == 0x00 && d[1] == 0x00 && d[2] == 0x01 && d[3] == 0x00)
        return QStringLiteral("image/x-icon");
    if (n >= 12 && data.mid(4, 4) == "ftyp")
    {
        const QByteArray brand = data.mid(8, 4).toLower();
        if (brand == "avif" || brand == "avis")
            return QStringLiteral("image/avif");
        if (brand == "heic" || brand == "heix" || brand == "hevc" || brand == "mif1")
            return QStringLiteral("image/heic");
    }
    if (looksLikeSvg(data))
        return QStringLiteral("image/svg+xml");

    // 魔数没认出来：交给 Qt 的图片嗅探（QImageReader 支持的一些冷门格式）
    QBuffer buf;
    buf.setData(data);
    if (buf.open(QIODevice::ReadOnly))
    {
        const QByteArray fmt = QImageReader::imageFormat(&buf).toLower();
        if (fmt == "png")
            return QStringLiteral("image/png");
        if (fmt == "jpeg" || fmt == "jpg")
            return QStringLiteral("image/jpeg");
        if (fmt == "gif")
            return QStringLiteral("image/gif");
        if (fmt == "webp")
            return QStringLiteral("image/webp");
        if (fmt == "bmp")
            return QStringLiteral("image/bmp");
        if (fmt == "tiff")
            return QStringLiteral("image/tiff");
        if (fmt == "ico")
            return QStringLiteral("image/x-icon");
        if (fmt == "svg")
            return QStringLiteral("image/svg+xml");
    }

    // 最后才看服务器给的 Content-Type，但只认 image/*（不把网页当图片）
    const QString fb = fallbackContentType.section(QLatin1Char(';'), 0, 0).trimmed().toLower();
    if (fb.startsWith(QLatin1String("image/")))
        return fb;
    return QString();
}

QString extensionForMime(const QString &mime)
{
    return extOfMime(mime);
}

bool hasMetadata(const QByteArray &bytes)
{
    if (findJpegExif(bytes, nullptr, nullptr))
        return true;
    if (pngExifChunk(bytes, nullptr, nullptr))
        return true;
    return false;
}

bool hasGps(const QByteArray &bytes)
{
    int off = 0, len = 0;
    if (findJpegExif(bytes, &off, &len))
        return tiffHasGps(bytes, off, len);
    if (pngExifChunk(bytes, &off, &len))
        return tiffHasGps(bytes, off, len);
    return false;
}

QByteArray stripMetadata(const QByteArray &bytes)
{
    // —— JPEG：删掉 APP1 Exif 段，其余原样保留 ——
    if (bytes.size() >= 4 && (quint8)bytes.at(0) == 0xFF && (quint8)bytes.at(1) == 0xD8)
    {
        QByteArray out;
        out.reserve(bytes.size());
        out.append(char(0xFF));
        out.append(char(0xD8));
        int i = 2;
        while (i + 4 <= bytes.size())
        {
            if ((quint8)bytes.at(i) != 0xFF)
            {
                // 结构异常：放弃剥离，原样返回，绝不冒险改坏图片
                return bytes;
            }
            int markerStart = i;
            while (i < bytes.size() && (quint8)bytes.at(i) == 0xFF)
                ++i;
            if (i >= bytes.size())
                return bytes;
            const int marker = (quint8)bytes.at(i);
            ++i;
            if (marker == 0xD9)
            { // EOI
                out.append(bytes.mid(markerStart));
                return out;
            }
            if (marker == 0xDA)
            { // SOS：剩余全部是压缩数据
                out.append(bytes.mid(markerStart));
                return out;
            }
            if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7))
            {
                out.append(char(0xFF));
                out.append(char(marker));
                continue;
            }
            if (i + 2 > bytes.size())
                return bytes;
            const int segLen = ((quint8)bytes.at(i) << 8) | (quint8)bytes.at(i + 1);
            if (segLen < 2 || i + segLen > bytes.size())
                return bytes;
            const int payload = i + 2;
            const bool isExif = marker == 0xE1 && segLen - 2 > 6 &&
                                bytes.mid(payload, 6) == QByteArray("Exif\0\0", 6);
            if (!isExif)
                out.append(bytes.mid(markerStart, (i + segLen) - markerStart));
            i += segLen;
        }
        return out;
    }

    // —— PNG：删掉 eXIf 块 ——
    static const char sig[8] = {'\x89', 'P', 'N', 'G', '\r', '\n', '\x1a', '\n'};
    if (bytes.size() >= 8 && memcmp(bytes.constData(), sig, 8) == 0)
    {
        QByteArray out;
        out.reserve(bytes.size());
        out.append(bytes.left(8));
        int i = 8;
        while (i + 12 <= bytes.size())
        {
            const auto *d = reinterpret_cast<const unsigned char *>(bytes.constData());
            const quint32 len = (quint32(d[i]) << 24) | (quint32(d[i + 1]) << 16) |
                                (quint32(d[i + 2]) << 8) | quint32(d[i + 3]);
            if (len > quint32(bytes.size()) || i + 12 + qint64(len) > bytes.size())
                return bytes;
            const QByteArray type = bytes.mid(i + 4, 4);
            const int total = 12 + int(len);
            if (type != "eXIf")
                out.append(bytes.mid(i, total));
            i += total;
            if (type == "IEND")
                break;
        }
        return out;
    }

    return bytes;
}

QString localIPv4()
{
    QString probed;
    {
        QUdpSocket probe;
        probe.connectToHost(QHostAddress(QStringLiteral("8.8.8.8")), 53);
        if (probe.state() == QAbstractSocket::ConnectedState)
        {
            const QHostAddress la = probe.localAddress();
            if (la.protocol() == QAbstractSocket::IPv4Protocol && !la.isNull() && !la.isLoopback())
                probed = la.toString();
        }
    }
    const auto isPrivate = [](const QString &ip)
    {
        const quint32 v = QHostAddress(ip).toIPv4Address();
        const int a = int((v >> 24) & 0xff);
        const int b = int((v >> 16) & 0xff);
        return a == 10 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168);
    };
    // 默认路由可能是 VPN/TUN 虚拟网卡（如 FlClash 的 28.0.0.1），生成的链接局域网不可达。
    // 只接受探测到的私有地址，且优先从网卡列表里挑「非虚拟网卡」的私有地址，
    // 避开 VMware VMnet / TAP / TUN / WSL 这类宿主自己访问不到的接口。
    const auto ifaces = QNetworkInterface::allInterfaces();
    static const QStringList kVirtualHints = {
        QStringLiteral("vmware"),    QStringLiteral("vmnet"),     QStringLiteral("virtualbox"),
        QStringLiteral("tunnel"),    QStringLiteral("tap"),       QStringLiteral("tun"),
        QStringLiteral("vpn"),       QStringLiteral("wsl"),       QStringLiteral("hyper-v"),
        QStringLiteral("vethernet"), QStringLiteral("bluetooth"), QStringLiteral("clash")};
    for (const QNetworkInterface &ni : ifaces)
    {
        if (!(ni.flags() & QNetworkInterface::IsUp) || ni.flags() & QNetworkInterface::IsLoopBack)
            continue;
        const QString iname = ni.humanReadableName().toLower();
        const QString idesc = ni.name().toLower();
        bool virtualNic = false;
        for (const QString &hint : kVirtualHints)
        {
            if (iname.contains(hint) || idesc.contains(hint))
            {
                virtualNic = true;
                break;
            }
        }
        if (virtualNic)
            continue;
        for (const QNetworkAddressEntry &e : ni.addressEntries())
        {
            const QHostAddress ip = e.ip();
            if (ip.protocol() != QAbstractSocket::IPv4Protocol || ip.isLoopback())
                continue;
            const QString s = ip.toString();
            if (isPrivate(s))
                return s;
        }
    }
    if (!probed.isEmpty() && isPrivate(probed))
        return probed;
    return probed.isEmpty() ? QStringLiteral("127.0.0.1") : probed;
}

QString humanBytes(qint64 bytes)
{
    if (bytes < 0)
        bytes = 0;
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    if (bytes < 1024LL * 1024 * 1024)
        return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
    return QStringLiteral("%1 GB").arg(bytes / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
}

QString remainingText(qint64 msRemaining)
{
    if (msRemaining <= 0)
        return QStringLiteral("已过期");
    const qint64 sec = msRemaining / 1000;
    if (sec < 60)
        return QStringLiteral("不到 1 分钟");
    const qint64 min = sec / 60;
    if (min < 60)
        return QStringLiteral("%1 分钟").arg(min);
    const qint64 hour = min / 60;
    if (hour < 24)
    {
        const qint64 remMin = min % 60;
        return remMin > 0 ? QStringLiteral("%1 小时 %2 分钟").arg(hour).arg(remMin)
                          : QStringLiteral("%1 小时").arg(hour);
    }
    const qint64 day = hour / 24;
    const qint64 remHour = hour % 24;
    return remHour > 0 ? QStringLiteral("%1 天 %2 小时").arg(day).arg(remHour)
                       : QStringLiteral("%1 天").arg(day);
}

QString fileNameFromResponse(const QString &url, const QString &contentDisposition)
{
    QString name;
    // Content-Disposition: attachment; filename*=UTF-8''xxx 或 filename="xxx"
    const QString cd = contentDisposition;
    if (!cd.isEmpty())
    {
        QRegularExpression rx(QStringLiteral("filename\\*\\s*=\\s*(?:UTF-8|utf-8)''([^;]+)"));
        auto m = rx.match(cd);
        if (m.hasMatch())
        {
            name = QUrl::fromPercentEncoding(m.captured(1).trimmed().toUtf8());
        }
        else
        {
            QRegularExpression rx2(QStringLiteral("filename\\s*=\\s*\"?([^\";]+)\"?"));
            m = rx2.match(cd);
            if (m.hasMatch())
                name = m.captured(1).trimmed();
        }
    }
    if (name.isEmpty())
    {
        const QUrl u(url);
        name = QUrl::fromPercentEncoding(u.fileName(QUrl::FullyEncoded).toUtf8());
    }
    // 去掉路径分隔符与控制字符
    name.replace(QLatin1Char('/'), QLatin1Char('_'));
    name.replace(QLatin1Char('\\'), QLatin1Char('_'));
    name = name.trimmed();
    if (name.isEmpty())
        name = QStringLiteral("链接图片");
    if (name.size() > 80)
        name = name.left(80);
    return name;
}

QString htmlEscape(const QString &s)
{
    QString r = s;
    r.replace(QLatin1Char('&'), QLatin1String("&amp;"));
    r.replace(QLatin1Char('<'), QLatin1String("&lt;"));
    r.replace(QLatin1Char('>'), QLatin1String("&gt;"));
    r.replace(QLatin1Char('"'), QLatin1String("&quot;"));
    return r;
}

} // namespace urlshare
