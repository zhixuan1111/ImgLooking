#include "parsers.h"

namespace binview {

bool parseYuv(Reader &r, const Params &p, Result *out)
{
    const qint64 size = r.size();
    out->root.offset = 0;
    out->root.size = size;
    out->confirmed = true; // 参数是用户拍板的，结果按「确认 · 按用户参数」展示

    const QString fmtId = out->formatId; // nv12 / yuv420p
    const bool isNv12 = fmtId == QLatin1String("nv12");
    out->formatName = isNv12 ? QStringLiteral("NV12 (裸流)") : QStringLiteral("YUV420P (裸流)");

    if (p.width <= 0 || p.height <= 0) {
        out->note = QStringLiteral("缺少宽/高参数：NV12/YUV420P 没有文件头，"
                                   "请在上方设置宽、高（帧数与 stride 可留默认）");
        return false;
    }

    const int stride = p.stride > 0 ? p.stride : p.width;
    if (stride < p.width) {
        out->diagnostics.append({ 0, 0, QStringLiteral("stride ≥ 宽"),
                                  QStringLiteral("stride %1 < 宽 %2").arg(stride).arg(p.width),
                                  QStringLiteral("stride 小于图像宽度会导致逐行错位"), true });
        return false;
    }

    // 平面尺寸：NV12 = Y + 打包 UV；I420/YUV420P = Y + U + V
    const qint64 ySize = qint64(stride) * p.height;
    const qint64 chromaHalfH = (p.height + 1) / 2;
    const qint64 uvSize = isNv12 ? qint64(stride) * chromaHalfH
                                 : (qint64(stride + 1) / 2) * chromaHalfH;
    const qint64 frameSize = ySize + uvSize * (isNv12 ? 1 : 2);

    // 帧数：参数优先；未给时按文件大小取整
    int frames = p.frames > 0 ? p.frames : int(size / frameSize);
    if (frames <= 0) {
        out->diagnostics.append({ 0, size, QStringLiteral("≥ 1 帧（%1 B）").arg(frameSize),
                                  QStringLiteral("%1 B").arg(size),
                                  QStringLiteral("数据不足一帧"), true });
        return false;
    }
    if (p.frames > 0 && qint64(frames) * frameSize > size) {
        out->diagnostics.append({ 0, size,
                                  QStringLiteral("%1 帧 × %2 B = %3 B")
                                          .arg(frames).arg(frameSize).arg(qint64(frames) * frameSize),
                                  QStringLiteral("%1 B").arg(size),
                                  QStringLiteral("按给定帧数需要 %1 B，文件只有 %2 B（差 %3 B），尾部帧不完整")
                                          .arg(qint64(frames) * frameSize).arg(size)
                                          .arg(qint64(frames) * frameSize - size),
                                  true });
    }

    const qint64 expectedTotal = qint64(frames) * frameSize;
    const qint64 remainder = size - expectedTotal;
    if (remainder > 0) {
        out->diagnostics.append({ expectedTotal, remainder,
                                  QStringLiteral("总长 = 帧 × %1 B").arg(frameSize),
                                  QStringLiteral("多出 %1 B").arg(remainder),
                                  QStringLiteral("数据长度与宽×高×帧数不匹配，尾部多出 %1 B")
                                          .arg(remainder),
                                  false });
    } else if (remainder < 0) {
        out->diagnostics.append({ size + remainder, -remainder,
                                  QStringLiteral("总长 = 帧 × %1 B").arg(frameSize),
                                  QStringLiteral("缺 %1 B").arg(-remainder),
                                  QStringLiteral("数据长度与宽×高×帧数不匹配，尾部缺 %1 B（最后帧被截断）")
                                          .arg(-remainder),
                                  false });
    }

    out->root.name = QStringLiteral("%1 · %2x%3 · stride %4 · %5 帧")
                             .arg(isNv12 ? QStringLiteral("NV12") : QStringLiteral("YUV420P"))
                             .arg(p.width).arg(p.height).arg(stride).arg(frames);
    out->confidence = QStringLiteral("按用户参数");

    // 字段树：帧 → 平面（展示上限 512 帧，其余聚合）
    constexpr int kMaxFrameNodes = 512;
    const int shown = qMin(frames, kMaxFrameNodes);
    for (int i = 0; i < shown; ++i) {
        const qint64 base = qint64(i) * frameSize;
        Field f;
        f.name = QStringLiteral("帧 #%1").arg(i + 1);
        f.offset = base;
        f.size = frameSize;
        f.cls = Class::Payload;
        f.value = QStringLiteral("%1 B").arg(frameSize);
        f.children.append({ QStringLiteral("Y 平面"), base, ySize,
                            QStringLiteral("%1 B").arg(ySize), Class::Payload });
        if (isNv12) {
            f.children.append({ QStringLiteral("UV 平面（打包）"), base + ySize, uvSize,
                                QStringLiteral("%1 B").arg(uvSize), Class::Payload });
        } else {
            f.children.append({ QStringLiteral("U 平面"), base + ySize, uvSize,
                                QStringLiteral("%1 B").arg(uvSize), Class::Payload });
            f.children.append({ QStringLiteral("V 平面"), base + ySize + uvSize, uvSize,
                                QStringLiteral("%1 B").arg(uvSize), Class::Payload });
        }
        out->root.children.append(f);
    }
    if (frames > shown) {
        Field f;
        f.name = QStringLiteral("…（其余 %1 帧）").arg(frames - shown);
        f.offset = qint64(shown) * frameSize;
        f.size = qMax<qint64>(0, size - f.offset);
        f.cls = Class::Payload;
        f.value = QStringLiteral("超过 %1 帧的展示上限，概览条仍覆盖全部").arg(kMaxFrameNodes);
        out->root.children.append(f);
    }

    out->root.children.append({ QStringLiteral("汇总"), 0, size,
                                QStringLiteral("%1 帧 × %2 B = %3 B · 文件 %4 B")
                                        .arg(frames).arg(frameSize).arg(expectedTotal).arg(size),
                                Class::Struct });
    return true;
}

} // namespace binview
