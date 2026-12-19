#include "binparse.h"

#include "parsers.h"
#include "core/h264.h"

#include <QFileInfo>

namespace binview {

namespace {

struct Entry
{
    QString id;
    QString name;
    bool needParams;
    bool (*fn)(Reader &, const Params &, Result *);
};

const QVector<Entry> &registry()
{
    static const QVector<Entry> list = {
        { QStringLiteral("png"),     QStringLiteral("PNG"),           false, &parsePng  },
        { QStringLiteral("jpeg"),    QStringLiteral("JPEG"),          false, &parseJpeg },
        { QStringLiteral("bmp"),     QStringLiteral("BMP"),           false, &parseBmp  },
        { QStringLiteral("h264"),    QStringLiteral("H.264/H.265"),   false, &parseH264 },
        { QStringLiteral("nv12"),    QStringLiteral("NV12 (裸流)"),   true,  &parseYuv  },
        { QStringLiteral("yuv420p"), QStringLiteral("YUV420P (裸流)"), true,  &parseYuv  },
    };
    return list;
}

const Entry *findEntry(const QString &id)
{
    for (const Entry &e : registry())
        if (e.id == id)
            return &e;
    return nullptr;
}

bool hasStartCode(const QByteArray &head)
{
    static const QByteArray sc3("\x00\x00\x01", 3);
    return head.indexOf(sc3) >= 0;
}

bool looksLikeBmp(const QByteArray &head)
{
    if (head.size() < 14 || head.at(0) != 'B' || head.at(1) != 'M')
        return false;
    const qint64 declared = qint64(uchar(head.at(2))) | qint64(uchar(head.at(3))) << 8
                            | qint64(uchar(head.at(4))) << 16 | qint64(uchar(head.at(5))) << 24;
    return declared >= 14; // bfSize 只做下限 sanity
}

} // namespace

QVector<FormatInfo> formats()
{
    QVector<FormatInfo> out;
    for (const Entry &e : registry())
        out.append({ e.id, e.name, e.needParams });
    return out;
}

// ---------------------------------------------------------------- Reader

Reader::Reader(const QString &path)
    : m_path(path)
{
}

Reader::~Reader()
{
    close();
}

bool Reader::open()
{
    if (m_file.isOpen())
        return true;
    m_file.setFileName(m_path);
    if (!m_file.open(QIODevice::ReadOnly))
        return false;
    m_size = m_file.size();
    return true;
}

void Reader::close()
{
    if (m_file.isOpen())
        m_file.close();
    m_size = 0;
}

QByteArray Reader::read(qint64 offset, qint64 len)
{
    if (!m_file.isOpen() || len <= 0 || offset < 0 || offset >= m_size)
        return QByteArray();
    len = qMin(len, m_size - offset);
    m_file.seek(offset);
    return m_file.read(len);
}

// ---------------------------------------------------------------- detect

QString detect(const QString &suffixIn, qint64 fileSize, const QByteArray &head,
               bool *confirmedOut, QString *note)
{
    const QString suffix = suffixIn.toLower();
    bool confirmed = false;
    QString id = QStringLiteral("unknown");
    QString text;

    if (head.startsWith(QByteArray("\x89PNG\r\n\x1a\x0a", 8))) {
        id = QStringLiteral("png");
        confirmed = true;
        text = QStringLiteral("PNG 签名匹配（89 50 4E 47 …）");
    } else if (head.size() >= 3 && uchar(head.at(0)) == 0xFF && uchar(head.at(1)) == 0xD8
               && uchar(head.at(2)) == 0xFF) {
        id = QStringLiteral("jpeg");
        confirmed = true;
        text = QStringLiteral("JPEG SOI 匹配（FF D8 FF）");
    } else if (looksLikeBmp(head)) {
        id = QStringLiteral("bmp");
        confirmed = true;
        text = QStringLiteral("BMP 头匹配（42 4D）");
    } else if (hasStartCode(head)) {
        // Annex-B 起始码：264 还是 265 由 NAL 头嗅探
        bool ok = false;
        const h264::Kind kind = h264::sniff(head, &ok);
        if (ok) {
            // 264/265 共用一个注册项（parser 内部再按 NAL 头分流），id 统一 h264
            id = QStringLiteral("h264");
            const bool extMatch = suffix == QLatin1String("264")
                                  || suffix == QLatin1String("h264")
                                  || suffix == QLatin1String("265")
                                  || suffix == QLatin1String("h265")
                                  || suffix == QLatin1String("hevc")
                                  || suffix == QLatin1String("iframe");
            confirmed = extMatch;
            text = extMatch ? QStringLiteral("Annex-B 起始码 + 扩展名一致")
                            : QStringLiteral("检测到 Annex-B 起始码，按 NAL 头嗅探判定（扩展名不匹配，建议人工核对）");
            if (kind == h264::Kind::H264)
                text.prepend(QStringLiteral("H.264 · "));
            else
                text.prepend(QStringLiteral("H.265 · "));
        } else {
            id = QStringLiteral("h264"); // 有起始码但嗅不出 264/265：按 h264 入口，让 parser 报告
            text = QStringLiteral("检测到起始码但 NAL 头无法判定 264/265，请人工核对");
        }
    } else if (head.contains(QByteArray("avcC")) || head.contains(QByteArray("hvcC"))) {
        // 长度前缀封装（MP4 风格）：无起始码，靠配置盒线索识别，交给 parser 验证
        id = QStringLiteral("h264");
        confirmed = false;
        text = QStringLiteral("检测到 avcC/hvcC 配置盒，疑似长度前缀封装的码流（封装判定由解析确认）");
    } else if (suffix == QLatin1String("nv12") || suffix == QLatin1String("yuv")
               || suffix == QLatin1String("y4m") || suffix == QLatin1String("raw")) {
        // 裸像素流无文件头：格式由用户参数决定
        id = suffix == QLatin1String("nv12") ? QStringLiteral("nv12") : QStringLiteral("yuv420p");
        confirmed = false;
        text = QStringLiteral("裸像素流无文件头，请提供宽/高/帧数参数（可在下方设置，同目录 .json/.txt 元数据可预填）");
    }

    if (id == QLatin1String("unknown")) {
        text = QStringLiteral("无法识别：魔数与 PNG/JPEG/BMP/H.264/H.265 均不匹配。"
                              "可手动指定格式，或按 NV12/YUV420P 裸流参数解析。");
    }
    if (fileSize <= 0)
        text = QStringLiteral("文件为空或无法读取大小。");

    if (confirmedOut)
        *confirmedOut = confirmed;
    if (note)
        *note = text;
    return id;
}

// ---------------------------------------------------------------- parse

Result parse(const QString &path, const QString &formatId, const Params &params)
{
    Result out;
    Reader r(path);
    if (!r.open() || r.size() <= 0) {
        out.note = QStringLiteral("文件打不开或为空：%1").arg(path);
        out.formatName = QStringLiteral("未知");
        return out;
    }

    QString id = formatId;
    if (id.isEmpty() || id == QLatin1String("auto")) {
        const QByteArray head = r.read(0, qMin<qint64>(r.size(), 64 * 1024));
        bool confirmed = false;
        QString note;
        id = detect(QFileInfo(path).suffix(), r.size(), head, &confirmed, &note);
        out.confirmed = confirmed;
        out.note = note;
        if (id == QLatin1String("unknown")) {
            out.formatId = QStringLiteral("unknown");
            out.formatName = QStringLiteral("未知格式");
            out.root.name = QStringLiteral("原始字节");
            out.root.offset = 0;
            out.root.size = r.size();
            return out;
        }
    }

    const Entry *e = findEntry(id);
    if (!e) {
        out.note = QStringLiteral("未注册的格式 id：%1").arg(id);
        out.formatName = QStringLiteral("未知");
        return out;
    }

    out.formatId = e->id;
    out.formatName = e->name;
    if (!e->fn(r, params, &out))
        out.ok = false;
    else
        out.ok = true;
    // 手动指定的格式：视为「确认」（用户拍板）
    if (!formatId.isEmpty() && formatId != QLatin1String("auto") && !out.confirmed) {
        out.confirmed = true;
        if (out.confidence.isEmpty())
            out.confidence = QStringLiteral("按手动指定");
    }
    if (out.confirmed && out.confidence.isEmpty())
        out.confidence = QStringLiteral("确认");
    return out;
}

// ---------------------------------------------------------------- utils

quint32 crc32Update(quint32 crc, const uchar *data, qint64 len)
{
    static quint32 table[256];
    static bool init = false;
    if (!init) {
        for (quint32 i = 0; i < 256; ++i) {
            quint32 c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : (c >> 1);
            table[i] = c;
        }
        init = true;
    }
    quint32 c = crc ^ 0xFFFFFFFFu;
    for (qint64 i = 0; i < len; ++i)
        c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

QString hexPreview(const QByteArray &data, int maxBytes)
{
    QString s;
    const int n = qMin(data.size(), maxBytes);
    for (int i = 0; i < n; ++i) {
        if (i)
            s += QLatin1Char(' ');
        s += QString::asprintf("%02X", uchar(data.at(i)));
    }
    if (data.size() > maxBytes)
        s += QStringLiteral(" …");
    return s;
}

} // namespace binview
