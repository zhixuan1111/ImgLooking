#include "h264.h"

#include "yuv.h"

// vendor 静态库（libde265 1.1.3，LGPL-3.0）：H.265 软解，不依赖系统 HEVC 扩展
#include "libde265/de265.h"

#include <QFileInfo>

#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
// MFTEnumEx / 异步 MFT 等需要 Win7+ 的声明（旧 MinGW 头默认 WINVER 偏低）
#ifndef WINVER
#define WINVER 0x0601
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <windows.h>
#include <objbase.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfobjects.h>
#endif

namespace h264
{

// ---------------------------------------------------------------------------
// Annex-B 解析
// ---------------------------------------------------------------------------

namespace
{

struct Nal
{
    int offset = 0; // 起始码之后第一个字节
    int length = 0; // 不含起始码
    int type = 0;   // 按本模块 Kind 解析出的类型（由调用方解，这里存原始首字节方便）
    int raw0 = 0;   // 首字节原值
};

// 扫描全部起始码（00 00 01，兼容 00 00 00 01），切出 NAL 列表
QVector<Nal> parseNals(const QByteArray &d)
{
    QVector<Nal> out;
    const int n = d.size();
    int i = 0;
    while (i < n - 2 && !(uchar(d[i]) == 0 && uchar(d[i + 1]) == 0 && uchar(d[i + 2]) == 1))
        ++i;
    if (i >= n - 2)
        return out; // 没有起始码，不是 Annex-B

    int pos = i + 3; // 第一个 NAL 的数据起点
    while (pos < n)
    {
        // 找下一个 00 00 01
        int next = -1;
        int k = pos;
        while (k < n - 2)
        {
            if (uchar(d[k]) == 0 && uchar(d[k + 1]) == 0 && uchar(d[k + 2]) == 1)
            {
                next = k;
                break;
            }
            ++k;
        }
        int end = next < 0 ? n : next;
        // 4 字节起始码的前导 0 算下一段的，不算本 NAL 的负载
        if (next > 0 && uchar(d[next - 1]) == 0)
            --end;
        if (end > pos)
        {
            Nal nal;
            nal.offset = pos;
            nal.length = end - pos;
            nal.raw0 = uchar(d[pos]);
            out.append(nal);
        }
        if (next < 0)
            break;
        pos = next + 3;
    }
    return out;
}

int nalType(const Nal &nal, Kind kind)
{
    const int b0 = nal.raw0;
    return kind == Kind::H264 ? (b0 & 0x1F) : ((b0 >> 1) & 0x3F);
}

// 带上 4 字节起始码写出一个完整 NAL
QByteArray nalUnit(const QByteArray &d, const Nal &nal)
{
    QByteArray unit;
    unit.reserve(nal.length + 4);
    unit.append(QByteArray("\x00\x00\x00\x01", 4));
    unit.append(d.constData() + nal.offset, nal.length);
    return unit;
}

bool isParamSet(int t, Kind kind)
{
    return kind == Kind::H264 ? (t == 7 || t == 8)               // SPS / PPS
                              : (t == 32 || t == 33 || t == 34); // VPS / SPS / PPS
}

bool isIdrSlice(int t, Kind kind)
{
    // 264: IDR；265: IDR_W_RADL(19) / IDR_N_LP(20) / CRA(21) / BLA(22,23)
    // —— x265 的非首关键帧常编码为 CRA，同样是可独立解码的 I 帧
    return kind == Kind::H264 ? t == 5 : (t >= 19 && t <= 23);
}

// 归属帧但不参与解码锚定的 NAL：SEI / AUD / 填充
bool isAncillary(int t, Kind kind)
{
    return kind == Kind::H264 ? (t == 6 || t == 9 || t == 12)
                              : (t == 35 || t == 39 || t == 40 || t == 41);
}

// ---------------------------------------------------------------------------
// 码流头解析：SPS（宽高裁剪 / Profile / Level）+ PPS（初始 QP）+ I slice 头（QP）。
// 编码宽高按宏块/CTB 对齐（如 1080 → 1088），解码器按编码尺寸输出，
// 底部/右侧多出来的行是填充（表现为绿边），必须按 SPS 的裁剪窗口裁掉。
// ---------------------------------------------------------------------------

struct SpsInfo
{
    bool ok = false;
    int w = 0, h = 0;
    int profile = -1, level = -1;
    int chroma = 1;
    // I slice 头解析需要的字段
    int log2MaxFrameNum = 4;      // 264
    int pocType = 0;              // 264
    int deltaPocAlwaysZero = 1;   // 264
    int log2MaxPocLsb = 4;        // 264/265
    bool frameMbsOnly = true;     // 264
    bool separateColour = false;  // 264 高档 / 265
    int numShortTermRps = 0;      // 265
    bool saoEnabled = false;      // 265
    bool longTermRefPics = false; // 265
    bool temporalMvp = false;     // 265
};

struct PpsInfo
{
    bool ok = false;
    int qpInit = 26;                     // 264: 26 + pic_init_qp_minus26；265: 26 + init_qp_minus26
    bool redundantPicCntPresent = false; // 264
    bool bottomFieldPicOrder = false;    // 264: bottom_field_pic_order_in_frame_present
    bool outputFlagPresent = false;      // 265
    int extraSliceBits = 0;              // 265
};

// RBSP 去除 emulation prevention 字节（00 00 03 → 00 00）
QByteArray stripEmulation(const uchar *p, int len)
{
    QByteArray out;
    out.reserve(len);
    for (int i = 0; i < len; ++i)
    {
        if (i >= 2 && p[i] == 3 && p[i - 1] == 0 && p[i - 2] == 0)
            continue;
        out.append(char(p[i]));
    }
    return out;
}

struct BitReader
{
    const uchar *p = nullptr;
    int nBits = 0;
    int pos = 0;
    bool ok = true;

    UINT u(int n)
    {
        UINT v = 0;
        for (int i = 0; i < n; ++i)
        {
            if (pos >= nBits)
            {
                ok = false;
                return 0;
            }
            v = (v << 1) | UINT((p[pos >> 3] >> (7 - (pos & 7))) & 1);
            ++pos;
        }
        return v;
    }
    UINT ue()
    {
        int zeros = 0;
        while (ok && u(1) == 0)
        {
            if (++zeros > 32)
            {
                ok = false;
                return 0;
            }
        }
        if (!ok)
            return 0;
        return zeros == 0 ? 0 : (UINT(1) << zeros) - 1 + u(zeros);
    }
    int se()
    {
        const UINT k = ue();
        const int v = int((k + 1) / 2);
        return (k & 1) ? v : -v;
    }
};

// 解析 SPS：显示宽高（裁剪后）+ Profile/Level + slice 头解析所需标志位
bool parseSps(const QByteArray &frame, Kind kind, SpsInfo *out)
{
    const QVector<Nal> nals = parseNals(frame);
    const int spsType = kind == Kind::H264 ? 7 : 33;
    for (const Nal &nal : nals)
    {
        if (nalType(nal, kind) != spsType)
            continue;
        const int hdr = kind == Kind::H264 ? 1 : 2; // NAL 头字节数
        if (nal.length <= hdr)
            continue;
        const QByteArray rbsp =
            stripEmulation(reinterpret_cast<const uchar *>(frame.constData()) + nal.offset + hdr,
                           nal.length - hdr);
        BitReader r{reinterpret_cast<const uchar *>(rbsp.constData()), rbsp.size() * 8};
        int w = 0, h = 0;
        SpsInfo s;

        if (kind == Kind::H264)
        {
            const UINT profile = r.u(8);
            r.u(8); // constraint flags
            s.level = int(r.u(8));
            s.profile = int(profile);
            r.ue(); // seq_parameter_set_id
            int chroma = 1;
            if (profile == 100 || profile == 110 || profile == 122 || profile == 244 ||
                profile == 44 || profile == 83 || profile == 86 || profile == 118 ||
                profile == 128 || profile == 138 || profile == 139 || profile == 134 ||
                profile == 135)
            {
                chroma = int(r.ue());
                if (chroma == 3)
                    r.u(1); // separate_colour_plane_flag
                r.ue();     // bit_depth_luma_minus8
                r.ue();     // bit_depth_chroma_minus8
                r.u(1);     // qpprime_y_zero_transform_bypass_flag
                if (r.u(1))
                { // seq_scaling_matrix_present
                    const int lists = chroma != 3 ? 8 : 12;
                    for (int i = 0; i < lists && r.ok; ++i)
                    {
                        if (!r.u(1))
                            continue; // seq_scaling_list_present
                        const int size = i < 6 ? 16 : 64;
                        int last = 8, next = 8;
                        for (int j = 0; j < size && r.ok; ++j)
                        {
                            if (next != 0)
                            {
                                next = (last + r.se() + 256) % 256;
                                if (next != 0)
                                    last = next;
                            }
                        }
                    }
                }
            }
            s.log2MaxFrameNum = int(r.ue()) + 4;
            const UINT pocType = r.ue();
            s.pocType = int(pocType);
            if (pocType == 0)
            {
                s.log2MaxPocLsb = int(r.ue()) + 4;
            }
            else if (pocType == 1)
            {
                s.deltaPocAlwaysZero = int(r.u(1));
                r.se();
                r.se();
                const UINT n = r.ue();
                for (UINT i = 0; i < n && r.ok; ++i)
                    r.se();
            }
            // pocType == 2：没有附加字段
            r.ue();                 // max_num_ref_frames
            r.u(1);                 // gaps_in_frame_num
            const UINT pw = r.ue(); // pic_width_in_mbs_minus1
            const UINT ph = r.ue(); // pic_height_in_map_units_minus1
            const UINT frameOnly = r.u(1);
            if (!frameOnly)
                r.u(1); // mb_adaptive_frame_field
            r.u(1);     // direct_8x8_inference
            int cl = 0, cr = 0, ct = 0, cb = 0;
            if (r.u(1))
            { // frame_cropping_flag
                cl = int(r.ue());
                cr = int(r.ue());
                ct = int(r.ue());
                cb = int(r.ue());
            }
            if (!r.ok)
                continue;
            w = int((pw + 1) * 16);
            h = int((2 - int(frameOnly)) * (ph + 1) * 16);
            if (cl || cr || ct || cb)
            {
                // CropUnitX/Y 按 7.4.2.1.1 由色度格式与帧/场编码决定
                int ux = 1, uy = 2 - int(frameOnly);
                switch (chroma)
                {
                case 1:
                    ux = 2;
                    uy = 2 * (2 - int(frameOnly));
                    break; // 4:2:0
                case 2:
                    ux = 2;
                    uy = 2 - int(frameOnly);
                    break; // 4:2:2
                case 3:
                    ux = 1;
                    uy = 2 - int(frameOnly);
                    break; // 4:4:4
                default:
                    break; // 0: 单色
                }
                w -= (cl + cr) * ux;
                h -= (ct + cb) * uy;
            }
            s.frameMbsOnly = frameOnly != 0;
            s.chroma = chroma;
        }
        else
        {
            // H.265：profile_tier_level 只有 Main(1)/Main10(2) 按标准固定布局跳过，
            // 其它 profile 的附加字段布局不同，宁可不裁也不裁错
            r.u(4);                               // sps_video_parameter_set_id
            const UINT maxSubLayers = r.u(3) + 1; // sps_max_sub_layers_minus1 + 1
            r.u(1);                               // temporal_id_nesting
            r.u(2);                               // general_profile_space
            r.u(1);                               // general_tier_flag
            const UINT pidc = r.u(5);
            s.profile = int(pidc);
            r.u(32);               // compatibility flags
            r.u(1);                // progressive_source
            r.u(1);                // interlaced_source
            r.u(1);                // non_packed
            r.u(1);                // frame_only
            r.u(43);               // reserved zero bits
            r.u(1);                // inbld / reserved
            s.level = int(r.u(8)); // general_level_idc
            if (pidc != 1 && pidc != 2)
                continue;
            r.ue(); // sps_seq_parameter_set_id
            const UINT chroma = r.ue();
            s.chroma = int(chroma);
            if (chroma == 3)
                r.u(1);
            const UINT pw = r.ue(); // pic_width_in_luma_samples
            const UINT ph = r.ue(); // pic_height_in_luma_samples
            int cl = 0, cr = 0, ct = 0, cb = 0;
            if (r.u(1))
            { // conformance_window_flag
                cl = int(r.ue());
                cr = int(r.ue());
                ct = int(r.ue());
                cb = int(r.ue());
            }
            if (!r.ok || chroma > 3)
                continue;
            w = int(pw);
            h = int(ph);
            if (cl || cr || ct || cb)
            {
                const int ux = (chroma == 0 || chroma == 3) ? 1 : 2;
                const int uy = (chroma == 0 || chroma == 2) ? 1 : 2;
                w -= (cl + cr) * ux;
                h -= (ct + cb) * uy;
            }
            // ---- slice 头解析要用的后续字段 ----
            r.ue(); // bit_depth_luma_minus8
            r.ue(); // bit_depth_chroma_minus8
            s.log2MaxPocLsb = int(r.ue()) + 4;
            const UINT subLayerOrdering = r.u(1);
            // present=1 时每组都要读，共 maxSubLayers 组；=0 时只读第一组
            const UINT groups = subLayerOrdering ? maxSubLayers : 1;
            for (UINT i = 0; i < groups && r.ok; ++i)
            {
                r.ue(); // sps_max_dec_pic_buffering_minus1
                r.ue(); // sps_max_num_reorder_pics
                r.ue(); // sps_max_latency_increase_plus1
            }
            r.ue(); // log2_min_luma_coding_block_size_minus3
            r.ue(); // log2_diff_max_min_luma_coding_block_size
            r.ue(); // log2_min_luma_transform_block_size_minus2
            r.ue(); // log2_diff_max_min_luma_transform_block_size
            r.ue(); // max_transform_hierarchy_depth_inter
            r.ue(); // max_transform_hierarchy_depth_intra
            if (r.u(1))
            {               // scaling_list_enabled_flag
                if (r.u(1)) // sps_scaling_list_data_present（列表数据布局复杂，放弃 QP）
                    continue;
            }
            r.u(1); // amp_enabled_flag
            s.saoEnabled = r.u(1) != 0;
            if (r.u(1))
            {           // pcm_enabled_flag
                r.u(4); // pcm_sample_bit_depth_luma_minus1
                r.u(4); // pcm_sample_bit_depth_chroma_minus1
                r.ue(); // log2_min_pcm_luma_coding_block_size_minus3
                r.ue(); // log2_diff_max_min_pcm_luma_coding_block_size
                r.u(1); // pcm_loop_filter_disabled_flag
            }
            s.numShortTermRps = int(r.ue());
            s.longTermRefPics = r.u(1) != 0;
            s.temporalMvp = r.u(1) != 0;
            s.separateColour = chroma == 3;
        }
        if (r.ok && w > 0 && h > 0)
        {
            s.w = w;
            s.h = h;
            s.ok = true;
            *out = s;
            return true;
        }
    }
    return false;
}

// 兼容旧调用：只取显示宽高
bool spsDisplaySize(const QByteArray &frame, Kind kind, int *outW, int *outH)
{
    SpsInfo s;
    if (!parseSps(frame, kind, &s))
        return false;
    *outW = s.w;
    *outH = s.h;
    return true;
}

// 解析 PPS：初始 QP 与 slice 头相关开关
bool parsePps(const QByteArray &frame, Kind kind, PpsInfo *out)
{
    const QVector<Nal> nals = parseNals(frame);
    const int ppsType = kind == Kind::H264 ? 8 : 34;
    for (const Nal &nal : nals)
    {
        if (nalType(nal, kind) != ppsType)
            continue;
        const int hdr = kind == Kind::H264 ? 1 : 2;
        if (nal.length <= hdr)
            continue;
        const QByteArray rbsp =
            stripEmulation(reinterpret_cast<const uchar *>(frame.constData()) + nal.offset + hdr,
                           nal.length - hdr);
        BitReader r{reinterpret_cast<const uchar *>(rbsp.constData()), rbsp.size() * 8};
        PpsInfo p;
        if (kind == Kind::H264)
        {
            r.ue(); // pic_parameter_set_id
            r.ue(); // seq_parameter_set_id
            r.u(1); // entropy_coding_mode_flag
            p.bottomFieldPicOrder = r.u(1) != 0;
            if (r.ue() != 0)
                continue;                // num_slice_groups_minus1 != 0：FMO 极罕见，放弃 QP
            r.ue();                      // num_ref_idx_l0_default_active_minus1
            r.ue();                      // num_ref_idx_l1_default_active_minus1
            r.u(1);                      // weighted_pred_flag
            r.u(2);                      // weighted_bipred_idc
            p.qpInit = 26 + int(r.se()); // pic_init_qp_minus26
            r.se();                      // pic_init_qs_minus26
            r.se();                      // chroma_qp_index_offset
            r.u(1);                      // deblocking_filter_control_present_flag
            r.u(1);                      // constrained_intra_pred_flag
            p.redundantPicCntPresent = r.u(1) != 0;
        }
        else
        {
            r.ue(); // pps_pic_parameter_set_id
            r.ue(); // pps_seq_parameter_set_id
            r.u(1); // dependent_slice_segments_enabled_flag
            p.outputFlagPresent = r.u(1) != 0;
            p.extraSliceBits = int(r.u(3));
            r.u(1);                      // sign_data_hiding_flag
            r.u(1);                      // cabac_init_present_flag
            r.ue();                      // num_ref_idx_l0_default_active_minus1
            r.ue();                      // num_ref_idx_l1_default_active_minus1
            p.qpInit = 26 + int(r.se()); // init_qp_minus26
        }
        if (!r.ok)
            continue;
        p.ok = true;
        *out = p;
        return true;
    }
    return false;
}

// 从首个 I slice 头解析量化参数 slice_qp_delta，结合 PPS 初始 QP 得到最终 QP
int parseSliceQp(const QByteArray &frame, Kind kind, const SpsInfo &sps, const PpsInfo &pps)
{
    if (!pps.ok)
        return -1;
    const QVector<Nal> nals = parseNals(frame);
    for (const Nal &nal : nals)
    {
        const int t = nalType(nal, kind);
        if (!isIdrSlice(t, kind))
            continue;
        const int hdr = kind == Kind::H264 ? 1 : 2;
        if (nal.length <= hdr)
            continue;
        const QByteArray rbsp =
            stripEmulation(reinterpret_cast<const uchar *>(frame.constData()) + nal.offset + hdr,
                           nal.length - hdr);
        BitReader r{reinterpret_cast<const uchar *>(rbsp.constData()), rbsp.size() * 8};
        int qpDelta = -999;

        if (kind == Kind::H264)
        {
            r.ue(); // first_mb_in_slice
            const UINT sliceType = r.ue();
            if (sliceType % 5 != 2)
                continue; // 不是 I slice
            r.ue();       // pps id
            if (sps.separateColour)
                r.u(2);               // colour_plane_id
            r.u(sps.log2MaxFrameNum); // frame_num
            if (!sps.frameMbsOnly)
                r.u(1); // field_pic_flag
            if (t == 5)
                r.ue(); // idr_pic_id
            if (sps.pocType == 0)
            {
                r.u(sps.log2MaxPocLsb); // pic_order_cnt_lsb
                if (pps.bottomFieldPicOrder && sps.frameMbsOnly)
                    r.se(); // delta_pic_order_bottom（仅帧图时无条件存在）
            }
            else if (sps.pocType == 1)
            {
                if (!sps.deltaPocAlwaysZero)
                    r.u(sps.log2MaxPocLsb);
                if (pps.bottomFieldPicOrder && sps.frameMbsOnly)
                    r.se(); // delta_pic_order_bottom
            }
            // pocType == 2：无附加字段
            if (t == 5)
            {
                r.u(1); // no_output_of_prior_pics_flag
                r.u(1); // long_term_reference_flag
            }
            else
            {
                r.u(1); // adaptive_ref_pic_marking_mode_flag（I 帧无列表重排）
            }
            if (pps.redundantPicCntPresent)
                r.ue();            // redundant_pic_cnt
            qpDelta = int(r.se()); // slice_qp_delta
        }
        else
        {
            const UINT firstSeg = r.u(1);
            if (t >= 16 && t <= 23)
                r.u(1); // no_output_of_prior_pics_flag
            r.ue();     // slice_pic_parameter_set_id
            if (!firstSeg)
                continue;            // 非:first slice 依赖地址字段，这里只处理常规情形
            r.u(pps.extraSliceBits); // slice_reserved_flag
            const UINT sliceType = r.ue();
            if (sliceType != 2)
                continue; // 不是 I slice
            if (pps.outputFlagPresent)
                r.u(1); // pic_output_flag
            if (sps.separateColour)
                r.u(2); // colour_plane_id
            if (t != 19 && t != 20)
            {                           // 非 IDR（如 CRA）才有 POC/RPS 字段
                r.u(sps.log2MaxPocLsb); // slice_pic_order_cnt_lsb
                if (r.u(1))
                { // short_term_ref_pic_set_sps_flag
                    if (sps.numShortTermRps > 1)
                        r.ue(); // short_term_ref_pic_set_idx
                }
                else
                {
                    // 内联 st_ref_pic_set(numShortTermRps)：
                    // idx != 0 时可能有预测标志，预测路径复杂，放弃
                    if (sps.numShortTermRps != 0 && r.u(1))
                        continue;
                    const UINT nNeg = r.ue();
                    const UINT nPos = r.ue();
                    if (nNeg > 32 || nPos > 32)
                        continue;
                    for (UINT i = 0; i < nNeg && r.ok; ++i)
                    {
                        r.ue(); // delta_poc_s0_minus1
                        r.u(1); // used_by_curr_pic_s0_flag
                    }
                    for (UINT i = 0; i < nPos && r.ok; ++i)
                    {
                        r.ue(); // delta_poc_s1_minus1
                        r.u(1); // used_by_curr_pic_s1_flag
                    }
                }
                if (sps.longTermRefPics)
                    continue; // 长期参考图字段布局复杂，放弃
                if (sps.temporalMvp)
                    r.u(1); // slice_temporal_mvp_enabled_flag
            }
            if (sps.saoEnabled)
            {
                r.u(1); // slice_sao_luma_flag
                if (sps.chroma != 0)
                    r.u(1); // slice_sao_chroma_flag
            }
            qpDelta = int(r.se()); // slice_qp_delta
        }
        if (!r.ok || qpDelta == -999)
            continue;
        const int qp = pps.qpInit + qpDelta;
        return qp < 0 ? 0 : (qp > 51 ? 51 : qp);
    }
    return -1;
}

#ifdef Q_OS_WIN

QString hevcMissingError()
{
    return QStringLiteral("NEED_HEVC_EXT:未找到 HEVC 解码器，请安装系统「HEVC 视频扩展」");
}

// MF 运行时守卫：每次解码调用独立的 COM/MF 初始化（加载发生在工作线程）
class MfRuntime
{
public:
    MfRuntime()
    {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (hr == RPC_E_CHANGED_MODE)
            m_co = false; // 线程已按其它模式初始化过，直接用，不反初始化
        else
            m_co = SUCCEEDED(hr);
        m_mf = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    }
    ~MfRuntime()
    {
        if (m_mf)
            MFShutdown();
        if (m_co)
            CoUninitialize();
    }
    bool ok() const
    {
        return m_mf;
    }

private:
    bool m_co = false;
    bool m_mf = false;
};

// 把输出样本里的 NV12 拷成紧密排列的字节（显示区域裁剪 + 优先 2D 布局）
// codedH：编码行数（宏块对齐，可能大于 dispH）；UV 平面从 codedH 行之后开始
QByteArray sampleToNv12(IMFSample *sample, int dispW, int dispH, int codedH, int strideHint)
{
    const int yBytes = dispW * dispH;
    const int uvBytes = dispW * (dispH / 2);
    QByteArray packed;
    packed.resize(yBytes + uvBytes);

    IMFMediaBuffer *mb = nullptr;
    if (FAILED(sample->GetBufferByIndex(0, &mb)))
        return QByteArray();
    QByteArray result;

    auto copyRows = [&](const BYTE *base, LONG stride)
    {
        if (stride <= 0)
            return false;
        for (int r = 0; r < dispH; ++r)
            memcpy(packed.data() + r * dispW, base + qint64(r) * stride, dispW);
        const BYTE *uv = base + qint64(stride) * codedH;
        BYTE *dst = reinterpret_cast<BYTE *>(packed.data()) + yBytes;
        for (int r = 0; r < dispH / 2; ++r)
            memcpy(dst + r * dispW, uv + qint64(r) * stride, dispW);
        return true;
    };

    IMF2DBuffer *b2 = nullptr;
    if (SUCCEEDED(mb->QueryInterface(IID_IMF2DBuffer, reinterpret_cast<void **>(&b2))))
    {
        BYTE *base = nullptr;
        LONG stride = 0;
        if (SUCCEEDED(b2->Lock2D(&base, &stride)) && copyRows(base, stride))
            result = packed;
        else if (strideHint > 0)
            result = QByteArray(); // Lock2D 失败，走下面的线性回退
        if (base)
            b2->Unlock2D();
        b2->Release();
    }
    if (result.isEmpty() && strideHint > 0)
    {
        BYTE *p = nullptr;
        DWORD maxLen = 0, curLen = 0;
        if (SUCCEEDED(mb->Lock(&p, &maxLen, &curLen)))
        {
            // 线性布局：Y 平面 codedH 行 + UV 平面（行距 strideHint）
            if (copyRows(p, strideHint))
                result = packed;
            mb->Unlock();
        }
    }
    mb->Release();
    return result;
}

QImage decodeImpl(const QByteArray &frame, Kind kind, QString *error)
{
    const GUID &inSub = kind == Kind::H264 ? MFVideoFormat_H264 : MFVideoFormat_HEVC;

    // 按输入/输出类型枚举解码器，不写死 CLSID：
    // H.264 软解 MFT 系统自带；HEVC 的 MFT 随「HEVC 视频扩展」安装
    MFT_REGISTER_TYPE_INFO inInfo{MFMediaType_Video, inSub};
    MFT_REGISTER_TYPE_INFO outInfo{MFMediaType_Video, MFVideoFormat_NV12};
    IMFActivate **acts = nullptr;
    UINT32 count = 0;
    if (FAILED(MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER, MFT_ENUM_FLAG_SYNCMFT, &inInfo, &outInfo,
                         &acts, &count)) ||
        count == 0)
    {
        if (error)
            *error = kind == Kind::H265 ? hevcMissingError()
                                        : QStringLiteral("系统中没有可用的 H.264 解码器");
        return QImage();
    }

    IMFTransform *tr = nullptr;
    for (UINT32 i = 0; i < count && !tr; ++i)
        acts[i]->ActivateObject(IID_IMFTransform, reinterpret_cast<void **>(&tr));
    for (UINT32 i = 0; i < count; ++i)
        acts[i]->Release();
    CoTaskMemFree(acts);
    if (!tr)
    {
        if (error)
            *error = kind == Kind::H265 ? hevcMissingError()
                                        : QStringLiteral("无法创建 H.264 解码器实例");
        return QImage();
    }

    auto fail = [&](const QString &msg)
    {
        tr->Release();
        if (error && error->isEmpty())
            *error = msg;
        return QImage();
    };

    // 输入媒体类型：只声明大类与子类，宽高由解码器从码流里自己读
    IMFMediaType *inType = nullptr;
    if (FAILED(MFCreateMediaType(&inType)))
        return fail(QStringLiteral("MF 媒体类型创建失败"));
    inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    inType->SetGUID(MF_MT_SUBTYPE, inSub);
    const HRESULT inHr = tr->SetInputType(0, inType, 0);
    inType->Release();
    if (FAILED(inHr))
    {
        return fail(
            kind == Kind::H265
                ? hevcMissingError()
                : QStringLiteral("解码器不接受输入（0x%1）").arg(uint(inHr), 8, 16, QChar('0')));
    }

    // 输出类型：枚举可用项选 NV12
    bool outSet = false;
    for (DWORD i = 0; i < 16 && !outSet; ++i)
    {
        IMFMediaType *ot = nullptr;
        if (FAILED(tr->GetOutputAvailableType(0, i, &ot)))
            break;
        GUID st{};
        ot->GetGUID(MF_MT_SUBTYPE, &st);
        if (st == MFVideoFormat_NV12)
            outSet = SUCCEEDED(tr->SetOutputType(0, ot, 0));
        ot->Release();
    }
    if (!outSet)
        return fail(QStringLiteral("解码器不支持 NV12 输出"));

    // 真实显示宽高从 SPS 裁剪窗口解析（编码宽高是宏块/CTB 对齐的，
    // 如 1080 → 1088，解码器按编码尺寸输出，直接用会多出绿边）
    int spsW = 0, spsH = 0;
    const bool haveSps = spsDisplaySize(frame, kind, &spsW, &spsH);

    int dispW = 0, dispH = 0, codedH = 0, stride = 0;
    auto readGeometry = [&]
    {
        IMFMediaType *ct = nullptr;
        if (FAILED(tr->GetOutputCurrentType(0, &ct)))
            return;
        UINT64 fs = 0;
        if (SUCCEEDED(ct->GetUINT64(MF_MT_FRAME_SIZE, &fs)))
        {
            dispW = int(UINT32(fs >> 32));
            dispH = int(UINT32(fs));
        }
        codedH = dispH; // 编码行数
        UINT32 s = 0;
        if (SUCCEEDED(ct->GetUINT32(MF_MT_DEFAULT_STRIDE, &s)))
            stride = int(s);
        ct->Release();
        // 用 SPS 的显示宽高裁掉对齐填充
        if (haveSps && spsW > 0 && spsH > 0 && spsW <= dispW && spsH <= codedH)
        {
            dispW = spsW;
            dispH = spsH;
        }
    };

    auto feed = [&](qint64 time100ns) -> HRESULT
    {
        IMFSample *s = nullptr;
        IMFMediaBuffer *b = nullptr;
        if (FAILED(MFCreateSample(&s)) || FAILED(MFCreateMemoryBuffer(DWORD(frame.size()), &b)))
        {
            if (s)
                s->Release();
            return E_OUTOFMEMORY;
        }
        BYTE *p = nullptr;
        if (SUCCEEDED(b->Lock(&p, nullptr, nullptr)))
        {
            memcpy(p, frame.constData(), size_t(frame.size()));
            b->Unlock();
        }
        b->SetCurrentLength(DWORD(frame.size()));
        s->AddBuffer(b);
        b->Release();
        s->SetSampleTime(time100ns);
        s->SetSampleDuration(333667);
        const HRESULT hr = tr->ProcessInput(0, s, 0);
        s->Release();
        return hr;
    };

    QImage result;

    // 流通知：部分解码 MFT 不收到 START_OF_STREAM 就不产出
    tr->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    tr->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);

    // 同一帧最多喂 4 次：有的解码器要凑够内部延迟才出图；
    // IDR 可独立解码，重复喂没有副作用（时间戳递增避免被当成重复帧）
    for (int round = 0; round < 4 && result.isNull(); ++round)
    {
        if (FAILED(feed(qint64(round) * 10000000)))
            return fail(QStringLiteral("解码器拒绝输入数据"));
    }
    // 喂完即收尾：让解码器把内部缓冲的帧全部吐出来
    tr->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);

    for (int guard = 0; guard < 24 && result.isNull(); ++guard)
    {
        MFT_OUTPUT_STREAM_INFO si{};
        tr->GetOutputStreamInfo(0, &si);
        IMFSample *os = nullptr;
        MFT_OUTPUT_DATA_BUFFER odb{};
        odb.dwStreamID = 0;
        if (!(si.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES))
        {
            if (FAILED(MFCreateSample(&os)))
                break;
            IMFMediaBuffer *ob = nullptr;
            MFCreateMemoryBuffer(si.cbSize ? si.cbSize : DWORD(dispW * dispH * 2), &ob);
            os->AddBuffer(ob);
            ob->Release();
            odb.pSample = os;
        }
        DWORD flags = 0;
        const HRESULT orv = tr->ProcessOutput(0, 1, &odb, &flags);
        IMFSample *got = odb.pSample;
        if (orv == MF_E_TRANSFORM_STREAM_CHANGE)
        {
            // 解码器从码流里读到了真实宽高，重新协商输出类型
            if (got)
                got->Release();
            bool reSet = false;
            for (DWORD i = 0; i < 16 && !reSet; ++i)
            {
                IMFMediaType *ot = nullptr;
                if (FAILED(tr->GetOutputAvailableType(0, i, &ot)))
                    break;
                GUID st{};
                ot->GetGUID(MF_MT_SUBTYPE, &st);
                if (st == MFVideoFormat_NV12)
                    reSet = SUCCEEDED(tr->SetOutputType(0, ot, 0));
                ot->Release();
            }
            readGeometry();
            continue;
        }
        if (orv == MF_E_TRANSFORM_NEED_MORE_INPUT)
        {
            if (got)
                got->Release();
            break; // drain 之后没有更多输入也没有输出了
        }
        if (FAILED(orv))
        {
            if (got)
                got->Release();
            return fail(QStringLiteral("解码失败（0x%1）").arg(uint(orv), 8, 16, QChar('0')));
        }
        if (got && dispW > 0 && dispH > 0)
        {
            const QByteArray nv12 = sampleToNv12(got, dispW, dispH, codedH > 0 ? codedH : dispH,
                                                 stride > 0 ? stride : dispW);
            if (!nv12.isEmpty())
            {
                yuv::Frame f;
                f.data = nv12;
                f.width = dispW;
                f.height = dispH;
                f.fmt = yuv::format(QStringLiteral("NV12"));
                f.matrix = QStringLiteral("auto");
                f.fullRange = false;
                result = f.toImage();
            }
        }
        if (got)
            got->Release();
    }

    tr->Release();
    if (result.isNull() && error && error->isEmpty())
        *error = QStringLiteral("解码器没有产出图像（数据可能不是完整的 I 帧）");
    return result;
}

#endif // Q_OS_WIN

// ---------------------------------------------------------------------------
// H.265 软解（vendor/libde265）：全平台可用，不需要装「HEVC 视频扩展」。
// 输出宽高已按 SPS conformance window 裁剪，1920x1080 不会多出 8 行对齐填充。
// ---------------------------------------------------------------------------
QImage decodeH265Soft(const QByteArray &frame, QString *error, bool suppressFaulty,
                      bool lenientSps = false)
{
    auto fail = [&](const QString &msg)
    {
        if (error && error->isEmpty())
            *error = msg;
        return QImage();
    };

    de265_decoder_context *ctx = de265_new_decoder();
    if (!ctx)
        return fail(QStringLiteral("libde265 解码器创建失败"));

    // 鲁棒性两阶段：先屏蔽解码出错的图（宁缺毋滥，让上层换下一帧重试），
    // 全部帧都失败后再以宽松模式重试，尽力从受损流里抢出图像
    de265_set_parameter_bool(ctx, DE265_DECODER_PARAM_SUPPRESS_FAULTY_PICTURES,
                             suppressFaulty ? 1 : 0);
    // 宽松 SPS：部分非标准流的 SPS 中 VUI（宽高比/定时等展示提示，不参与像素
    // 解码）位错位或丢失，严格解析会整体拒绝 SPS（报 coded parameter out of
    // range）。开启后 VUI/扩展损坏就丢弃它们继续解，与宽容的码流分析器行为一致
    de265_set_parameter_bool(ctx, DE265_DECODER_PARAM_LENIENT_SPS_PARSING, lenientSps ? 1 : 0);

    // 推入整个 I 帧（自带 VPS/SPS/PPS），起始码解析由库内部完成
    de265_push_data(ctx, frame.constData(), frame.size(), 0, nullptr);
    de265_flush_data(ctx);

    QImage result;
    de265_error lastErr = DE265_OK;
    for (int round = 0; round < 64 && result.isNull(); ++round)
    {
        int more = 0;
        lastErr = de265_decode(ctx, &more);
        const de265_image *img = de265_get_next_picture(ctx);
        if (img)
        {
            const int w = de265_get_image_width(img, 0);
            const int h = de265_get_image_height(img, 0);
            if (w <= 0 || h <= 0 || de265_get_chroma_format(img) != de265_chroma_420)
            {
                de265_release_next_picture(ctx);
                de265_free_decoder(ctx);
                return fail(QStringLiteral("不支持的 H.265 格式（当前仅 8bit 4:2:0）"));
            }

            // Y/U/V 三个平面按行拷成 I420，交给既有 YUV 管线上色
            int ys = 0, cs = 0;
            const uchar *y = de265_get_image_plane(img, 0, &ys);
            const uchar *u = de265_get_image_plane(img, 1, &cs);
            const uchar *v = de265_get_image_plane(img, 2, nullptr);
            const int cw = w / 2, ch = h / 2;
            QByteArray i420(w * h + 2 * cw * ch, 0);
            for (int r = 0; r < h; ++r)
                memcpy(i420.data() + qint64(r) * w, y + qint64(r) * ys, w);
            uchar *up = reinterpret_cast<uchar *>(i420.data()) + w * h;
            uchar *vp = up + qint64(cw) * ch;
            for (int r = 0; r < ch; ++r)
            {
                memcpy(up + qint64(r) * cw, u + qint64(r) * cs, cw);
                memcpy(vp + qint64(r) * cw, v + qint64(r) * cs, cw);
            }
            de265_release_next_picture(ctx);

            yuv::Frame f;
            f.data = i420;
            f.width = w;
            f.height = h;
            f.fmt = yuv::format(QStringLiteral("I420"));
            f.matrix = QStringLiteral("auto"); // 与 MF 路径行为一致
            f.fullRange = false;
            result = f.toImage();
            if (result.isNull())
            {
                de265_free_decoder(ctx);
                return fail(QStringLiteral("H.265 帧转换 RGB 失败"));
            }
        }
        // 数据耗尽就停；出错但可能还有缓冲图像，继续走（round 上限兜底）
        if (!more)
            break;
    }

    de265_free_decoder(ctx);
    if (result.isNull() && error && error->isEmpty())
    {
        if (lastErr != DE265_OK)
            *error = QStringLiteral("H.265 解码失败：%1")
                         .arg(QString::fromLatin1(de265_get_error_text(lastErr)));
        else
            *error = QStringLiteral("解码器没有产出图像（数据可能不是完整的 I 帧）");
    }
    return result;
}

} // namespace

// ---------------------------------------------------------------------------
// 公开接口
// ---------------------------------------------------------------------------

QStringList extensions()
{
    return {QStringLiteral("264"),  QStringLiteral("265"),  QStringLiteral("h264"),
            QStringLiteral("h265"), QStringLiteral("hevc"), QStringLiteral("iframe")};
}

bool isAnnexBPath(const QString &path)
{
    return extensions().contains(QFileInfo(path).suffix().toLower());
}

Kind sniff(const QByteArray &data, bool *ok)
{
    if (ok)
        *ok = false;
    const QVector<Nal> nals = parseNals(data);
    int s264 = 0, s265 = 0;
    int seen = 0;
    for (const Nal &nal : nals)
    {
        if (++seen > 24)
            break;
        const int b0 = nal.raw0;
        if (b0 & 0x80)
            continue; // forbidden 位为 1，按哪种解释都不对，跳过
        const int t264 = b0 & 0x1F;
        const int t265 = (b0 >> 1) & 0x3F;
        // 264：单字节头。SPS/PPS 的类型值在 265 解释下是未定义/罕见类型，
        // 票数可以放心给高（264 裸 I 帧流必然带 SPS+PPS）
        switch (t264)
        {
        case 7:
            s264 += 4;
            break; // SPS
        case 8:
            s264 += 3;
            break; // PPS
        case 5:
            s264 += 1;
            break; // IDR
        default:
            break;
        }
        // 265：两字节头。参数集第二字节固定为 0x01（layer 0, tid+1），
        // 而 264 的 NAL 首字节 0x40~0x45 恰好对应罕见 slice 类型（如 0x41 的 P 帧），
        // 必须同时验第二字节才计分，否则 P 帧会被误判成 265 的 VPS
        const int b1 = nal.length >= 2 ? int(uchar(data.at(nal.offset + 1))) : -1;
        if (b1 == 0x01)
        {
            if (t265 == 33)
                s265 += 5; // SPS
            if (t265 == 34)
                s265 += 4; // PPS
            if (t265 == 32)
                s265 += 3; // VPS
            if (t265 == 19 || t265 == 20)
                s265 += 2; // IDR
        }
    }
    if (s264 == 0 && s265 == 0)
        return Kind::H264;
    if (ok)
        *ok = true;
    return s265 > s264 ? Kind::H265 : Kind::H264;
}

QVector<QByteArray> extractIDRFrames(const QByteArray &data, Kind kind)
{
    QVector<QByteArray> out;
    const QVector<Nal> nals = parseNals(data);
    QByteArray params; // 最近见过的参数集（VPS/SPS/PPS，带起始码）
    for (int idx = 0; idx < nals.size(); ++idx)
    {
        const Nal &nal = nals[idx];
        const int t = nalType(nal, kind);
        if (isParamSet(t, kind))
        {
            params.append(nalUnit(data, nal));
            continue;
        }
        if (!isIdrSlice(t, kind))
            continue; // P/B slice 等与图片查看无关，丢弃

        QByteArray frame = params + nalUnit(data, nal);
        // 归属同一访问单元的 NAL 跟进来：同类 slice（多 slice 图）、SEI/AUD/填充
        while (idx + 1 < nals.size())
        {
            const int tn = nalType(nals[idx + 1], kind);
            if (tn == t || isAncillary(tn, kind))
            {
                frame.append(nalUnit(data, nals[idx + 1]));
                ++idx;
            }
            else
            {
                break;
            }
        }
        out.append(frame);
    }
    return out;
}

QImage decodeFrame(const QByteArray &frameData, Kind kind, QString *error, bool lenient)
{
    if (error)
        error->clear();
    // H.265：vendor libde265 软解，零系统依赖；H.264：系统自带 Media Foundation。
    // lenient=false：解码出错的帧不出图（让上层换下一帧重试）；
    // lenient=true：允许输出带解码错误的图（尽力从受损流救出图像），
    //               仍失败时最后一搏：宽松 SPS 解析，救回 VUI 受损的非标准流
    if (kind == Kind::H265)
    {
        QImage img = decodeH265Soft(frameData, error, !lenient);
        if (!img.isNull())
            return img;
        if (!lenient)
            return QImage();
        error->clear();
        // IMGLOOK_STRICT_SPS=1：测试钩子，禁用宽松 SPS 兜底，验证严格路径确实失败
        if (qEnvironmentVariableIsSet("IMGLOOK_STRICT_SPS"))
            return QImage();
        return decodeH265Soft(frameData, error, false, true);
    }
#ifdef Q_OS_WIN
    MfRuntime rt;
    if (!rt.ok())
    {
        if (error)
            *error = QStringLiteral("Media Foundation 初始化失败");
        return QImage();
    }
    return decodeImpl(frameData, kind, error);
#else
    Q_UNUSED(frameData)
    if (error)
        *error = QStringLiteral("H.264 解码仅支持 Windows");
    return QImage();
#endif
}

FrameMeta parseFrameMeta(const QByteArray &frameData, Kind kind)
{
    FrameMeta m;
    m.frameBytes = frameData.size();
    m.nalCount = parseNals(frameData).size();
    SpsInfo sps;
    if (parseSps(frameData, kind, &sps))
    {
        m.profile = sps.profile;
        m.level = sps.level;
    }
    PpsInfo pps;
    if (parsePps(frameData, kind, &pps))
        m.qp = parseSliceQp(frameData, kind, sps, pps);
    return m;
}

} // namespace h264
