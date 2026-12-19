#include "parsers.h"

namespace binview
{

namespace
{

quint16 be16(const uchar *p)
{
    return quint16(p[0] << 8) | quint16(p[1]);
}

// 独立标记（无长度字段）
bool standaloneMarker(int m)
{
    return m == 0x01 || (m >= 0xD0 && m <= 0xD7); // TEM / RSTn
}

QString markerName(int m)
{
    switch (m)
    {
    case 0xC0:
    case 0xC1:
    case 0xC2:
    case 0xC3:
    case 0xC5:
    case 0xC6:
    case 0xC7:
    case 0xC9:
    case 0xCA:
    case 0xCB:
    case 0xCD:
    case 0xCE:
    case 0xCF:
        return QStringLiteral("SOF%1（帧头）").arg(m == 0xC0 ? 0 : m - 0xC0);
    case 0xC4:
        return QStringLiteral("DHT（哈夫曼表）");
    case 0xC8:
        return QStringLiteral("JPG");
    case 0xCC:
        return QStringLiteral("DAC");
    case 0xD8:
        return QStringLiteral("SOI（开始）");
    case 0xD9:
        return QStringLiteral("EOI（结束）");
    case 0xDA:
        return QStringLiteral("SOS（扫描开始）");
    case 0xDB:
        return QStringLiteral("DQT（量化表）");
    case 0xDC:
        return QStringLiteral("DNL");
    case 0xDD:
        return QStringLiteral("DRI（重启间隔）");
    case 0xDE:
        return QStringLiteral("DHP");
    case 0xDF:
        return QStringLiteral("EXP");
    case 0xE0:
        return QStringLiteral("APP0（JFIF）");
    case 0xE1:
        return QStringLiteral("APP1（EXIF/XMP）");
    default:
        if (m >= 0xE0 && m <= 0xEF)
            return QStringLiteral("APP%1").arg(m - 0xE0);
        if (m >= 0xF0 && m <= 0xFD)
            return QStringLiteral("JPG%1").arg(m - 0xF0);
        if (m >= 0xD0 && m <= 0xD7)
            return QStringLiteral("RST%1").arg(m - 0xD0);
        return QStringLiteral("0x%1").arg(m, 2, 16, QLatin1Char('0'));
    }
}

constexpr int kMaxMarkerNodes = 4000;
constexpr qint64 kMaxEntropyScan = 512LL << 20; // 熵编码区最多扫 512MB

} // namespace

bool parseJpeg(Reader &r, const Params &, Result *out)
{
    const qint64 size = r.size();
    out->root.name = QStringLiteral("JPEG 文件");
    out->root.offset = 0;
    out->root.size = size;

    const QByteArray head = r.read(0, 3);
    if (head.size() < 3 || uchar(head.at(0)) != 0xFF || uchar(head.at(1)) != 0xD8 ||
        uchar(head.at(2)) != 0xFF)
    {
        out->diagnostics.append({0, 3, QStringLiteral("FF D8 FF"), hexPreview(head, 3),
                                 QStringLiteral("SOI 不匹配"), true});
        return false;
    }
    out->root.children.append(
        {QStringLiteral("SOI"), 0, 2, QStringLiteral("FF D8"), Class::Struct});

    bool sawSof = false;
    bool sawSos = false;
    bool sawEoi = false;
    qint64 off = 2;
    int nodes = 0;
    bool aggregated = false;

    while (off + 1 < size)
    {
        // 找下一个标记（跳过填充 FF）
        const QByteArray probe = r.read(off, qMin<qint64>(64, size - off));
        int ff = -1;
        for (int i = 0; i + 1 < probe.size(); ++i)
        {
            if (uchar(probe.at(i)) == 0xFF && uchar(probe.at(i + 1)) != 0x00 &&
                uchar(probe.at(i + 1)) != 0xFF)
            {
                ff = i;
                break;
            }
        }
        if (ff < 0)
        {
            // 没有更多标记：EOI 缺失
            out->diagnostics.append({size - 2, 2, QStringLiteral("FF D9"),
                                     hexPreview(r.read(size - 2, 2), 2),
                                     QStringLiteral("文件结尾没有 EOI，很可能被截断"), true});
            break;
        }
        off += ff;
        const QByteArray m2 = r.read(off + 1, 1);
        if (m2.isEmpty())
            break;
        const int m = uchar(m2.at(0));

        if (m == 0xD9)
        { // EOI
            sawEoi = true;
            if (nodes < kMaxMarkerNodes)
            {
                Field f;
                f.name = QStringLiteral("EOI");
                f.offset = off;
                f.size = 2;
                f.cls = Class::Struct;
                out->root.children.append(f);
                ++nodes;
            }
            off += 2;
            if (off < size)
            {
                out->diagnostics.append({off, size - off, QStringLiteral("EOI 后无数据"),
                                         QStringLiteral("残留 %1 B").arg(size - off),
                                         QStringLiteral("EOI 之后仍有数据（尾部残留）"), false});
                if (nodes < kMaxMarkerNodes)
                {
                    Field f;
                    f.name = QStringLiteral("尾部残留");
                    f.offset = off;
                    f.size = size - off;
                    f.cls = Class::Anomaly;
                    f.value = hexPreview(r.read(off, 16), 8);
                    out->root.children.append(f);
                    ++nodes;
                }
            }
            break;
        }

        if (standaloneMarker(m))
        {
            if (nodes < kMaxMarkerNodes)
            {
                Field f;
                f.name = markerName(m);
                f.offset = off;
                f.size = 2;
                f.cls = Class::Struct;
                out->root.children.append(f);
                ++nodes;
            }
            off += 2;
            continue;
        }

        // 带长度标记：FF xx len(2) payload
        const QByteArray lh = r.read(off, 4);
        if (lh.size() < 4)
        {
            out->diagnostics.append({off, size - off, QStringLiteral("标记长度 2 B"),
                                     QStringLiteral("文件提前结束"), QStringLiteral("段头被截断"),
                                     true});
            break;
        }
        const int segLen = int(be16((const uchar *)lh.constData() + 2));
        const qint64 total = 2 + qint64(segLen);
        if (segLen < 2 || off + total > size)
        {
            Field f;
            f.name = QStringLiteral("段 %1（截断）").arg(markerName(m));
            f.offset = off;
            f.size = qMax<qint64>(0, size - off);
            f.cls = Class::Anomaly;
            out->root.children.append(f);
            out->diagnostics.append({off, f.size, QStringLiteral("段长 %1 B").arg(segLen),
                                     QStringLiteral("越界"),
                                     QStringLiteral("段声明长度越界，文件很可能截断"), true});
            break;
        }

        // SOS 不单独记成结构字段：它的字节属于「图像数据」，由下面的载荷节点
        // 从 FFDA 起统一覆盖，否则两种高亮会在同一段字节上打架
        const qint64 markerOff = off;
        if (nodes < kMaxMarkerNodes && m != 0xDA)
        {
            Field f;
            f.name = markerName(m);
            f.offset = markerOff;
            f.size = total;
            f.cls = Class::Struct;
            if (m == 0xC0 || m == 0xC1 || m == 0xC2)
            { // SOF：精度/宽/高
                sawSof = true;
                const QByteArray d = r.read(off + 4, segLen - 2);
                if (d.size() >= 6)
                {
                    const int h = int(be16((const uchar *)d.constData() + 1));
                    const int w = int(be16((const uchar *)d.constData() + 3));
                    f.value = QStringLiteral("%1x%2 · %3bit · %4 分量")
                                  .arg(w)
                                  .arg(h)
                                  .arg(d.at(0))
                                  .arg(d.at(5));
                }
            }
            else if (segLen > 2 && segLen <= 300)
            {
                const QByteArray d = r.read(off + 4, segLen - 2);
                f.value = hexPreview(d, 12);
            }
            else
            {
                f.value = QStringLiteral("%1 B").arg(segLen);
            }
            out->root.children.append(f);
            ++nodes;
        }
        off += total;

        if (m == 0xDA)
        { // SOS 之后是熵编码数据，扫到下一个标记
            sawSos = true;
            const qint64 entropyStart = off; // = FFDA + 长度 2B + 扫描头
            // 流式扫描：FF 00 是填充，FF Dx（RST）算熵内，其他 FF xx 是下一标记
            bool foundNext = false;
            const qint64 scanLimit = qMin(size, entropyStart + kMaxEntropyScan);
            QByteArray prev;
            qint64 p = entropyStart;
            const qint64 block = 1 << 20;
            while (p < scanLimit)
            {
                const QByteArray chunk = r.read(p, qMin(block, scanLimit - p) + 1);
                if (chunk.size() < 2)
                    break;
                // 与上一块末尾 1 字节拼接，避免跨块漏检
                const QByteArray buf = prev.isEmpty() ? chunk : prev.right(1) + chunk;
                const int startIdx = prev.isEmpty() ? 0 : 1;
                for (int i = startIdx; i + 1 < buf.size(); ++i)
                {
                    if (uchar(buf.at(i)) != 0xFF)
                        continue;
                    const int nx = uchar(buf.at(i + 1));
                    if (nx == 0x00 || (nx >= 0xD0 && nx <= 0xD7) || nx == 0xFF)
                        continue;
                    foundNext = true;
                    p += i - startIdx; // 指向 FF
                    break;
                }
                if (foundNext)
                    break;
                prev = chunk;
                p += chunk.size() - 1;
            }

            const qint64 entropyBytes = (foundNext ? p : scanLimit) - entropyStart;
            // 图像数据从 FFDA 这个标记算起：载荷 = FFDA + 长度 + 扫描头 + 熵编码。
            // 每个扫描段（渐进式 JPEG 会有多个 SOS）各算一段，互不重叠
            if (nodes < kMaxMarkerNodes)
            {
                Field f;
                f.name = QStringLiteral("图像数据（SOS 起）");
                f.offset = markerOff;
                f.size = total + entropyBytes;
                f.cls = Class::Payload;
                f.value = QStringLiteral("扫描头 %1 B + 熵编码 %2 B").arg(total).arg(entropyBytes);
                out->root.children.append(f);
                ++nodes;
            }
            if (!foundNext && scanLimit < size)
            {
                aggregated = true;
                // 熵扫描到上限还没找到标记：报告但不再扫
                out->diagnostics.append(
                    {entropyStart, entropyBytes, QStringLiteral("熵编码区内出现下一个标记"),
                     QStringLiteral("扫描 %1 MB 未找到").arg(kMaxEntropyScan >> 20),
                     QStringLiteral("熵编码区异常庞大，可能已损坏"), false});
            }
            if (foundNext && p < entropyStart + 4)
            {
                // SOS 后立即出现标记：熵数据过短
                out->diagnostics.append({entropyStart, entropyBytes, QStringLiteral("压缩数据"),
                                         QStringLiteral("仅 %1 B").arg(entropyBytes),
                                         QStringLiteral("SOS 后压缩数据异常短，可能截断"), false});
            }
        }
    }

    if (!sawSof)
        out->diagnostics.append({0, 0, QStringLiteral("SOF 帧头"), QStringLiteral("未找到"),
                                 QStringLiteral("没有帧头就读不到宽高，文件很可能损坏"), true});
    if (!sawSos)
        out->diagnostics.append({0, 0, QStringLiteral("SOS 扫描头"), QStringLiteral("未找到"),
                                 QStringLiteral("没有扫描数据，图像无法解码"), true});
    if (!sawEoi)
        out->diagnostics.append({size - 2, 2, QStringLiteral("FF D9"),
                                 hexPreview(r.read(size - 2, 2), 2),
                                 QStringLiteral("文件结尾没有 EOI，很可能被截断"), true});

    return true;
}

} // namespace binview
