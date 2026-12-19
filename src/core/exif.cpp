#include "exif.h"

#include <QFile>
#include <QFileInfo>
#include <QtMath>

namespace
{

struct TiffReader
{
    QByteArray buf;
    bool little = true;
    bool valid = false;

    quint16 u16(qint64 off) const
    {
        if (off < 0 || off + 2 > buf.size())
            return 0;
        const uchar *p = reinterpret_cast<const uchar *>(buf.constData()) + off;
        return little ? static_cast<quint16>(p[0] | (p[1] << 8))
                      : static_cast<quint16>((p[0] << 8) | p[1]);
    }

    quint32 u32(qint64 off) const
    {
        if (off < 0 || off + 4 > buf.size())
            return 0;
        const uchar *p = reinterpret_cast<const uchar *>(buf.constData()) + off;
        if (little)
        {
            return static_cast<quint32>(p[0]) | (static_cast<quint32>(p[1]) << 8) |
                   (static_cast<quint32>(p[2]) << 16) | (static_cast<quint32>(p[3]) << 24);
        }
        return (static_cast<quint32>(p[0]) << 24) | (static_cast<quint32>(p[1]) << 16) |
               (static_cast<quint32>(p[2]) << 8) | static_cast<quint32>(p[3]);
    }

    qint32 s32(qint64 off) const
    {
        return static_cast<qint32>(u32(off));
    }

    QString ascii(qint64 off, quint32 count) const
    {
        if (off < 0 || off + qint64(count) > buf.size())
            return QString();
        return QString::fromLatin1(buf.constData() + off, int(count)).trimmed();
    }
};

struct TagSpec
{
    quint16 id;
    const char *name;
};

const TagSpec kIfd0Tags[] = {
    {0x010E, "图像描述"},   {0x010F, "制造商"},     {0x0110, "相机型号"},   {0x0112, "方向"},
    {0x011A, "水平分辨率"}, {0x011B, "垂直分辨率"}, {0x0128, "分辨率单位"}, {0x0131, "软件"},
    {0x0132, "修改时间"},   {0x013B, "作者"},       {0x8298, "版权"},
};

const TagSpec kExifTags[] = {
    {0x829A, "曝光时间"}, {0x829D, "光圈"},       {0x8822, "曝光程序"}, {0x8827, "ISO"},
    {0x9003, "拍摄时间"}, {0x9004, "数字化时间"}, {0x9201, "快门速度"}, {0x9202, "光圈值"},
    {0x9204, "曝光补偿"}, {0x9207, "测光模式"},   {0x9209, "闪光灯"},   {0x920A, "焦距"},
    {0xA002, "像素宽"},   {0xA003, "像素高"},     {0xA402, "曝光模式"}, {0xA403, "白平衡"},
    {0xA405, "等效焦距"}, {0xA406, "场景模式"},   {0xA432, "镜头规格"}, {0xA433, "镜头厂商"},
    {0xA434, "镜头型号"}, {0x9290, "秒"},         {0x9291, "亚秒"},     {0x9292, "原始亚秒"},
};

const TagSpec kGpsTags[] = {
    {0x0000, "版本"},     {0x0001, "纬度参考"}, {0x0002, "纬度"},
    {0x0003, "经度参考"}, {0x0004, "经度"},     {0x0005, "高度参考"},
    {0x0006, "高度"},     {0x0007, "时间戳"},   {0x001D, "拍摄日期"},
};

QString tagName(quint16 tag, int kind)
{
    const TagSpec *table = nullptr;
    int count = 0;
    if (kind == 0)
    {
        table = kIfd0Tags;
        count = int(sizeof(kIfd0Tags) / sizeof(TagSpec));
    }
    else if (kind == 1)
    {
        table = kExifTags;
        count = int(sizeof(kExifTags) / sizeof(TagSpec));
    }
    else
    {
        table = kGpsTags;
        count = int(sizeof(kGpsTags) / sizeof(TagSpec));
    }
    for (int i = 0; i < count; ++i)
    {
        if (table[i].id == tag)
            return QString::fromUtf8(table[i].name);
    }
    return QString();
}

int typeSize(int type)
{
    switch (type)
    {
    case 1:
    case 2:
    case 7:
        return 1;
    case 3:
        return 2;
    case 4:
    case 9:
        return 4;
    case 5:
    case 10:
        return 8;
    default:
        return 0;
    }
}

QString formatOrientation(int v)
{
    switch (v)
    {
    case 1:
        return QStringLiteral("1  正常");
    case 2:
        return QStringLiteral("2  水平镜像");
    case 3:
        return QStringLiteral("3  旋转 180°");
    case 4:
        return QStringLiteral("4  垂直镜像");
    case 5:
        return QStringLiteral("5  转置");
    case 6:
        return QStringLiteral("6  顺时针 90°");
    case 7:
        return QStringLiteral("7  反转置");
    case 8:
        return QStringLiteral("8  逆时针 90°");
    default:
        return QString::number(v);
    }
}

QString rationalValue(double n, double d)
{
    if (qFuzzyIsNull(d))
        return QStringLiteral("-");
    const double v = n / d;
    if (qFuzzyCompare(v, qRound(v)))
        return QString::number(qRound(v));
    return QString::number(v, 'f', v < 10 ? 3 : 1);
}

} // namespace

QVector<ExifGroup> readExif(const QString &path)
{
    QVector<ExifGroup> groups;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return groups;

    const QByteArray head = file.read(4 << 20); // 4 MB 足够覆盖头部元数据
    file.close();

    QByteArray tiff;
    bool little = true;

    if (head.startsWith("\xFF\xD8"))
    {
        // JPEG：找 APP1 Exif
        int pos = 2;
        while (pos + 4 <= head.size())
        {
            if (static_cast<uchar>(head.at(pos)) != 0xFF)
                break;
            const int marker = static_cast<uchar>(head.at(pos + 1));
            if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7))
            {
                pos += 2;
                continue;
            }
            if (marker == 0xDA) // 扫描数据开始
                break;
            const int len =
                (static_cast<uchar>(head.at(pos + 2)) << 8) | static_cast<uchar>(head.at(pos + 3));
            if (len < 2)
                break;
            if (marker == 0xE1 && pos + 10 <= head.size() &&
                head.mid(pos + 4, 6) == QByteArray("Exif\0\0", 6))
            {
                tiff = head.mid(pos + 10, len - 8);
                break;
            }
            pos += 2 + len;
        }
    }
    else if (head.startsWith("\x89PNG"))
    {
        // PNG：找 eXIf 块
        int pos = 8;
        while (pos + 8 <= head.size())
        {
            const int len = (static_cast<uchar>(head.at(pos)) << 24) |
                            (static_cast<uchar>(head.at(pos + 1)) << 16) |
                            (static_cast<uchar>(head.at(pos + 2)) << 8) |
                            static_cast<uchar>(head.at(pos + 3));
            const QByteArray type = head.mid(pos + 4, 4);
            if (len < 0 || pos + 8 + len > head.size())
                break;
            if (type == "eXIf")
            {
                tiff = head.mid(pos + 8, len);
                break;
            }
            if (type == "IDAT")
                break;
            pos += 12 + len;
        }
    }

    if (tiff.size() < 8)
        return groups;

    TiffReader r;
    r.buf = tiff;
    if (tiff.startsWith("II"))
        r.little = true;
    else if (tiff.startsWith("MM"))
        r.little = false;
    else
        return groups;
    if (r.u16(2) != 42)
        return groups;
    r.valid = true;

    struct Pending
    {
        quint32 offset;
        int kind;
        QString name;
    };
    QVector<Pending> pending{{r.u32(4), 0, QStringLiteral("文件")}};

    for (int idx = 0; idx < pending.size() && idx < 8; ++idx)
    {
        const Pending p = pending.at(idx);
        const qint64 base = p.offset;
        if (base <= 0 || base + 2 > r.buf.size())
            continue;
        const int count = r.u16(base);
        ExifGroup group;
        group.name = p.name;

        for (int i = 0; i < count && i < 512; ++i)
        {
            const qint64 entry = base + 2 + i * 12;
            if (entry + 12 > r.buf.size())
                break;
            const quint16 tag = static_cast<quint16>(r.u16(entry));
            const int type = r.u16(entry + 2);
            const quint32 num = r.u32(entry + 4);
            const int unit = typeSize(type);
            if (unit == 0)
                continue;

            const quint32 total = unit * num;
            qint64 dataOff = (total <= 4) ? entry + 8 : qint64(r.u32(entry + 8));

            if (tag == 0x8769)
            {
                pending.append({r.u32(entry + 8), 1, QStringLiteral("拍摄")});
                continue;
            }
            if (tag == 0x8825)
            {
                pending.append({r.u32(entry + 8), 2, QStringLiteral("GPS")});
                continue;
            }

            const QString name = tagName(tag, p.kind);
            if (name.isEmpty())
                continue;

            QString value;
            if (type == 2)
            {
                value = r.ascii(dataOff, num);
            }
            else if (type == 3)
            {
                const int v = r.u16(dataOff);
                value = (tag == 0x0112) ? formatOrientation(v) : QString::number(v);
            }
            else if (type == 4)
            {
                value = QString::number(r.u32(dataOff));
            }
            else if (type == 5 || type == 10)
            {
                const double n = type == 5 ? r.u32(dataOff) : r.s32(dataOff);
                const double d = type == 5 ? r.u32(dataOff + 4) : r.s32(dataOff + 4);
                if (tag == 0x829A && d > 0 && n < d)
                {
                    value = QStringLiteral("1/%1 s").arg(qRound(d / n));
                }
                else if (tag == 0x829D)
                {
                    value = QStringLiteral("f/%1").arg(rationalValue(n, d));
                }
                else if (tag == 0x920A || tag == 0xA405)
                {
                    value = QStringLiteral("%1 mm").arg(rationalValue(n, d));
                }
                else if (tag == 0x9204)
                {
                    value = QStringLiteral("%1 EV").arg(rationalValue(n, d));
                }
                else
                {
                    value = rationalValue(n, d);
                }
            }
            else if (type == 9)
            {
                value = QString::number(r.s32(dataOff));
            }
            else
            {
                continue;
            }

            if (!value.isEmpty())
                group.entries.append({name, value});
        }

        if (!group.entries.isEmpty())
            groups.append(group);
    }

    return groups;
}
