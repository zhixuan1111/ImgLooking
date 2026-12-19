#include "parsers.h"
#include "core/h264.h"

namespace binview {

namespace {

quint32 be32(const uchar *p)
{
    return (quint32(p[0]) << 24) | (quint32(p[1]) << 16) | (quint32(p[2]) << 8) | quint32(p[3]);
}

struct NalUnit
{
    qint64 start = 0; // 含起始码 / 长度前缀的完整单元起点
    qint64 scLen = 3; // 起始码长度（3 或 4）
    qint64 size = 0;  // 含起始码 / 长度前缀
    qint64 payloadStart = 0; // NAL 头起点
    int type = -1;
    bool idr = false;
};

QString nalName264(int t)
{
    switch (t) {
    case 1: return QStringLiteral("非 IDR slice");
    case 2: case 3: case 4: return QStringLiteral("分区 slice");
    case 5: return QStringLiteral("IDR slice（I 帧）");
    case 6: return QStringLiteral("SEI");
    case 7: return QStringLiteral("SPS");
    case 8: return QStringLiteral("PPS");
    case 9: return QStringLiteral("AUD");
    case 10: return QStringLiteral("序列结束");
    case 11: return QStringLiteral("流结束");
    case 12: return QStringLiteral("填充");
    default: return QStringLiteral("类型 %1").arg(t);
    }
}

QString nalName265(int t)
{
    if (t == 19 || t == 20)
        return QStringLiteral("IDR slice（I 帧）");
    switch (t) {
    case 32: return QStringLiteral("VPS");
    case 33: return QStringLiteral("SPS");
    case 34: return QStringLiteral("PPS");
    case 35: return QStringLiteral("AUD");
    case 39: case 40: return QStringLiteral("SEI");
    case 0: case 1: return QStringLiteral("TRAIL slice");
    case 16: case 17: case 18: return QStringLiteral("BLA slice");
    case 21: return QStringLiteral("CRA slice");
    default:
        if (t <= 9)
            return QStringLiteral("slice（类型 %1）").arg(t);
        return QStringLiteral("类型 %1").arg(t);
    }
}

int nalType(const uchar *p, h264::Kind kind)
{
    if (kind == h264::Kind::H264)
        return p[0] & 0x1F;
    return int(((quint32(p[0]) << 8) | quint32(p[1])) >> 9 & 0x3F);
}

bool isIdrType(int t, h264::Kind kind)
{
    return kind == h264::Kind::H264 ? t == 5 : (t == 19 || t == 20);
}

bool isParamType(int t, h264::Kind kind)
{
    if (kind == h264::Kind::H264)
        return t == 7 || t == 8;
    return t == 32 || t == 33 || t == 34;
}

// Annex-B 扫描：跨块重叠窗口找 00 00 01（含可选前导 00）
QVector<NalUnit> scanAnnexB(Reader &r, h264::Kind kind, qint64 *trailingGarbage,
                            bool *truncatedNal)
{
    QVector<NalUnit> list;
    const qint64 size = r.size();
    const qint64 block = 1 << 20;
    static const QByteArray pat3("\x00\x00\x01", 3);

    QVector<qint64> scs; // 起始码位置（01 字节前那组 00 的起点）
    qint64 p = 0;
    qint64 lastFound = -4;
    while (p < size) {
        const qint64 want = qMin(block, size - p);
        const QByteArray buf = r.read(p, want + 3); // +3 覆盖跨块模式
        if (buf.size() < 3 && buf.size() < want)
            break;
        int from = p == 0 ? 0 : 2; // 前 2 字节上一窗口已扫过
        if (p == 0 && buf.startsWith(QByteArray("\x00\x00\x00\x01", 4)))
            from = 1;
        int idx = from;
        while (true) {
            // 在 buf 中找 pat3；idx 相对文件 = p + idx - (前导偏移)
            int found = int(buf.indexOf(pat3, idx));
            if (found < 0)
                break;
            qint64 scStart = p + found;
            if (scStart < lastFound + 1) {
                idx = found + 1;
                continue;
            }
            // 吸收前导 00：最多 3 个（4 字节起始码）
            qint64 s = scStart;
            int absorb = 0;
            while (s > 0 && absorb < 3 && uchar(r.read(s - 1, 1).at(0)) == 0x00) {
                --s;
                ++absorb;
            }
            if (s > lastFound)
                scs.append(s);
            lastFound = scStart;
            idx = found + 1;
        }
        if (buf.size() <= 3)
            break;
        p += want;
    }

    // 起始码 → NAL 区间
    for (int i = 0; i < scs.size(); ++i) {
        NalUnit u;
        u.start = scs.at(i);
        // 起始码长度（3 或 4）
        QByteArray probe = r.read(u.start, 4);
        u.scLen = probe.startsWith(QByteArray("\x00\x00\x00", 3)) ? 4 : 3;
        u.payloadStart = u.start + u.scLen;
        u.size = (i + 1 < scs.size() ? scs.at(i + 1) : size) - u.start;
        if (u.size <= u.scLen) {
            *truncatedNal = true;
            continue;
        }
        const QByteArray hdr = r.read(u.payloadStart, 2);
        if (hdr.isEmpty()) {
            *truncatedNal = true;
            continue;
        }
        u.type = nalType((const uchar *)hdr.constData(), kind);
        u.idr = isIdrType(u.type, kind);
        list.append(u);
    }
    if (!scs.isEmpty()) {
        const NalUnit &last = list.isEmpty() ? NalUnit{} : list.last();
        const qint64 end = list.isEmpty() ? scs.last() : last.start + last.size;
        *trailingGarbage = qMax<qint64>(0, size - end);
    }
    return list;
}

// AVCC / HVCC（长度前缀）封装验证
bool tryAvcc(Reader &r, int nalLenSize, QVector<NalUnit> *list)
{
    const qint64 size = r.size();
    if (nalLenSize <= 0 || nalLenSize > 4)
        return false;
    QVector<NalUnit> tmp;
    qint64 p = 0;
    int validated = 0;
    while (p + nalLenSize <= size && validated < 64) {
        const QByteArray lenB = r.read(p, nalLenSize);
        quint32 len = 0;
        for (int i = 0; i < nalLenSize; ++i)
            len = (len << 8) | uchar(lenB.at(i));
        if (len == 0 || p + nalLenSize + qint64(len) > size)
            break; // 剩余字节不再是合法长度前缀 → 尾部残留，交给诊断
        NalUnit u;
        u.start = p;
        u.size = nalLenSize + qint64(len);
        u.payloadStart = p + nalLenSize;
        const QByteArray hdr = r.read(u.payloadStart, 2);
        if (hdr.isEmpty())
            break;
        u.type = -1; // 类型由调用方在确定 kind 后回填
        tmp.append(u);
        p = u.start + u.size;
        ++validated;
    }
    // 循环因「剩余字节不足一个长度前缀」或读到第 64 个而退出；
    // 只要有 2 个以上前缀链成立就认可封装，剩余字节作为尾部残留交给诊断
    if (validated >= 2) {
        *list = tmp;
        return true;
    }
    return false;
}

constexpr int kMaxNalNodes = 2000;

} // namespace

bool parseH264(Reader &r, const Params &, Result *out)
{
    const qint64 size = r.size();
    out->root.name = QStringLiteral("H.264/H.265 裸流");
    out->root.offset = 0;
    out->root.size = size;

    // 1) Annex-B 扫描（前 1MB 内容嗅探 264/265）
    const QByteArray head = r.read(0, qMin<qint64>(size, 1 << 20));
    bool sniffOk = false;
    h264::Kind kind = h264::sniff(head, &sniffOk);
    if (!sniffOk) {
        // 有起始码但判不出 264/265：试两种头各取第一个 NAL 的特征再判
        kind = h264::Kind::H264; // 兜底，标注不确定
    }

    qint64 trailingGarbage = 0;
    bool truncatedNal = false;
    QVector<NalUnit> nals = scanAnnexB(r, kind, &trailingGarbage, &truncatedNal);

    bool avcc = false;
    int nalLenSize = 4;
    if (nals.isEmpty()) {
        // 没有 Annex-B 起始码 → 尝试长度前缀封装
        // 'avcC'/'hvcC' box 里的 lengthSizeMinusOne 提示
        const QByteArray probe = r.read(0, qMin<qint64>(size, 64 << 10));
        int idx = probe.indexOf(QByteArray("avcC"));
        int idx2 = probe.indexOf(QByteArray("hvcC"));
        int boxPos = idx >= 0 ? idx : idx2;
        if (boxPos >= 0 && boxPos + 8 <= probe.size())
            nalLenSize = int(probe.at(boxPos + 8) & 0x03) + 1;
        avcc = tryAvcc(r, nalLenSize, &nals);
        if (avcc) {
            for (NalUnit &u : nals) {
                const QByteArray hdr = r.read(u.payloadStart, 2);
                if (!hdr.isEmpty()) {
                    u.type = nalType((const uchar *)hdr.constData(), kind);
                    u.idr = isIdrType(u.type, kind);
                }
            }
            out->root.children.append({ QStringLiteral("封装"),
                                        0, 0,
                                        QStringLiteral("AVCC/HVCC（%1 字节长度前缀）").arg(nalLenSize),
                                        Class::Struct });
        } else {
            out->note = QStringLiteral("既没有 Annex-B 起始码，也不像长度前缀封装；"
                                       "可能是容器（MP4/MKV）内的码流，当前版本不支持容器解封装");
            out->diagnostics.append({ 0, qMin<qint64>(16, size),
                                      QStringLiteral("Annex-B 起始码或长度前缀"),
                                      hexPreview(r.read(0, 16), 8),
                                      out->note, true });
            return false;
        }
    }

    out->formatId = kind == h264::Kind::H264 ? QStringLiteral("h264") : QStringLiteral("h265");
    out->formatName = kind == h264::Kind::H264 ? QStringLiteral("H.264 裸流")
                                               : QStringLiteral("H.265 裸流");
    if (avcc)
        out->formatName += QStringLiteral("（AVCC 封装）");

    // 2) 字段树（限流）
    int idrCount = 0;
    int sliceCount = 0;
    qint64 sliceBytes = 0;
    qint64 firstIdrStart = -1;
    int shown = 0;
    for (int i = 0; i < nals.size(); ++i) {
        const NalUnit &u = nals.at(i);
        if (u.idr) {
            ++idrCount;
            if (firstIdrStart < 0)
                firstIdrStart = u.start;
        }
        const bool slice = u.type >= 0 && !isParamType(u.type, kind) && u.type != 6
                           && u.type != 9 && u.type != 12;
        if (slice) {
            ++sliceCount;
            sliceBytes += u.size;
        }
        if (shown >= kMaxNalNodes)
            continue;
        Field f;
        f.name = QStringLiteral("NAL #%1 · %2").arg(i + 1)
                         .arg(kind == h264::Kind::H264 ? nalName264(u.type) : nalName265(u.type));
        f.offset = u.start;
        f.size = u.size;
        f.cls = u.idr ? Class::Struct : Class::Payload;
        f.value = QStringLiteral("%1 B · 类型=%2").arg(u.size).arg(u.type);
        if (u.idr)
            f.value += QStringLiteral(" · I 帧");
        f.children.append({ QStringLiteral("NAL 头"),
                            u.payloadStart,
                            kind == h264::Kind::H264 ? 1 : 2,
                            QStringLiteral("类型 %1").arg(u.type), Class::Struct });
        out->root.children.append(f);
        ++shown;
    }
    if (shown < nals.size()) {
        Field f;
        f.name = QStringLiteral("…（其余 %1 个 NAL）").arg(nals.size() - shown);
        f.offset = nals.at(shown).start;
        f.size = size - nals.at(shown).start;
        f.cls = Class::Payload;
        f.value = QStringLiteral("超过 %1 个的展示上限，概览条与校验仍覆盖全部").arg(kMaxNalNodes);
        out->root.children.append(f);
    }

    // 3) 元信息：第一组 参数集+IDR 的窗口交给 h264::parseFrameMeta
    if (firstIdrStart >= 0) {
        // 取 SPS 起点到首个 IDR NAL 结束
        qint64 winStart = -1;
        qint64 winEnd = -1;
        for (const NalUnit &u : nals) {
            if (u.start > firstIdrStart)
                break;
            if (isParamType(u.type, kind) && winStart < 0)
                winStart = u.start;
            if (u.idr)
                winEnd = u.start + u.size;
        }
        if (winStart >= 0 && winEnd > winStart && winEnd - winStart < (16 << 20)) {
            const QByteArray win = r.read(winStart, winEnd - winStart);
            if (!win.isEmpty()) {
                const h264::FrameMeta meta = h264::parseFrameMeta(win, kind);
                QString v;
                if (meta.profile >= 0)
                    v += QStringLiteral("Profile=%1 ").arg(meta.profile);
                if (meta.level >= 0)
                    v += QStringLiteral("Level=%1 ").arg(meta.level);
                if (meta.qp >= 0)
                    v += QStringLiteral("QP=%1 ").arg(meta.qp);
                v += QStringLiteral("NAL=%1 · %2 B").arg(meta.nalCount).arg(meta.frameBytes);
                out->root.children.append({ QStringLiteral("首个 I 帧元信息"), winStart,
                                            winEnd - winStart, v, Class::Struct });
            }
        }
    }

    // 4) 诊断
    if (truncatedNal)
        out->diagnostics.append({ 0, 0, QStringLiteral("起始码后应有 NAL 数据"),
                                  QStringLiteral("数据不足"),
                                  QStringLiteral("存在起始码后立即结束的情况（尾部截断）"), true });
    if (trailingGarbage > 64) {
        out->diagnostics.append({ size - trailingGarbage, trailingGarbage,
                                  QStringLiteral("流以 NAL 结束"),
                                  QStringLiteral("残留 %1 B").arg(trailingGarbage),
                                  QStringLiteral("最后一个 NAL 之后有无法解析的数据（尾部残留）"),
                                  false });
    }
    if (idrCount == 0 && sliceCount > 0)
        out->diagnostics.append({ 0, 0, QStringLiteral("至少一个 IDR（I 帧）slice"),
                                  QStringLiteral("未找到"),
                                  QStringLiteral("整条流没有 I 帧，无法从头解码（可能丢包或只截取了 P 帧段）"),
                                  true });
    if (sliceCount >= 8 && idrCount > 0) {
        const double avg = double(sliceBytes) / double(sliceCount);
        for (const NalUnit &u : nals) {
            if (!u.idr)
                continue;
            if (double(u.size) < avg * 0.1) {
                out->diagnostics.append({ u.start, u.size,
                                          QStringLiteral("I 帧 slice ≈ %1 B").arg(qint64(avg)),
                                          QStringLiteral("%1 B").arg(u.size),
                                          QStringLiteral("I 帧 slice 明显偏短（相比平均 slice 尺寸），可能丢包"),
                                          false });
                break; // 报第一个就够
            }
        }
    }
    out->root.children.append({ QStringLiteral("汇总"), 0, size,
                                QStringLiteral("%1 个 NAL · IDR（I 帧）%2 个 · slice %3 个")
                                        .arg(nals.size()).arg(idrCount).arg(sliceCount),
                                Class::Struct });
    return true;
}

} // namespace binview
