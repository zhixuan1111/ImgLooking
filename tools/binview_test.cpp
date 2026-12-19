// binview 核心层自测：构造正常样 + 损坏样，验证识别与各 parser 的字段/诊断
#include "core/binview/binparse.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTextStream>

#include <cstdio>
#include <functional>
#include <QTextStream>
#include <QtGlobal>

using namespace binview;

static int g_fail = 0;
static int g_pass = 0;

#define CHECK(cond)                                                                                            \
    do                                                                                                         \
    {                                                                                                          \
        if (cond)                                                                                              \
        {                                                                                                      \
            ++g_pass;                                                                                          \
        }                                                                                                      \
        else                                                                                                   \
        {                                                                                                      \
            ++g_fail;                                                                                          \
            QTextStream(stdout) << "  FAIL: " << #cond << " (line " << __LINE__ << ")\n";                      \
        }                                                                                                      \
    } while (0)

static void put16(QByteArray &b, quint16 v, bool bigEndian)
{
    if (bigEndian)
    {
        b.append(char(v >> 8));
        b.append(char(v));
    }
    else
    {
        b.append(char(v));
        b.append(char(v >> 8));
    }
}

static void put32(QByteArray &b, quint32 v, bool bigEndian)
{
    if (bigEndian)
    {
        b.append(char(v >> 24));
        b.append(char(v >> 16));
        b.append(char(v >> 8));
        b.append(char(v));
    }
    else
    {
        b.append(char(v));
        b.append(char(v >> 8));
        b.append(char(v >> 16));
        b.append(char(v >> 24));
    }
}

// 传入 [len(4) type(4) data...]，返回 [len type data crc]；CRC 只覆盖 type+data
static QByteArray withCrc(QByteArray chunk)
{
    const quint32 crc = crc32Update(0, (const uchar *)chunk.constData() + 4, chunk.size() - 4);
    put32(chunk, crc, true);
    return chunk;
}

static bool writeFile(const QDir &dir, const QString &name, const QByteArray &data)
{
    QFile f(dir.filePath(name));
    if (!f.open(QIODevice::WriteOnly))
        return false;
    return f.write(data) == qint64(data.size());
}

static void dump(const Result &r, const char *tag)
{
    if (qEnvironmentVariableIsEmpty("BINVIEW_DBG"))
        return;
    QTextStream e(stdout);
    e << "== " << tag << " ok=" << r.ok << " fmt=" << r.formatId << " confirmed=" << r.confirmed
      << " name=" << r.formatName << "\n";
    for (const Diagnostic &d : r.diagnostics)
        e << "  diag: off=" << d.offset << " expect=" << d.expect << " actual=" << d.actual
          << " reason=" << d.reason << "\n";
    std::function<void(const Field &, int)> walk = [&](const Field &f, int depth)
    {
        e << QString(depth * 2, ' ') << "- " << f.name << " @" << f.offset << "+" << f.size
          << " = " << f.value << "\n";
        for (const Field &c : f.children)
            walk(c, depth + 1);
    };
    for (const Field &f : r.root.children)
        walk(f, 1);
}

static int findChildDepth2(const Field &root, const QString &namePart)
{
    int count = 0;
    for (const Field &top : root.children)
        for (const Field &c : top.children)
            if (c.name.contains(namePart))
                ++count;
    return count;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QDir dir = QDir::temp();
    const QString work = dir.filePath(QStringLiteral("binview_test"));
    QDir(work).removeRecursively();
    QDir().mkpath(work);
    const QDir w(work);

    // ---------- PNG 正常样：3x2 RGB8
    {
        QByteArray png;
        png += QByteArray("\x89PNG\r\n\x1a\x0a", 8);
        QByteArray ihdr;
        put32(ihdr, 13, true);
        ihdr += "IHDR";
        put32(ihdr, 3, true);
        put32(ihdr, 2, true);
        ihdr += char(8);  // depth
        ihdr += char(2);  // RGB
        ihdr += char(0);  // compress
        ihdr += char(0);  // filter
        ihdr += char(0);  // interlace
        png += withCrc(ihdr);
        QByteArray idat;
        put32(idat, 16, true);
        idat += "IDAT";
        idat += QByteArray(16, '\x55');
        png += withCrc(idat);
        QByteArray iend;
        put32(iend, 0, true);
        iend += "IEND";
        png += withCrc(iend);
        writeFile(w, "good.png", png);

        const Result r = parse(w.filePath("good.png"), "png", {});
        dump(r, "@@");
        CHECK(r.ok);
        CHECK(r.formatId == QLatin1String("png"));
        CHECK(r.confirmed);
        CHECK(r.diagnostics.isEmpty());
        CHECK(findChildDepth2(r.root, QStringLiteral("IHDR 内容")) == 1);
        CHECK(r.root.children.size() >= 4); // 签名 + IHDR + IDAT + IEND
        // 载荷只覆盖真正的 IDAT 块；不能再有 offset=0 的「汇总」区间
        // （它会让整段文件变绿）
        {
            const qint64 idatOff = 8 + 25; // 签名 + IHDR(12 头 + 13 数据)
            bool idatAtRight = false, payloadAtZero = false;
            for (const Field &f : r.root.children) {
                if (f.cls != Class::Payload)
                    continue;
                if (f.offset == 0)
                    payloadAtZero = true;
                if (f.offset == idatOff && f.size == 12 + 16)
                    idatAtRight = true;
            }
            CHECK(idatAtRight);
            CHECK(!payloadAtZero);
        }

        bool confirmed = false;
        QString note;
        const QString id = detect("png", png.size(), png.left(64), &confirmed, &note);
        CHECK(id == QLatin1String("png"));
        CHECK(confirmed);
    }

    // ---------- PNG 截断样：IDAT 声明 16B 只给 4B，无 IEND
    {
        QByteArray png;
        png += QByteArray("\x89PNG\r\n\x1a\x0a", 8);
        QByteArray ihdr;
        put32(ihdr, 13, true);
        ihdr += "IHDR";
        put32(ihdr, 3, true);
        put32(ihdr, 2, true);
        ihdr += char(8) + QByteArray(4, '\x00');
        png += withCrc(ihdr);
        put32(png, 16, true);
        png += "IDAT";
        png += QByteArray(4, '\x11'); // 只给一半
        writeFile(w, "trunc.png", png);

        const Result r = parse(w.filePath("trunc.png"), "png", {});
        dump(r, "@@");
        CHECK(!r.diagnostics.isEmpty());
        bool hasTrunc = false;
        for (const Diagnostic &d : r.diagnostics)
            if (d.reason.contains(QStringLiteral("截断")))
                hasTrunc = true;
        CHECK(hasTrunc);
    }

    // ---------- PNG CRC 错样
    {
        QByteArray png;
        png += QByteArray("\x89PNG\r\n\x1a\x0a", 8);
        QByteArray ihdr;
        put32(ihdr, 13, true);
        ihdr += "IHDR";
        put32(ihdr, 3, true);
        put32(ihdr, 2, true);
        ihdr += char(8) + QByteArray(4, '\x00');
        png += withCrc(ihdr);
        QByteArray c2 = withCrc(ihdr); // 再放一个 IHDR
        c2.back() = char(uchar(c2.at(c2.size() - 1)) ^ 0xFF); // 破坏 CRC
        png += c2;
        png += withCrc(QByteArray("IEND", 4));
        writeFile(w, "badcrc.png", png);
        const Result r = parse(w.filePath("badcrc.png"), "png", {});
        dump(r, "@@");
        bool hasCrcErr = false;
        for (const Diagnostic &d : r.diagnostics)
            if (d.reason.contains(QStringLiteral("CRC")))
                hasCrcErr = true;
        CHECK(hasCrcErr);
    }

    // ---------- JPEG 正常样
    {
        QByteArray jpg;
        jpg += QByteArray("\xff\xd8\xff\xe0", 4); // SOI + APP0
        put16(jpg, 0x0010, true);                 // APP0 len=16
        jpg += QByteArray(14, '\x00');
        jpg += QByteArray("\xff\xdb", 2); // DQT
        put16(jpg, 0x0043, true);
        jpg += QByteArray(65, '\x33');
        jpg += QByteArray("\xff\xc0", 2); // SOF0
        put16(jpg, 0x0011, true);
        jpg += char(8);
        put16(jpg, 4, true); // 高 4
        put16(jpg, 6, true); // 宽 6
        jpg += char(3);
        jpg += QByteArray(9, '\x01');
        jpg += QByteArray("\xff\xc4", 2); // DHT
        put16(jpg, 0x001a, true);
        jpg += QByteArray(24, '\x00');
        jpg += QByteArray("\xff\xda", 2); // SOS
        put16(jpg, 0x000a, true);
        jpg += QByteArray(8, '\x01');
        jpg += QByteArray("\x11\x00\x22\x00\xff\x00\x33\x44", 8); // 熵编码（带填充）
        jpg += QByteArray("\xff\xd9", 2);                         // EOI
        const qint64 sosOff = jpg.indexOf(QByteArray("\xff\xda", 2));
        writeFile(w, "good.jpg", jpg);

        const Result r = parse(w.filePath("good.jpg"), "jpeg", {});
        dump(r, "@@");
        CHECK(r.ok);
        CHECK(r.confirmed);
        CHECK(r.diagnostics.isEmpty());
        bool hasSofValue = false;
        for (const Field &f : r.root.children)
            if (f.name.contains(QStringLiteral("SOF")) && f.value.contains(QStringLiteral("6x4")))
                hasSofValue = true;
        CHECK(hasSofValue);

        // 图像数据（载荷）从 FFDA 起：SOS 段头 12 B + 熵编码 8 B
        bool payloadFromSos = false, payloadAtZero = false, sosAsStruct = false;
        for (const Field &f : r.root.children) {
            if (f.cls == Class::Payload) {
                if (f.offset == 0)
                    payloadAtZero = true;
                if (f.offset == sosOff && f.size == 12 + 8)
                    payloadFromSos = true;
            }
            if (f.cls == Class::Struct && f.name.contains(QStringLiteral("SOS")))
                sosAsStruct = true;
        }
        CHECK(sosOff > 0);
        CHECK(payloadFromSos);
        CHECK(!payloadAtZero);
        CHECK(!sosAsStruct); // SOS 段头算进载荷，不再单独当结构高亮（避免重叠）
    }

    // ---------- JPEG 缺 EOI
    {
        QByteArray jpg;
        jpg += QByteArray("\xff\xd8\xff\xc0", 4);
        put16(jpg, 0x0011, true);
        jpg += char(8);
        put16(jpg, 4, true);
        put16(jpg, 6, true);
        jpg += char(3);
        jpg += QByteArray(9, '\x01');
        jpg += QByteArray("\x11\x22\x33", 3); // 熵编码后直接 EOF
        writeFile(w, "noeoi.jpg", jpg);
        const Result r = parse(w.filePath("noeoi.jpg"), "jpeg", {});
        dump(r, "@@");
        bool hasEoi = false;
        for (const Diagnostic &d : r.diagnostics)
            if (d.reason.contains(QStringLiteral("EOI")))
                hasEoi = true;
        CHECK(hasEoi);
    }

    // ---------- BMP 正常样：3x2 24bpp
    {
        QByteArray bmp;
        bmp += "BM";
        const int rowSize = ((3 * 24 + 31) / 32) * 4; // 12
        const int pixels = rowSize * 2;               // 24
        put32(bmp, quint32(14 + 40 + pixels), false);
        put32(bmp, 0, false);
        put32(bmp, 54, false); // offBits
        put32(bmp, 40, false); // BITMAPINFOHEADER
        put32(bmp, 3, false);
        put32(bmp, 2, false);
        bmp += char(1);
        bmp += char(0);
        bmp += char(24);
        bmp += char(0);
        put32(bmp, 0, false);
        put32(bmp, pixels, false);
        bmp += QByteArray(16, '\x00');
        bmp += QByteArray(pixels, '\x77');
        writeFile(w, "good.bmp", bmp);
        const Result r = parse(w.filePath("good.bmp"), "bmp", {});
        dump(r, "@@");
        CHECK(r.ok);
        CHECK(r.diagnostics.isEmpty());
        CHECK(findChildDepth2(r.root, QStringLiteral("像素数据")) >= 1);
    }

    // ---------- BMP 截断样
    {
        QByteArray bmp;
        bmp += "BM";
        put32(bmp, 14 + 40 + 24, false);
        put32(bmp, 0, false);
        put32(bmp, 54, false);
        put32(bmp, 40, false);
        put32(bmp, 3, false);
        put32(bmp, 2, false);
        bmp += char(1);
        bmp += char(0);
        bmp += char(24);
        bmp += char(0);
        bmp += QByteArray(20, '\x00');
        bmp += QByteArray(10, '\x77'); // 像素只有 10B，应 24B
        writeFile(w, "trunc.bmp", bmp);
        const Result r = parse(w.filePath("trunc.bmp"), "bmp", {});
        dump(r, "@@");
        bool hasPix = false;
        for (const Diagnostic &d : r.diagnostics)
            if (d.reason.contains(QStringLiteral("像素数据不足")))
                hasPix = true;
        CHECK(hasPix);
    }

    // ---------- H.264 Annex-B：SPS + PPS + IDR
    {
        QByteArray h264;
        auto nal = [&](uchar type, int payload)
        {
            h264 += QByteArray("\x00\x00\x00\x01", 4);
            h264 += char(type);
            h264 += QByteArray(payload, '\xA5');
        };
        nal(0x67, 64); // SPS
        nal(0x68, 32); // PPS
        nal(0x65, 2048); // IDR
        nal(0x41, 512);  // P slice
        writeFile(w, "good.264", h264);
        const Result r = parse(w.filePath("good.264"), QString(), {});
        dump(r, "@@");
        CHECK(r.ok);
        CHECK(r.formatId == QLatin1String("h264"));
        CHECK(r.confirmed);
        CHECK(r.diagnostics.isEmpty());
        bool hasIdr = false;
        for (const Field &f : r.root.children)
            if (f.name.contains(QStringLiteral("IDR")))
                hasIdr = true;
        CHECK(hasIdr);
    }

    // ---------- H.265 Annex-B（VPS/SPS/PPS/IDR），无扩展名 → 猜测
    {
        QByteArray h265;
        auto nal = [&](quint16 type, int payload)
        {
            h265 += QByteArray("\x00\x00\x00\x01", 4);
            h265 += char(type << 1);      // forbidden(1b) | nal_type(6b)
            h265 += char(0x01);           // layer(1b) | tid(3b)
            h265 += QByteArray(payload, '\x5A');
        };
        nal(32, 16);
        nal(33, 64);
        nal(34, 16);
        nal(19, 4096);
        writeFile(w, "guess.bin", h265);
        const Result r = parse(w.filePath("guess.bin"), QString(), {});
        dump(r, "@@");
        CHECK(r.ok);
        CHECK(r.formatId == QLatin1String("h265"));
        CHECK(!r.confirmed); // 扩展名不含 265 → 猜测
        bool hasIdr = false;
        for (const Field &f : r.root.children)
            if (f.name.contains(QStringLiteral("IDR")))
                hasIdr = true;
        CHECK(hasIdr);
    }

    // ---------- H.264 无 I 帧
    {
        QByteArray h264;
        h264 += QByteArray("\x00\x00\x00\x01\x41", 5) + QByteArray(300, '\xA5');
        h264 += QByteArray("\x00\x00\x00\x01\x41", 5) + QByteArray(300, '\xA5');
        writeFile(w, "noi.264", h264);
        const Result r = parse(w.filePath("noi.264"), QString(), {});
        dump(r, "@@");
        bool noIdr = false;
        for (const Diagnostic &d : r.diagnostics)
            if (d.reason.contains(QStringLiteral("I 帧")))
                noIdr = true;
        CHECK(noIdr);
    }

    // ---------- AVCC（长度前缀）封装
    {
        QByteArray a;
        auto lnal = [&](uchar type, int payload)
        {
            put32(a, quint32(1 + payload), true);
            a += char(type);
            a += QByteArray(payload, '\x3C');
        };
        lnal(0x67, 64);
        lnal(0x68, 32);
        lnal(0x65, 1024);
        // 尾部塞一个 'avcC' box 提示 lengthSizeMinusOne=3（4 字节前缀）
        a += QByteArray("\x00\x00\x00\x08", 4);
        a += "avcC";
        a += char(0x01);
        a += char(0x64);
        a += char(0x00);
        a += char(0x1F);
        a += char(0xFF); // record[4]: reserved(6b)<<2 | lenSizeMinusOne=3 → 4 字节前缀
        writeFile(w, "avcc.bin", a);
        const Result r = parse(w.filePath("avcc.bin"), QString(), {});
        dump(r, "@@");
        CHECK(r.ok);
        CHECK(r.formatId == QLatin1String("h264"));
        CHECK(r.formatName.contains(QStringLiteral("AVCC")));
    }

    // ---------- NV12 裸流：2x2 两帧（帧大小 6B）
    {
        writeFile(w, "good.nv12", QByteArray(12, '\x80'));
        Params p;
        p.width = 2;
        p.height = 2;
        p.frames = 2;
        p.stride = 2;
        const Result r = parse(w.filePath("good.nv12"), "nv12", p);
        dump(r, "@@");
        CHECK(r.ok);
        CHECK(r.confidence == QStringLiteral("按用户参数"));
        CHECK(r.diagnostics.isEmpty());
        CHECK(findChildDepth2(r.root, QStringLiteral("UV 平面")) == 2);
    }

    // ---------- NV12 尺寸不符
    {
        writeFile(w, "short.nv12", QByteArray(9, '\x80'));
        Params p;
        p.width = 2;
        p.height = 2;
        p.frames = 2;
        p.stride = 2;
        const Result r = parse(w.filePath("short.nv12"), "nv12", p);
        dump(r, "@@");
        bool hasSize = false;
        for (const Diagnostic &d : r.diagnostics)
            if (d.reason.contains(QStringLiteral("不匹配")))
                hasSize = true;
        CHECK(hasSize);
    }

    // ---------- 未知格式
    {
        writeFile(w, "x.bin", QByteArray("hello world this is not an image", 32));
        const Result r = parse(w.filePath("x.bin"), QString(), {});
        dump(r, "@@");
        CHECK(!r.ok);
        CHECK(r.formatId == QLatin1String("unknown"));
        CHECK(r.note.contains(QStringLiteral("手动指定")));
    }

    QDir(work).removeRecursively();
    QTextStream(stdout) << QStringLiteral("binview_test: %1 pass, %2 fail\n")
                                   .arg(g_pass)
                                   .arg(g_fail);
    return g_fail == 0 ? 0 : 1;
}
