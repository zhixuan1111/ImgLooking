#pragma once

#include <QByteArray>
#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>

// H.264 / H.265 裸 I 帧（Annex-B 流）读取。
// 只解 IDR 帧：图片查看器的边界，不做完整视频播放。
// H.265 走内置 libde265 软解（vendor 静态库，零系统依赖）；
// H.264 走 Windows 自带的 Media Foundation 解码器 MFT。
namespace h264
{

enum class Kind
{
    H264,
    H265
};

// 264 / 265 / h264 / h265 / hevc / iframe
QStringList extensions();
bool isAnnexBPath(const QString &path);

// 内容嗅探：判断 Annex-B 流实际是 264 还是 265（.iframe 没有扩展名信息时用）。
// ok=false 表示内容也认不出来。
Kind sniff(const QByteArray &data, bool *ok);

// 抽取所有 IDR 帧：每个元素是可直接交给解码器的 Annex-B 数据
// （参数集 + IDR slice + 归属同帧的 SEI/AUD/多 slice）。
QVector<QByteArray> extractIDRFrames(const QByteArray &data, Kind kind);

// 码流元信息：从 VPS/SPS/PPS/I slice 头直接解析（不依赖解码器）。
// 字段解析不出来就保持 -1，展示时显示"—"。
struct FrameMeta
{
    int profile = -1;      // SPS profile_idc（264: 66/77/100…，265: 1/2…）
    int level = -1;        // SPS level_idc（264: 40/41/51…，265: 93/120…）
    int qp = -1;           // 首个 I slice 的量化参数（clamp 后的 0~51）
    int nalCount = 0;      // 本帧数据（含参数集）里的 NAL 单元总数
    qint64 frameBytes = 0; // 本帧 Annex-B 数据字节数
};

// 解析码流元信息（QP/Profile/Level/NAL 数），失败字段保持 -1，不会抛错
FrameMeta parseFrameMeta(const QByteArray &frameData, Kind kind);

// 解码一帧 Annex-B 数据，输出 RGB888 图像（YUV→RGB 走 yuv 模块的 NV12 路径）。
// 出错返回空图。lenient=false 时解码出错的帧不出图（调用方可换下一帧重试）；
// lenient=true 时允许输出带解码错误的图（受损流的最后兜底）。
QImage decodeFrame(const QByteArray &frameData, Kind kind, QString *error, bool lenient = false);

} // namespace h264
