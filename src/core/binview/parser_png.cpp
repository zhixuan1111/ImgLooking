#include "parsers.h"

#include <QDate>

namespace binview
{

namespace
{

quint32 be32(const uchar *p)
{
    return (quint32(p[0]) << 24) | (quint32(p[1]) << 16) | (quint32(p[2]) << 8) | quint32(p[3]);
}

QString chunkName(const QByteArray &t)
{
    QString s;
    for (char c : t)
        s += QChar(uchar(c));
    return s;
}

QString colorTypeText(int t)
{
    switch (t)
    {
    case 0:
        return QStringLiteral("灰度");
    case 2:
        return QStringLiteral("RGB");
    case 3:
        return QStringLiteral("索引");
    case 4:
        return QStringLiteral("灰度+Alpha");
    case 6:
        return QStringLiteral("RGBA");
    default:
        return QStringLiteral("?");
    }
}

// 上限：字段树最多记录这么多 chunk，超出照常校验但聚合显示
constexpr int kMaxChunkNodes = 5000;

} // namespace

bool parsePng(Reader &r, const Params &, Result *out)
{
    const qint64 size = r.size();
    out->root.name = QStringLiteral("PNG 文件");
    out->root.offset = 0;
    out->root.size = size;

    const QByteArray sig = r.read(0, 8);
    if (sig != QByteArray("\x89PNG\r\n\x1a\x0a", 8))
    {
        out->diagnostics.append({0, 8, QStringLiteral("89 50 4E 47 0D 0A 1A 0A"),
                                 hexPreview(sig, 8), QStringLiteral("PNG 签名不匹配"), true});
        return false;
    }
    out->root.children.append(
        {QStringLiteral("签名"), 0, 8, QStringLiteral("89 50 4E 47 0D 0A 1A 0A"), Class::Struct});

    bool sawIHDR = false;
    bool sawIEND = false;
    bool aggregated = false; // 超展示上限后只加一个聚合节点
    int idatCount = 0;
    qint64 off = 8;
    int nodes = 0;

    while (off + 8 <= size)
    {
        const QByteArray hdr = r.read(off, 8);
        if (hdr.size() < 8)
            break;
        const quint32 len = be32((const uchar *)hdr.constData());
        const QByteArray type = hdr.mid(4, 4);
        const qint64 dataOff = off + 8;
        const qint64 total = 8 + qint64(len) + 4; // 头 + 数据 + CRC

        // 块越界：致命
        if (dataOff + qint64(len) + 4 > size)
        {
            const qint64 avail = size - dataOff;
            Field f;
            f.name = QStringLiteral("块 %1（截断）").arg(chunkName(type));
            f.offset = off;
            f.size = qMax<qint64>(0, size - off);
            f.cls = Class::Anomaly;
            out->root.children.append(f);
            out->diagnostics.append({off, f.size, QStringLiteral("数据 %1 B + CRC 4 B").arg(len),
                                     QStringLiteral("仅剩 %1 B").arg(qMax<qint64>(0, avail)),
                                     QStringLiteral("块声明长度越界，文件很可能在传输中截断"),
                                     true});
            sawIEND = false;
            off = size;
            break;
        }

        // CRC 流式校验（不整块读内存）
        quint32 crc = crc32Update(0, (const uchar *)type.constData(), 4);
        qint64 done = 0;
        while (done < qint64(len))
        {
            const QByteArray piece = r.read(dataOff + done, qMin<qint64>(1 << 20, len - done));
            if (piece.isEmpty())
                break;
            crc = crc32Update(crc, (const uchar *)piece.constData(), piece.size());
            done += piece.size();
        }
        const QByteArray crcBytes = r.read(dataOff + len, 4);
        quint32 stored = 0;
        if (crcBytes.size() == 4)
            stored = be32((const uchar *)crcBytes.constData());
        const bool crcOk = crcBytes.size() == 4 && crc == stored;

        if (nodes < kMaxChunkNodes)
        {
            Field f;
            f.name = chunkName(type);
            f.offset = off;
            f.size = total;
            f.cls = Class::Struct;
            const bool payload = type == "IDAT";
            f.cls = payload ? Class::Payload : Class::Struct;
            if (!crcOk)
                f.cls = Class::Anomaly;
            if (type == "IHDR" && len >= 13)
            {
                sawIHDR = true;
                const QByteArray d = r.read(dataOff, 13);
                const int w = int(be32((const uchar *)d.constData()));
                const int h = int(be32((const uchar *)d.constData() + 4));
                const int depth = d.at(8);
                const int ctype = d.at(9);
                f.value = QStringLiteral("%1x%2 · 位深 %3 · %4")
                              .arg(w)
                              .arg(h)
                              .arg(depth)
                              .arg(colorTypeText(ctype));
                // IHDR 13 字节细拆
                Field hdrF{QStringLiteral("IHDR 内容"), dataOff, 13, f.value, Class::Struct};
                f.children.append(hdrF);
            }
            else if (type == "IDAT")
            {
                ++idatCount;
                f.value = QStringLiteral("%1 B").arg(len);
            }
            else if (type == "IEND")
            {
                sawIEND = true;
            }
            else if (len > 0 && len <= 256)
            {
                const QByteArray d = r.read(dataOff, int(len));
                f.value = hexPreview(d, 12);
            }
            else
            {
                f.value = QStringLiteral("%1 B").arg(len);
            }
            if (payload && idatCount > 1)
                f.name = QStringLiteral("IDAT #%1").arg(idatCount);
            if (!crcOk)
                f.value += QStringLiteral(" · CRC 错误");
            out->root.children.append(f);
            ++nodes;
        }
        else if (!aggregated)
        {
            // 超过树上限后仍要把关键结论记进来（只记一次）
            aggregated = true;
            Field f;
            f.name = QStringLiteral("…（后续块聚合）");
            f.offset = off;
            f.size = size - off;
            f.value = QStringLiteral("超过 %1 个块的展示上限，后续块已继续校验但不再逐个列出")
                          .arg(kMaxChunkNodes);
            out->root.children.append(f);
            ++nodes;
        }

        if (!crcOk)
        {
            out->diagnostics.append(
                {off, total, QStringLiteral("CRC %1").arg(stored, 8, 16, QLatin1Char('0')),
                 QStringLiteral("CRC %1").arg(crc, 8, 16, QLatin1Char('0')),
                 QStringLiteral("块 %1 CRC 校验失败，数据损坏").arg(chunkName(type)),
                 type == "IHDR"});
        }

        off += total;
    }

    if (!sawIHDR)
        out->diagnostics.append({8, 21, QStringLiteral("IHDR 块"), QStringLiteral("缺失"),
                                 QStringLiteral("PNG 首块必须是 IHDR（宽高等关键信息）"), true});
    if (!sawIEND)
        out->diagnostics.append({size - 1, 1, QStringLiteral("IEND 块"), QStringLiteral("缺失"),
                                 QStringLiteral("文件结尾没有 IEND，很可能被截断"), true});
    // 不再追加「IDAT 汇总」节点：它的 offset 只能填 0，会被当成一段从文件头
    // 开始的载荷，整段高亮成绿色。块数/字节数在状态栏与各 IDAT 节点里都有
    return true;
}

} // namespace binview
