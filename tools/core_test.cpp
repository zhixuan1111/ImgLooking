// 核心层自测：YUV 解码 / 编码的数值与尺寸校验（不依赖窗口）
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QDateTime>
#include <QElapsedTimer>
#include <QSettings>
#include <QTextStream>
#include <QThread>

#include "core/assoc.h"
#include "core/clipboard.h"
#include "core/converter.h"
#include "core/h264.h"
#include "core/imaging.h"
#include "core/mermaid.h"
#include "core/yuv.h"

static QTextStream out(stdout);

static void dumpDecode(const QString &path, int w, int h, const QString &fmt,
                       const QString &matrix, bool full)
{
    const yuv::Frame f = yuv::readFrame(path, w, h, fmt, 0, matrix, full);
    const QImage img = f.toImage();
    if (img.isNull()) {
        out << "decode failed\n";
        return;
    }
    QCryptographicHash hash(QCryptographicHash::Md5);
    QByteArray raw;
    for (int y = 0; y < img.height(); ++y)
        raw.append(reinterpret_cast<const char *>(img.scanLine(y)), img.width() * 3);
    hash.addData(raw);
    out << "size=" << img.width() << "x" << img.height()
        << " md5=" << hash.result().toHex().constData() << "\n";
    const int pts[][2] = {{0, 0}, {w / 2, h / 2}, {w - 1, h - 1}, {w / 4, h / 3}};
    for (const auto &p : pts) {
        const QColor c = img.pixelColor(p[0], p[1]);
        out << "px(" << p[0] << "," << p[1] << ")=" << c.red() << "," << c.green()
            << "," << c.blue() << "\n";
    }
}

static void dumpRgb(const QString &path, int w, int h, const QString &fmtKey)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        out << "open failed\n";
        return;
    }
    const QByteArray data = f.readAll();
    const QImage img = yuv::decodeRgb(data, w, h, fmtKey);
    if (img.isNull()) {
        out << "decode failed\n";
        return;
    }
    out << "size=" << img.width() << "x" << img.height()
        << " bpp=" << yuv::rgbFormat(fmtKey).bytesPerPixel << "\n";
    const int pts[][2] = {{0, 0}, {w / 4, h / 4}, {w / 2, h / 2}, {3 * w / 4, h / 4},
                          {w - 1, h - 1}};
    for (const auto &p : pts) {
        const QColor c = img.pixelColor(p[0], p[1]);
        out << "px(" << p[0] << "," << p[1] << ")=" << c.red() << "," << c.green()
            << "," << c.blue() << "\n";
    }
}

static void dumpRgbRoundTrip(const QString &path, int w, int h, const QString &fmtKey)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        out << "open failed\n";
        return;
    }
    const QByteArray orig = f.readAll();
    const QImage img = yuv::decodeRgb(orig, w, h, fmtKey);
    if (img.isNull()) {
        out << "decode failed\n";
        return;
    }
    // 转回紧密 RGB888 再编码成同一格式，与原始字节逐字节比较
    const QImage rgb = img.convertToFormat(QImage::Format_RGB888);
    QByteArray packed;
    for (int y = 0; y < rgb.height(); ++y)
        packed.append(reinterpret_cast<const char *>(rgb.scanLine(y)), rgb.width() * 3);
    const QByteArray back = yuv::encodeRgb(reinterpret_cast<const uchar *>(packed.constData()),
                                           w, h, fmtKey);
    const qint64 bytes = orig.size();
    bool same = back.size() == bytes;
    int diff = -1;
    if (same) {
        for (int i = 0; i < bytes; ++i) {
            if (orig.at(i) != back.at(i)) {
                same = false;
                diff = i;
                break;
            }
        }
    }
    out << "roundtrip " << (same ? "identical" : "differs")
        << " orig=" << bytes << " back=" << back.size();
    if (diff >= 0)
        out << " firstDiff@" << diff;
    out << "\n";
}

static void dumpEncode(const QString &outPath, int w, int h, const QString &fmt,
                       const QString &matrix, bool full)
{
    QByteArray rgb;
    rgb.reserve(w * h * 3);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            rgb.append(char(x * 255 / qMax(1, w - 1)));
            rgb.append(char(y * 255 / qMax(1, h - 1)));
            rgb.append(char(90));
        }
    }
    const QByteArray data = yuv::encodeRgb888(reinterpret_cast<const uchar *>(rgb.constData()),
                                              w, h, fmt, matrix, full);
    QFile f(outPath);
    f.open(QIODevice::WriteOnly);
    f.write(data);
    f.close();
    out << "encoded bytes=" << data.size()
        << " expected=" << yuv::frameSize(w, h, yuv::format(fmt)) << "\n";
}

static void dumpRaw(const QString &path, const QString &outPath, int w, int h,
                    const QString &fmt, const QString &matrix, bool full)
{
    const yuv::Frame f = yuv::readFrame(path, w, h, fmt, 0, matrix, full);
    const QImage img = f.toImage();
    QFile outFile(outPath);
    outFile.open(QIODevice::WriteOnly);
    for (int y = 0; y < img.height(); ++y)
        outFile.write(reinterpret_cast<const char *>(img.scanLine(y)), img.width() * 3);
    outFile.close();
    out << "raw written " << img.width() << "x" << img.height() << "\n";
}

static void dumpInfo(const QString &path)
{
    const yuv::Frame f = yuv::readFrame(path, 0, 0, QStringLiteral("I420"), 0,
                                        QStringLiteral("auto"), false);
    Q_UNUSED(f)
    out << "n/a\n";
}

// H.264/H.265 裸 I 帧： sniff（帧数/格式）+ 走完整 loadImage 路径解码
static void dumpAnnexB(const QString &path, int frame, const QString &outPath = QString())
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        out << "open failed\n";
        return;
    }
    const QByteArray data = f.readAll();
    bool ok = false;
    const h264::Kind sniffed = h264::sniff(data, &ok);
    out << "sniff ok=" << ok << " kind=" << (sniffed == h264::Kind::H265 ? "265" : "264")
        << "\n";
    // 与 loadImage 一致：扩展名优先，嗅探兜底
    const QString sfx = QFileInfo(path).suffix().toLower();
    h264::Kind kind = sniffed;
    bool kindOk = true;
    if (sfx == QLatin1String("265") || sfx == QLatin1String("h265")
        || sfx == QLatin1String("hevc"))
        kind = h264::Kind::H265;
    else if (sfx == QLatin1String("264") || sfx == QLatin1String("h264"))
        kind = h264::Kind::H264;
    else
        kind = h264::sniff(data, &kindOk);
    const QVector<QByteArray> frames = h264::extractIDRFrames(data, kind);
    out << "idr-frames=" << frames.size() << "\n";

    // 码流元信息（QP/Profile/Level），与信息面板同源
    if (!frames.isEmpty()) {
        const h264::FrameMeta meta = h264::parseFrameMeta(frames.first(), kind);
        out << "meta qp=" << meta.qp << " profile=" << meta.profile
            << " level=" << meta.level << " nals=" << meta.nalCount
            << " bytes=" << meta.frameBytes << "\n";
    }

    const LoadedImage li = loadImage(path, nullptr, false);
    out << "loadImage ok=" << li.ok;
    if (li.ok) {
        out << " size=" << li.width << "x" << li.height << " fmt=" << li.formatName
            << " frames=" << li.frameCount;
        const int pts[][2] = {{0, 0}, {li.width / 2, li.height / 2},
                              {li.width - 1, li.height - 1}};
        for (const auto &p : pts)
            out << " px(" << p[0] << "," << p[1] << ")=" << li.image.pixel(p[0], p[1]);
        if (!outPath.isEmpty())
            li.image.save(outPath, "png");
    } else {
        out << " err=" << li.error;
    }
    out << "\n";
    Q_UNUSED(frame)
}

// 文件关联往返：用假扩展名走 注册→关联→验证→解除→验证，不碰任何真实扩展名
static void dumpAssoc()
{
    const QString ext = QStringLiteral("zz9imglook");
    auto st0 = assoc::state(ext);
    out << "assoc initial: status=" << int(st0.status) << " owner=" << st0.owner
        << "\n";

    QString err;
    const bool ok = assoc::apply({ ext }, {}, &err);
    auto st1 = assoc::state(ext);
    out << "assoc applied: ok=" << ok
        << (err.isEmpty() ? QString() : QStringLiteral(" err=%1").arg(err))
        << " status=" << int(st1.status) << " owner=" << st1.owner << "\n";

    QSettings c(QStringLiteral("HKEY_CURRENT_USER\\Software\\Classes"),
                QSettings::NativeFormat);
    const QString def = c.value(QStringLiteral(".%1/").arg(ext)).toString();
    const QString icon = c.value(QStringLiteral("ImgLooking.Image/DefaultIcon"))
                             .toString();
    const QString cmd = c.value(QStringLiteral(
                                    "ImgLooking.Image/shell/open/command/"))
                            .toString();
    out << "assoc ext default: " << (def == QStringLiteral("ImgLooking.Image")
                                         ? "ok"
                                         : "UNEXPECTED " + def)
        << "\n";
    out << "assoc progid icon: " << icon << "\n";
    out << "assoc progid cmd: " << cmd << "\n";

    assoc::apply({}, { ext }, &err);
    const QString def2 = c.value(QStringLiteral(".%1/").arg(ext)).toString();
    out << "assoc removed: " << (def2.isEmpty() ? "ok" : "FAILED") << "\n";
    out.flush();
}

// 剪贴板识别：代码 → 图片功能的前提。误判会导致正常文字被当图打开，
// 漏判则用户粘贴后毫无反应，两头都要卡住
static void runPasteChecks()
{
    int failed = 0;
    auto expectKind = [&](const char *what, const QString &text, clipboard::Kind want) {
        const clipboard::Kind got = clipboard::detect(text);
        const bool ok = got == want;
        if (!ok)
            ++failed;
        out << (ok ? "ok  " : "FAIL") << " kind " << what << " -> " << int(got) << " want "
            << int(want) << "\n";
    };

    expectKind("mermaid graph", QStringLiteral("graph TD\n  A-->B"), clipboard::Kind::Mermaid);
    expectKind("mermaid fenced",
               QStringLiteral("```mermaid\nflowchart LR\n  A-->B\n```"),
               clipboard::Kind::Mermaid);
    expectKind("mermaid sequence",
               QStringLiteral("sequenceDiagram\n  Alice->>Bob: hi"),
               clipboard::Kind::Mermaid);
    expectKind("mermaid gitGraph colon", QStringLiteral("gitGraph:\n  commit"), 
               clipboard::Kind::Mermaid);
    expectKind("mermaid init directive",
               QStringLiteral("%%{init: {'theme':'dark'}}%%\ngraph TD\n  A-->B"),
               clipboard::Kind::Mermaid);
    expectKind("mermaid front matter",
               QStringLiteral("---\ntitle: 流程\n---\nflowchart TD\n  A-->B"),
               clipboard::Kind::Mermaid);
    expectKind("svg bare", QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\"/>"),
               clipboard::Kind::Svg);
    expectKind("svg xml header",
               QStringLiteral("<?xml version=\"1.0\"?>\n<svg viewBox=\"0 0 10 10\"/>"),
               clipboard::Kind::Svg);
    expectKind("svg uppercase", QStringLiteral("<SVG VIEWBOX=\"0 0 4 4\"></SVG>"),
               clipboard::Kind::Svg);
    // 反向：普通文本 / 近似前缀不能误判
    expectKind("plain text", QStringLiteral("hello 世界"), clipboard::Kind::None);
    expectKind("graphics prefix", QStringLiteral("graphics pipeline notes"),
               clipboard::Kind::None);
    expectKind("prose with arrow", QStringLiteral("这个流程 A-->B 是先做 A"),
               clipboard::Kind::None);
    expectKind("html page",
               QStringLiteral("<!DOCTYPE html><html><body><p>x</p></body></html>"),
               clipboard::Kind::None);
    expectKind("empty", QString(), clipboard::Kind::None);

    // 围栏剥离：只留图本身
    const QString stripped = clipboard::stripFences(
            QStringLiteral("```mermaid\r\ngraph TD\r\n  A-->B\r\n```"));
    const bool stripOk = stripped == QStringLiteral("graph TD\n  A-->B");
    if (!stripOk) {
        ++failed;
        out << "FAIL stripFences -> [" << stripped << "]\n";
    } else {
        out << "ok   stripFences\n";
    }

    // 临时文件：内容相同不重写（mermaid 渲染缓存靠修改时间判定）
    QString path;
    QString error;
    const QByteArray a = QByteArray("graph TD\n  A-->B\n");
    const bool w1 = clipboard::writeTemp(a, QStringLiteral("coretest.mmd"), &path, &error);
    const QDateTime first = QFileInfo(path).lastModified();
    QThread::msleep(20);
    const bool w2 = clipboard::writeTemp(a, QStringLiteral("coretest.mmd"), &path, &error);
    const QDateTime second = QFileInfo(path).lastModified();
    const bool sameKeptMtime = first == second;
    QThread::msleep(20);
    const bool w3 = clipboard::writeTemp(QByteArray("graph TD\n  A-->C\n"),
                                         QStringLiteral("coretest.mmd"), &path, &error);
    const QDateTime third = QFileInfo(path).lastModified();
    QFile f(path);
    const bool contentOk = f.open(QIODevice::ReadOnly) && f.readAll() == "graph TD\n  A-->C\n";
    f.close();
    const bool tempPathOk = clipboard::isTempPath(path)
            && !clipboard::isTempPath(QStringLiteral("C:/Windows/notepad.exe"));
    const bool tempOk = w1 && w2 && w3 && sameKeptMtime && third > second && contentOk
            && tempPathOk;
    if (!tempOk) {
        ++failed;
        out << "FAIL writeTemp keepMtime=" << sameKeptMtime << " changed=" << (third > second)
            << " content=" << contentOk << " isTemp=" << tempPathOk << " err=" << error << "\n";
    } else {
        out << "ok   writeTemp 同内容不重写 / 换内容重写 / isTempPath\n";
    }

    // 文件名按内容哈希：同一段代码同名（缓存能命中），不同代码不同名（互不覆盖）
    const QString n1 = clipboard::tempFileName(a, QStringLiteral("mmd"));
    const QString n2 = clipboard::tempFileName(a, QStringLiteral("mmd"));
    const QString n3 = clipboard::tempFileName(QByteArray("graph TD\n  A-->D\n"),
                                               QStringLiteral("mmd"));
    const bool nameOk = n1 == n2 && n1 != n3 && n1.endsWith(QLatin1String(".mmd"))
            && n1.startsWith(QLatin1String("paste-"))
            && clipboard::tempFileName(QByteArray("<svg/>"), QStringLiteral("svg"))
                       .endsWith(QLatin1String(".svg"));
    if (!nameOk) {
        ++failed;
        out << "FAIL tempFileName " << n1 << " / " << n3 << "\n";
    } else {
        out << "ok   tempFileName 同内容同名 / 异内容异名\n";
    }

    out << (failed == 0 ? "paste checks ok" : QStringLiteral("%1 PASTE CHECK(S) FAILED").arg(failed))
        << "\n";
    out.flush();
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() < 2) {
        out << "usage: core_test decode <file> <w> <h> <fmt> <matrix> <limited|full>\n"
               "       core_test encode <out> <w> <h> <fmt> <matrix> <limited|full>\n";
        return 1;
    }
    const QString cmd = args.at(1);
    if (cmd == QLatin1String("decode") && args.size() >= 8) {
        dumpDecode(args.at(2), args.at(3).toInt(), args.at(4).toInt(), args.at(5),
                   args.at(6), args.at(7) == QLatin1String("full"));
        return 0;
    }
    if (cmd == QLatin1String("rgb") && args.size() >= 6) {
        dumpRgb(args.at(2), args.at(3).toInt(), args.at(4).toInt(), args.at(5));
        return 0;
    }
    if (cmd == QLatin1String("rgbrt") && args.size() >= 6) {
        dumpRgbRoundTrip(args.at(2), args.at(3).toInt(), args.at(4).toInt(), args.at(5));
        return 0;
    }
    if (cmd == QLatin1String("encode") && args.size() >= 8) {
        dumpEncode(args.at(2), args.at(3).toInt(), args.at(4).toInt(), args.at(5),
                   args.at(6), args.at(7) == QLatin1String("full"));
        return 0;
    }
    if (cmd == QLatin1String("raw") && args.size() >= 9) {
        dumpRaw(args.at(2), args.at(3), args.at(4).toInt(), args.at(5).toInt(),
                args.at(6), args.at(7), args.at(8) == QLatin1String("full"));
        return 0;
    }
    if (cmd == QLatin1String("annexb") && args.size() >= 3) {
        dumpAnnexB(args.at(2), args.size() >= 4 ? args.at(3).toInt() : 0,
                   args.size() >= 5 ? args.at(4) : QString());
        return 0;
    }
    if (cmd == QLatin1String("convert") && args.size() >= 4) {
        ConvertOptions o;
        o.outDir = args.at(2);
        if (args.size() > 4)
            o.targetFormat = args.at(4);
        if (args.size() > 5)
            o.yuvFormat = args.at(5);
        QString err;
        const QString dst = convertOne(args.at(3), o, &err);
        out << "convert: " << (dst.isEmpty() ? err : dst) << "\n";
        return dst.isEmpty() ? 1 : 0;
    }
    if (cmd == QLatin1String("info")) {
        dumpInfo(args.value(2));
        return 0;
    }
    if (cmd == QLatin1String("assocgroups")) {
        const auto gs = assoc::groups();
        for (const assoc::Group &g : gs) {
            out << "group [" << g.title << "] exts:";
            for (const QString &e : g.exts)
                out << " [" << e << "]";
            out << " recommended:" << g.recommended.size() << "\n";
        }
        // 堆扰动：如果 groups() 内部的 QStrings 引用计数丢了，这里会露馅
        {
            QVector<QByteArray> churn;
            for (int i = 0; i < 20000; ++i)
                churn << QStringLiteral("churn-%1-abcdefghijklmnop").arg(i).toUtf8();
            QStringList again;
            for (const assoc::Group &g : gs)
                again << g.exts.join(QLatin1Char('|'));
            out << "after churn: " << again.join(QLatin1String(" / ")) << "\n";
        }
        out.flush();
        return 0;
    }
    if (cmd == QLatin1String("assoc")) {
        dumpAssoc();
        return 0;
    }
    if (cmd == QLatin1String("paste")) {
        runPasteChecks();
        return 0;
    }
    // 渲染计时：core_test mmd <src.mmd> [更多 src…]，用来核对常驻渲染服务的提速效果
    if (cmd == QLatin1String("mmd") && args.size() >= 3) {
        for (int a = 2; a < args.size(); ++a) {
            const QString src = args.at(a);
            QElapsedTimer t;
            t.start();
            QString png;
            QString err;
            const bool ok = mermaid::renderForDisplay(src, &png, &err);
            out << (ok ? "ok  " : "FAIL") << " " << t.elapsed() << " ms  " << src
                << (err.isEmpty() ? QString() : QStringLiteral("  err=") + err) << "\n";
            out.flush();
        }
        return 0;
    }
    out << "bad arguments\n";
    return 1;
}
