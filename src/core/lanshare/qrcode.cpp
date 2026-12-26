#include "core/lanshare/qrcode.h"

#include <QPainter>

#include <algorithm>
#include <cmath>

namespace qrcode
{
namespace
{

struct VersionSpec
{
    int totalCodewords;
    int ecPerBlock;
    int blocks;
    int align; // 校正图形中心坐标（0 = 版本 1，无校正图形）
};

// 纠错等级 M（格式位 00），版本 1-6；Byte 模式容量 14-106 字节
constexpr VersionSpec kVersions[] = {
    {26, 10, 1, 0},   {44, 16, 1, 18},  {70, 26, 1, 22},
    {100, 18, 2, 26}, {134, 24, 2, 30}, {172, 16, 4, 34},
};
constexpr int kNumVersions = int(sizeof(kVersions) / sizeof(kVersions[0]));
constexpr int kQuietZone = 4;

quint8 gfMul(quint8 a, quint8 b)
{
    quint8 r = 0;
    while (b != 0)
    {
        if (b & 1)
            r ^= a;
        const bool hi = (a & 0x80) != 0;
        a = quint8(a << 1);
        if (hi)
            a ^= 0x1D; // GF(256)，本原多项式 x^8+x^4+x^3+x^2+1
        b >>= 1;
    }
    return r;
}

QVector<quint8> rsGenerator(int degree)
{
    QVector<quint8> g(1, 1);
    quint8 root = 1;
    for (int i = 0; i < degree; ++i)
    {
        QVector<quint8> next(g.size() + 1, 0);
        for (int j = 0; j < g.size(); ++j)
        {
            next[j] ^= g[j];
            next[j + 1] ^= gfMul(g[j], root);
        }
        g = next;
        root = gfMul(root, 2);
    }
    return g;
}

QVector<quint8> rsRemainder(const QVector<quint8> &data, const QVector<quint8> &gen)
{
    QVector<quint8> rem(gen.size() - 1, 0);
    for (const quint8 v : data)
    {
        const quint8 factor = v ^ rem.first();
        rem.removeFirst();
        rem.append(0);
        for (int i = 0; i < rem.size(); ++i)
            rem[i] ^= gfMul(gen[i + 1], factor);
    }
    return rem;
}

// 版本 1-6 的 Byte 模式位数：4 位模式 + 8 位计数 + 8*N 字节
int byteCapacity(int version)
{
    const VersionSpec &v = kVersions[version - 1];
    const int dataCw = v.totalCodewords - v.ecPerBlock * v.blocks;
    return (dataCw * 8 - 12) / 8;
}

QByteArray buildCodewords(const QByteArray &text, int version)
{
    const VersionSpec &spec = kVersions[version - 1];
    const int dataCw = spec.totalCodewords - spec.ecPerBlock * spec.blocks;
    const int totalBits = dataCw * 8;

    QVector<bool> bits;
    bits.reserve(totalBits);
    const auto appendBits = [&](quint32 value, int len)
    {
        for (int i = len - 1; i >= 0; --i)
            bits.append(((value >> i) & 1) != 0);
    };
    appendBits(0x4, 4); // Byte 模式
    appendBits(quint32(text.size()), 8);
    for (const char ch : text)
        appendBits(quint8(ch), 8);
    // 终止符（最多 4 位），再补到字节边界
    for (int i = 0; i < 4 && bits.size() < totalBits; ++i)
        bits.append(false);
    while (bits.size() % 8 != 0)
        bits.append(false);

    QVector<quint8> data;
    data.reserve(dataCw);
    for (int i = 0; i < bits.size(); i += 8)
    {
        quint8 b = 0;
        for (int k = 0; k < 8; ++k)
            b = quint8((b << 1) | (bits.at(i + k) ? 1 : 0));
        data.append(b);
    }
    quint8 pad = 0xEC;
    while (data.size() < dataCw)
    {
        data.append(pad);
        pad = (pad == 0xEC) ? 0x11 : 0xEC;
    }

    // 分块做 RS 纠错，再按 QR 规范交织数据与纠错码字
    const int shortData = dataCw / spec.blocks;
    const int longData = shortData + 1;
    const int numLong = dataCw % spec.blocks;
    const int numShort = spec.blocks - numLong;
    const QVector<quint8> gen = rsGenerator(spec.ecPerBlock);

    QVector<QVector<quint8>> dataBlocks;
    QVector<QVector<quint8>> ecBlocks;
    int off = 0;
    for (int b = 0; b < spec.blocks; ++b)
    {
        const int len = (b < numShort) ? shortData : longData;
        QVector<quint8> block(data.mid(off, len));
        off += len;
        dataBlocks.append(block);
        ecBlocks.append(rsRemainder(block, gen));
    }

    QByteArray out;
    out.reserve(spec.totalCodewords);
    for (int i = 0; i < longData; ++i)
        for (int b = 0; b < spec.blocks; ++b)
            if (i < dataBlocks.at(b).size())
                out.append(char(dataBlocks.at(b).at(i)));
    for (int i = 0; i < spec.ecPerBlock; ++i)
        for (int b = 0; b < spec.blocks; ++b)
            out.append(char(ecBlocks.at(b).at(i)));
    return out;
}

bool maskAt(int mask, int row, int col)
{
    switch (mask)
    {
    case 0:
        return (row + col) % 2 == 0;
    case 1:
        return row % 2 == 0;
    case 2:
        return col % 3 == 0;
    case 3:
        return (row + col) % 3 == 0;
    case 4:
        return (row / 2 + col / 3) % 2 == 0;
    case 5:
        return (row * col) % 2 + (row * col) % 3 == 0;
    case 6:
        return ((row * col) % 2 + (row * col) % 3) % 2 == 0;
    default:
        return ((row + col) % 2 + (row * col) % 3) % 2 == 0;
    }
}

quint16 formatBits(int mask)
{
    // 纠错等级 M 的格式位为 00
    const quint16 data = quint16(mask);
    quint16 rem = data;
    for (int i = 0; i < 10; ++i)
        rem = quint16((rem << 1) ^ ((rem >> 9) * 0x537));
    return quint16(((data << 10) | rem) ^ 0x5412);
}

void writeFormat(QVector<QVector<int>> &mat, int mask)
{
    const int s = mat.size();
    const quint16 bits = formatBits(mask);
    const auto bitAt = [&](int i) { return ((bits >> i) & 1) != 0; };
    // 第一份：左上定位图形周围（ISO/IEC 18004 图 25）
    for (int i = 0; i <= 5; ++i)
        mat[i][8] = bitAt(i) ? 1 : 0;
    mat[7][8] = bitAt(6) ? 1 : 0;
    mat[8][8] = bitAt(7) ? 1 : 0;
    mat[8][7] = bitAt(8) ? 1 : 0;
    for (int i = 9; i < 15; ++i)
        mat[8][14 - i] = bitAt(i) ? 1 : 0;

    // 第二份：右上（行 8）+ 左下（列 8），bit 0..7 在前、8..14 在后
    for (int i = 0; i < 8; ++i)
        mat[8][s - 1 - i] = bitAt(i) ? 1 : 0;
    for (int i = 8; i < 15; ++i)
        mat[s - 15 + i][8] = bitAt(i) ? 1 : 0;
    mat[s - 8][8] = 1; // 固定暗模块
}

int penalty(const QVector<QVector<int>> &mat)
{
    const int s = mat.size();
    int score = 0;

    // 规则 1：同色连续 >= 5
    const auto scanRuns = [&](auto get, int len)
    {
        for (int i = 0; i < len; ++i)
        {
            int runLen = 1;
            for (int j = 1; j < len; ++j)
            {
                if (get(i, j) == get(i, j - 1))
                    ++runLen;
                else
                {
                    if (runLen >= 5)
                        score += 3 + (runLen - 5);
                    runLen = 1;
                }
            }
            if (runLen >= 5)
                score += 3 + (runLen - 5);
        }
    };
    scanRuns([&](int r, int c) { return mat.at(r).at(c); }, s);
    scanRuns([&](int c, int r) { return mat.at(r).at(c); }, s);

    // 规则 2：2×2 同色块
    for (int r = 0; r + 1 < s; ++r)
        for (int c = 0; c + 1 < s; ++c)
        {
            const int v = mat.at(r).at(c);
            if (v == mat.at(r).at(c + 1) && v == mat.at(r + 1).at(c) &&
                v == mat.at(r + 1).at(c + 1))
                score += 3;
        }

    // 规则 3：类似定位图形的 1:1:3:1:1 序列（前后各 4 个浅色模块）
    static const QVector<int> pat1 = {1, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0};
    static const QVector<int> pat2 = {0, 0, 0, 0, 1, 0, 1, 1, 1, 0, 1};
    const auto matchAt = [&](const QVector<int> &pat, int start, auto get)
    {
        for (int k = 0; k < pat.size(); ++k)
            if (get(start + k) != pat.at(k))
                return false;
        return true;
    };
    for (int r = 0; r < s; ++r)
        for (int c = 0; c + 11 <= s; ++c)
        {
            if (matchAt(pat1, c, [&](int x) { return mat.at(r).at(x); }) ||
                matchAt(pat2, c, [&](int x) { return mat.at(r).at(x); }))
                score += 40;
        }
    for (int c = 0; c < s; ++c)
        for (int r = 0; r + 11 <= s; ++r)
        {
            if (matchAt(pat1, r, [&](int y) { return mat.at(y).at(c); }) ||
                matchAt(pat2, r, [&](int y) { return mat.at(y).at(c); }))
                score += 40;
        }

    // 规则 4：深色占比偏离 50%
    int dark = 0;
    for (const auto &row : mat)
        for (const int v : row)
            dark += v;
    score += 10 * (qAbs(dark * 20 - s * s * 10) / (s * s));
    return score;
}

} // namespace

QVector<QVector<bool>> encode(const QByteArray &text)
{
    if (text.isEmpty())
        return {};
    int version = 0;
    for (int v = 1; v <= kNumVersions; ++v)
    {
        if (text.size() <= byteCapacity(v))
        {
            version = v;
            break;
        }
    }
    if (version == 0)
        return {};

    const int s = 17 + 4 * version;
    QVector<QVector<int>> mat(s, QVector<int>(s, -1)); // -1 未定，0 浅，1 深
    QVector<QVector<bool>> func(s, QVector<bool>(s, false));
    const auto setFunc = [&](int r, int c, bool dark)
    {
        if (r < 0 || r >= s || c < 0 || c >= s)
            return;
        mat[r][c] = dark ? 1 : 0;
        func[r][c] = true;
    };

    // 定位图形 + 分隔符
    const int corners[3][2] = {{0, 0}, {0, s - 7}, {s - 7, 0}};
    for (const auto &corner : corners)
    {
        const int r0 = corner[0];
        const int c0 = corner[1];
        for (int r = r0 - 1; r <= r0 + 7; ++r)
            for (int c = c0 - 1; c <= c0 + 7; ++c)
                setFunc(r, c, false);
        for (int dr = 0; dr < 7; ++dr)
            for (int dc = 0; dc < 7; ++dc)
            {
                const int d = qMax(qAbs(dr - 3), qAbs(dc - 3));
                setFunc(r0 + dr, c0 + dc, d != 2);
            }
    }

    // 时序图形
    for (int i = 8; i < s - 8; ++i)
    {
        setFunc(6, i, i % 2 == 0);
        setFunc(i, 6, i % 2 == 0);
    }

    // 校正图形（版本 2-6 只有一个额外坐标）
    const int a = kVersions[version - 1].align;
    if (a > 0)
    {
        const int coords[2] = {6, a};
        for (int cr : coords)
            for (int cc : coords)
            {
                if ((cr == 6 && cc == 6) || (cr == 6 && cc == a) || (cr == a && cc == 6))
                    continue;
                for (int dr = -2; dr <= 2; ++dr)
                    for (int dc = -2; dc <= 2; ++dc)
                        setFunc(cr + dr, cc + dc, qMax(qAbs(dr), qAbs(dc)) != 1);
            }
    }

    // 预留格式信息区（按 ISO/IEC 18004 精确位置，不误占数据格）
    for (int i = 0; i <= 5; ++i)
        setFunc(i, 8, false);
    setFunc(7, 8, false);
    setFunc(8, 8, false);
    setFunc(8, 7, false);
    for (int i = 9; i < 15; ++i)
        setFunc(8, 14 - i, false);
    for (int i = 0; i < 8; ++i)
        setFunc(8, s - 1 - i, false);
    for (int i = 8; i < 15; ++i)
        setFunc(s - 15 + i, 8, false);
    setFunc(4 * version + 9, 8, true); // 固定暗模块

    // 按锯齿形把最终码字填进非功能格
    const QByteArray cw = buildCodewords(text, version);
    const int totalBits = cw.size() * 8;
    int bitIdx = 0;
    bool upward = true;
    for (int right = s - 1; right >= 0; right -= 2)
    {
        const int cols = (right == 6 || right == 0) ? 1 : 2;
        for (int vert = 0; vert < s; ++vert)
        {
            const int row = upward ? (s - 1 - vert) : vert;
            for (int j = 0; j < cols; ++j)
            {
                const int col = (right == 6) ? 5 : right - j;
                if (func.at(row).at(col))
                    continue;
                bool dark = false;
                if (bitIdx < totalBits)
                    dark = ((quint8(cw.at(bitIdx / 8)) >> (7 - bitIdx % 8)) & 1) != 0;
                mat[row][col] = dark ? 1 : 0;
                ++bitIdx;
            }
        }
        upward = !upward;
    }

    // 8 种掩码评分选优
    int bestMask = 0;
    int bestScore = INT_MAX;
    QVector<QVector<int>> best;
    for (int mask = 0; mask < 8; ++mask)
    {
        QVector<QVector<int>> cand = mat;
        for (int r = 0; r < s; ++r)
            for (int c = 0; c < s; ++c)
                if (!func.at(r).at(c) && maskAt(mask, r, c))
                    cand[r][c] ^= 1;
        writeFormat(cand, mask);
        const int sc = penalty(cand);
        if (sc < bestScore)
        {
            bestScore = sc;
            bestMask = mask;
            best = cand;
        }
    }
    Q_UNUSED(bestMask);

    // 加 4 模块静区输出
    const int outSize = s + 2 * kQuietZone;
    QVector<QVector<bool>> out(outSize, QVector<bool>(outSize, false));
    for (int r = 0; r < s; ++r)
        for (int c = 0; c < s; ++c)
            out[r + kQuietZone][c + kQuietZone] = best.at(r).at(c) != 0;
    return out;
}

QImage toImage(const QVector<QVector<bool>> &matrix, int size)
{
    if (matrix.isEmpty() || matrix.first().isEmpty() || size <= 0)
        return {};
    const int n = matrix.size();
    QImage img(size, size, QImage::Format_RGB32);
    img.fill(Qt::white);
    QPainter p(&img);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::black);
    // 用整数倍数铺满，边缘不足 1 像素的模块直接落在最后一个像素上，避免抗锯齿灰边
    for (int r = 0; r < n; ++r)
        for (int c = 0; c < n; ++c)
            if (matrix.at(r).at(c))
            {
                const int x0 = c * size / n;
                const int y0 = r * size / n;
                const int x1 = (c + 1) * size / n;
                const int y1 = (r + 1) * size / n;
                p.drawRect(x0, y0, qMax(1, x1 - x0), qMax(1, y1 - y0));
            }
    p.end();
    return img;
}

QImage makeImage(const QByteArray &text, int size)
{
    return toImage(encode(text), size);
}

} // namespace qrcode
