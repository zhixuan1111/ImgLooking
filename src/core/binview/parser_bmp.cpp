#include "parsers.h"

namespace binview {

namespace {

quint16 le16(const uchar *p) { return quint16(p[0]) | quint16(p[1]) << 8; }
quint32 le32(const uchar *p)
{
    return quint32(p[0]) | quint32(p[1]) << 8 | quint32(p[2]) << 16 | quint32(p[3]) << 24;
}

QString compressionText(quint32 c)
{
    switch (c) {
    case 0: return QStringLiteral("BI_RGB（不压缩）");
    case 1: return QStringLiteral("BI_RLE8");
    case 2: return QStringLiteral("BI_RLE4");
    case 3: return QStringLiteral("BI_BITFIELDS");
    default: return QStringLiteral("0x%1").arg(c, 8, 16, QLatin1Char('0'));
    }
}

} // namespace

bool parseBmp(Reader &r, const Params &, Result *out)
{
    const qint64 size = r.size();
    out->root.name = QStringLiteral("BMP 文件");
    out->root.offset = 0;
    out->root.size = size;

    const QByteArray fh = r.read(0, 14);
    if (fh.size() < 14 || fh.at(0) != 'B' || fh.at(1) != 'M') {
        out->diagnostics.append({ 0, 2, QStringLiteral("42 4D"), hexPreview(fh, 2),
                                  QStringLiteral("BMP 头不匹配"), true });
        return false;
    }
    const quint32 declaredSize = le32((const uchar *)fh.constData() + 2);
    const quint32 offBits = le32((const uchar *)fh.constData() + 10);

    Field fHeader;
    fHeader.name = QStringLiteral("文件头");
    fHeader.offset = 0;
    fHeader.size = 14;
    fHeader.cls = Class::Struct;
    fHeader.value = QStringLiteral("bfSize=%1 · 像素偏移=%2").arg(declaredSize).arg(offBits);
    out->root.children.append(fHeader);

    // DIB 头
    const QByteArray dsz = r.read(14, 4);
    if (dsz.size() < 4) {
        out->diagnostics.append({ 14, 4, QStringLiteral("DIB 头长度"), QStringLiteral("缺失"),
                                  QStringLiteral("文件在 DIB 头处截断"), true });
        return false;
    }
    const quint32 dibSize = le32((const uchar *)dsz.constData());
    if (dibSize < 12) {
        out->diagnostics.append({ 14, 4, QStringLiteral("DIB 头长度 >= 12"),
                                  QStringLiteral("%1").arg(dibSize),
                                  QStringLiteral("DIB 头长度非法"), true });
        return false;
    }
    const QByteArray dib = r.read(14, int(dibSize));
    if (dib.size() < int(dibSize)) {
        out->diagnostics.append({ 14, dibSize, QStringLiteral("DIB 头 %1 B").arg(dibSize),
                                  QStringLiteral("不足"),
                                  QStringLiteral("DIB 头被截断"), true });
        return false;
    }

    Field fDib;
    fDib.name = QStringLiteral("DIB 头");
    fDib.offset = 14;
    fDib.size = dibSize;
    fDib.cls = Class::Struct;
    if (dibSize >= 40) {
        const uchar *p = (const uchar *)dib.constData() + 4;
        const int w = int(le32(p));
        const int h = int(le32(p + 4));
        const quint16 planes = le16(p + 8);
        const quint16 bpp = le16(p + 10);
        const quint32 comp = le32(p + 12);
        fDib.value = QStringLiteral("%1x%2 · %3bpp · %4")
                             .arg(w).arg(qAbs(h)).arg(bpp).arg(compressionText(comp));
        fDib.children.append({ QStringLiteral("宽 / 高"), 18, 8, fDib.value, Class::Struct });
        fDib.children.append({ QStringLiteral("位深 / 压缩"), 26, 8,
                               QStringLiteral("%1bpp · comp=0x%2").arg(bpp).arg(comp, 8, 16, QLatin1Char('0')),
                               Class::Struct });
        fHeader.children.append({ QStringLiteral("位平面数"), 26, 2, QString::number(planes),
                                  Class::Struct });
        if (w <= 0 || qAbs(h) > 1000000)
            out->diagnostics.append({ 18, 8, QStringLiteral("合理的宽高"), fDib.value,
                                      QStringLiteral("宽高可疑，数据可能损坏"), false });
        // 像素数据大小校验（无压缩才有意义）
        if (comp == 0 && w > 0 && bpp > 0) {
            const qint64 rowSize = ((qint64(w) * bpp + 31) / 32) * 4;
            const qint64 expect = rowSize * qint64(qAbs(h));
            const qint64 actual = qMax<qint64>(0, size - qint64(offBits));
            if (actual < expect) {
                out->diagnostics.append({ qint64(offBits), actual,
                                          QStringLiteral("%1 B").arg(expect),
                                          QStringLiteral("%1 B").arg(actual),
                                          QStringLiteral("像素数据不足（差 %1 B），文件很可能截断")
                                                  .arg(expect - actual),
                                          true });
            } else if (actual > expect + rowSize) {
                out->diagnostics.append({ qint64(offBits), actual,
                                          QStringLiteral("约 %1 B").arg(expect),
                                          QStringLiteral("%1 B").arg(actual),
                                          QStringLiteral("像素区比声明尺寸大，可能有附加数据或宽高错误"),
                                          false });
            }
            if (declaredSize != 0 && declaredSize != quint32(size))
                out->diagnostics.append({ 2, 4, QStringLiteral("bfSize=%1").arg(size),
                                          QStringLiteral("bfSize=%1").arg(declaredSize),
                                          QStringLiteral("文件头声明大小与实际不符"), false });
            fDib.children.append({ QStringLiteral("像素数据"), qint64(offBits), actual,
                                   QStringLiteral("%1 B（期望 %2 B）").arg(actual).arg(expect),
                                   Class::Payload });
        }
    } else {
        // BITMAPCOREHEADER(12)：宽高各 2 字节
        const int w = le16((const uchar *)dib.constData() + 4);
        const int h = le16((const uchar *)dib.constData() + 6);
        fDib.value = QStringLiteral("%1x%2 · BITMAPCOREHEADER").arg(w).arg(h);
    }
    out->root.children.append(fDib);

    if (qint64(offBits) < 14 + qint64(dibSize) || qint64(offBits) >= size) {
        out->diagnostics.append({ 10, 4, QStringLiteral("14 ≤ 像素偏移 < 文件长度"),
                                  QStringLiteral("%1").arg(offBits),
                                  QStringLiteral("像素数据偏移越界"), true });
        return false;
    }
    Field fPix;
    fPix.name = QStringLiteral("像素数据");
    fPix.offset = qint64(offBits);
    fPix.size = size - qint64(offBits);
    fPix.cls = Class::Payload;
    fPix.value = QStringLiteral("%1 B").arg(fPix.size);
    out->root.children.append(fPix);
    return true;
}

} // namespace binview
