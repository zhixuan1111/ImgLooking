// 扫码传图回环测试：真实 HTTP socket（prepare → 确认 → multipart 上传）与 QR 编码器自检。
// 运行：webupload_test.exe（全部通过输出 ALL PASS，退出码 0）

#include "core/lanshare/protocol.h"
#include "core/lanshare/qrcode.h"
#include "core/lanshare/webupload.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QEventLoop>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>

#include <cstdio>

static int g_fail = 0;
#define CHECK(cond, what)                                                                          \
    do                                                                                             \
    {                                                                                              \
        if (cond)                                                                                  \
            fprintf(stderr, "  ok  %s\n", what);                                                   \
        else                                                                                       \
        {                                                                                          \
            fprintf(stderr, "  FAIL %s\n", what);                                                  \
            ++g_fail;                                                                              \
        }                                                                                          \
    } while (0)

struct HttpResp
{
    int status = 0;
    QByteArray body;
};

static HttpResp httpReq(quint16 port, const QByteArray &method, const QByteArray &path,
                        const QByteArray &body = QByteArray(),
                        const QByteArray &contentType = QByteArray(),
                        const QByteArray &ua = "Mozilla/5.0 (iPad; CPU OS 17_0 like Mac OS X)")
{
    HttpResp r;
    QTcpSocket s;
    QByteArray req = method + " " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\nUser-Agent: " + ua +
                     "\r\nConnection: close\r\n";
    if (!contentType.isEmpty())
        req += "Content-Type: " + contentType + "\r\n";
    req += "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n";
    req += body;
    QByteArray all;
    int contentLength = -1;
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    timeout.setInterval(5000);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&s, &QTcpSocket::connected, &loop,
                     [&]()
                     {
                         s.write(req);
                         s.flush();
                     });
    QObject::connect(
        &s, &QTcpSocket::readyRead, &loop,
        [&]()
        {
            all += s.readAll();
            const int headEnd = all.indexOf("\r\n\r\n");
            if (headEnd >= 0 && contentLength < 0)
            {
                const QByteArray head = all.left(headEnd);
                const int sp = head.indexOf(' ');
                r.status = head.mid(sp + 1, 3).toInt();
                const int cl = head.toLower().indexOf("content-length:");
                if (cl >= 0)
                    contentLength =
                        head.mid(cl + 15).trimmed().split('\n').first().trimmed().toInt();
            }
            if (headEnd >= 0 && contentLength >= 0 && all.size() >= headEnd + 4 + contentLength)
                loop.quit();
        });
    QObject::connect(&s, &QTcpSocket::disconnected, &loop,
                     [&]()
                     {
                         if (!all.isEmpty())
                             all += s.readAll();
                         loop.quit();
                     });
    s.connectToHost(QHostAddress::LocalHost, port);
    timeout.start();
    loop.exec();
    const int headEnd = all.indexOf("\r\n\r\n");
    if (headEnd >= 0)
        r.body = all.mid(headEnd + 4, contentLength >= 0 ? contentLength : -1);
    return r;
}

static QByteArray multipart(const QByteArray &boundary,
                            const QVector<QPair<QString, QByteArray>> &parts)
{
    QByteArray out;
    for (const auto &p : parts)
    {
        out += "--" + boundary + "\r\n";
        out += "Content-Disposition: form-data; name=\"files\"; filename=\"" + p.first.toUtf8() +
               "\"\r\nContent-Type: image/jpeg\r\n\r\n";
        out += p.second;
        out += "\r\n";
    }
    out += "--" + boundary + "--\r\n";
    return out;
}

static bool maskAt(int mask, int row, int col)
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

// 按 ISO/IEC 18004 同时读取两份格式信息；扫码器要求两份一致才能解码
static bool formatCopiesMatch(const QVector<QVector<bool>> &m, int version)
{
    const int s = 17 + 4 * version;
    const int q = 4;
    quint16 c1 = 0;
    quint16 c2 = 0;
    for (int i = 0; i < 15; ++i)
    {
        int r1 = -1, c_1 = -1, r2 = -1, c_2 = -1;
        if (i <= 5)
            r1 = i, c_1 = 8;
        else if (i == 6)
            r1 = 7, c_1 = 8;
        else if (i == 7)
            r1 = 8, c_1 = 8;
        else if (i == 8)
            r1 = 8, c_1 = 7;
        else
            r1 = 8, c_1 = 14 - i;
        if (i <= 7)
            r2 = 8, c_2 = s - 1 - i;
        else
            r2 = s - 15 + i, c_2 = 8;
        if (m.at(q + r1).at(q + c_1))
            c1 |= quint16(1 << i);
        if (m.at(q + r2).at(q + c_2))
            c2 |= quint16(1 << i);
    }
    return c1 == c2 && ((c1 ^ 0x5412) >> 10) <= 7; // 纠错等级 M（00）+ 合法掩码 0..7
}

// 从矩阵反读最终码字（逆转掩码与 Zigzag 放置），用于校验放置顺序与交织/RS 纠错码
static QByteArray readCodewords(const QVector<QVector<bool>> &m, int version)
{
    const int s = 17 + 4 * version;
    const int q = 4;
    QVector<QVector<bool>> func(s, QVector<bool>(s, false));
    const auto mark = [&](int r, int c)
    {
        if (r >= 0 && r < s && c >= 0 && c < s)
            func[r][c] = true;
    };
    const int corners[3][2] = {{0, 0}, {0, s - 7}, {s - 7, 0}};
    for (const auto &corner : corners)
        for (int r = corner[0] - 1; r <= corner[0] + 7; ++r)
            for (int c = corner[1] - 1; c <= corner[1] + 7; ++c)
                mark(r, c);
    for (int i = 8; i < s - 8; ++i)
    {
        mark(6, i);
        mark(i, 6);
    }
    static const int kAlign[] = {0, 18, 22, 26, 30, 34};
    if (version >= 2)
    {
        const int coords[2] = {6, kAlign[version - 1]};
        for (int cr : coords)
            for (int cc : coords)
            {
                if ((cr == 6 && cc == 6) || (cr == 6 && cc == kAlign[version - 1]) ||
                    (cr == kAlign[version - 1] && cc == 6))
                    continue;
                for (int dr = -2; dr <= 2; ++dr)
                    for (int dc = -2; dc <= 2; ++dc)
                        mark(cr + dr, cc + dc);
            }
    }
    for (int i = 0; i <= 5; ++i)
        mark(i, 8);
    mark(7, 8);
    mark(8, 8);
    mark(8, 7);
    for (int i = 9; i < 15; ++i)
        mark(8, 14 - i);
    for (int i = 0; i < 8; ++i)
        mark(8, s - 1 - i);
    for (int i = 8; i < 15; ++i)
        mark(s - 15 + i, 8);
    mark(s - 8, 8);

    // 从第一份格式信息反推掩码编号
    const auto fmtBit = [&](int i) -> bool
    {
        if (i <= 5)
            return m.at(q + i).at(q + 8);
        if (i == 6)
            return m.at(q + 7).at(q + 8);
        if (i == 7)
            return m.at(q + 8).at(q + 8);
        if (i == 8)
            return m.at(q + 8).at(q + 7);
        return m.at(q + 8).at(q + 14 - i);
    };
    quint16 fmt = 0;
    for (int i = 0; i < 15; ++i)
        if (fmtBit(i))
            fmt |= quint16(1 << i);
    const int mask = (fmt ^ 0x5412) >> 10;

    QByteArray bits;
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
                if (!func[row][col])
                {
                    bool dark = m.at(row + q).at(col + q);
                    if (maskAt(mask, row, col))
                        dark = !dark;
                    bits.append(dark ? '1' : '0');
                }
            }
        }
        upward = !upward;
    }
    QByteArray cw;
    for (int i = 0; i + 8 <= bits.size(); i += 8)
    {
        quint8 v = 0;
        for (int k = 0; k < 8; ++k)
            v = quint8((v << 1) | (bits.at(i + k) == '1' ? 1 : 0));
        cw.append(char(v));
    }
    return cw;
}

static quint8 gfMul(quint8 a, quint8 b)
{
    quint8 r = 0;
    while (b)
    {
        if (b & 1)
            r ^= a;
        const bool hi = (a & 0x80) != 0;
        a = quint8(a << 1);
        if (hi)
            a ^= 0x1D;
        b >>= 1;
    }
    return r;
}

static bool rsCheck(const QByteArray &cw, int dataCw, int ecLen)
{
    const int blocks = (cw.size() - dataCw) / ecLen;
    if (blocks < 1 || dataCw + ecLen * blocks != cw.size())
        return false;
    // 反交织
    const int shortData = dataCw / blocks;
    const int longData = shortData + 1;
    const int numLong = dataCw % blocks;
    const int numShort = blocks - numLong;
    QVector<QByteArray> db(blocks), eb(blocks);
    int off = 0;
    for (int b = 0; b < blocks; ++b)
    {
        db[b] = cw.mid(off, b < numShort ? shortData : longData);
        off += db[b].size();
    }
    for (int i = 0; i < ecLen; ++i)
        for (int b = 0; b < blocks; ++b)
            eb[b].append(cw.at(dataCw + i * blocks + b));
    for (int b = 0; b < blocks; ++b)
    {
        QByteArray gen(1, 1);
        quint8 root = 1;
        for (int i = 0; i < ecLen; ++i)
        {
            QByteArray next(gen.size() + 1, 0);
            for (int j = 0; j < gen.size(); ++j)
            {
                next[j] = char(quint8(next[j]) ^ quint8(gen[j]));
                next[j + 1] = char(quint8(next[j + 1]) ^ gfMul(quint8(gen[j]), root));
            }
            gen = next;
            root = gfMul(root, 2);
        }
        QByteArray rem(ecLen, 0);
        for (int i = 0; i < db[b].size(); ++i)
        {
            const quint8 factor = quint8(db[b].at(i)) ^ quint8(rem.at(0));
            rem.remove(0, 1);
            rem.append(char(0));
            for (int j = 0; j < ecLen; ++j)
                rem[j] = char(quint8(rem.at(j)) ^ gfMul(quint8(gen.at(j + 1)), factor));
        }
        if (rem != eb[b])
            return false;
    }
    return true;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    // ---------- 1. QR 编码器 ----------
    {
        const QByteArray url("http://192.168.18.162:9000/");
        const auto m = qrcode::encode(url);
        CHECK(m.size() == 37, "QR version 3 with 4-module quiet zone (29+8=37)");
        CHECK(!m.isEmpty() && !m.first().at(0) && !m.last().last(), "QR quiet zone is light");
        CHECK(formatCopiesMatch(m, 3), "QR both format info copies identical (EC M)");
        QByteArray matrixBits;
        for (int r = 4; r < 33; ++r)
            for (int c = 4; c < 33; ++c)
                matrixBits.append(m.at(r).at(c) ? char('1') : char('0'));
        CHECK(QCryptographicHash::hash(matrixBits, QCryptographicHash::Sha256).toHex() ==
                  QByteArray("c46b6e459f0164deddb0472869679896930e43ad54876ab45f3976a2abaff1c4"),
              "QR matrix matches ISO 18004 reference encoder");
        const auto img = qrcode::makeImage(url, 168);
        CHECK(img.width() == 168 && img.height() == 168 && !img.isNull(), "QR image 168x168");
        // 反读码字，确认模式/长度/内容 + RS 纠错码都正确
        const QByteArray cw = readCodewords(m, 3);
        CHECK(cw.size() == 70, "QR version 3 = 70 codewords (+7 remainder bits)");
        const int len = (quint8(cw.at(0)) >> 4) & 0x0F;
        const int count = ((quint8(cw.at(0)) & 0x0F) << 4) | (quint8(cw.at(1)) >> 4);
        CHECK(len == 4 && count == url.size(), "QR byte mode + length");
        QByteArray decoded;
        for (int i = 0; i < count; ++i)
        {
            quint8 v = 0;
            for (int k = 0; k < 8; ++k)
            {
                const int bit = 12 + i * 8 + k;
                v = quint8((v << 1) | (((quint8(cw.at(bit / 8)) >> (7 - bit % 8)) & 1) != 0));
            }
            decoded.append(char(v));
        }
        CHECK(decoded == url, "QR payload roundtrip");
        CHECK(rsCheck(cw.left(70), 44, 26), "QR Reed-Solomon parity valid");
        CHECK(qrcode::encode(QByteArray(107, 'x')).isEmpty(), "QR over capacity rejected");
        CHECK(qrcode::encode(QByteArray(106, 'x')).size() == 49, "QR version 6 capacity 106");
        CHECK(formatCopiesMatch(qrcode::encode("A"), 1), "QR V1 format copies match");
        CHECK(formatCopiesMatch(qrcode::encode(QByteArray(106, 'x')), 6),
              "QR V6 format copies match");
    }

    // ---------- 2. HTTP 两阶段上传 ----------
    QTemporaryDir recvDir;
    WebUploadServer srv;
    srv.setSaveDir(recvDir.path());
    srv.setComputerName("TEST-PC");
    CHECK(srv.start(49720), "web upload listens on 49720");
    const quint16 port = quint16(srv.port());

    QString arrivedTicket;
    QString arrivedPeer;
    QVector<lanshare::IncomingFile> arrivedFiles;
    int finishedCount = -1;
    QObject::connect(&srv, &WebUploadServer::requestArrived, &app,
                     [&](const QString &ticket, const QString &peer,
                         const QVector<lanshare::IncomingFile> &files, qint64)
                     {
                         arrivedTicket = ticket;
                         arrivedPeer = peer;
                         arrivedFiles = files;
                     });
    QObject::connect(&srv, &WebUploadServer::finished, &app,
                     [&](const QString &, int count, const QString &, const QStringList &)
                     { finishedCount = count; });

    const HttpResp index = httpReq(port, "GET", "/");
    CHECK(index.status == 200 && index.body.contains("扫码传图") &&
              index.body.contains("TEST-PC") && !index.body.contains("__COMPUTER__") &&
              !index.body.contains("http://cdn"),
          "GET / returns inline responsive page without external links");
    CHECK(httpReq(port, "GET", "/secret.txt").status == 404, "unknown path 404");
    CHECK(httpReq(port, "GET", "/api/ticket/nope").status == 404, "unknown ticket 404");

    const QByteArray data1 = QByteArray("FAKEJPEG-DATA-1") + QByteArray(2048, 'A');
    const QByteArray data2 = QByteArray("FAKEPNG-DATA-2") + QByteArray(4096, 'B');
    const QByteArray prepareBody =
        QJsonDocument(
            QJsonObject{
                {QStringLiteral("files"),
                 QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("../../evil.jpg")},
                                        {QStringLiteral("size"), data1.size()}},
                            QJsonObject{{QStringLiteral("name"), QStringLiteral("中文 图.png")},
                                        {QStringLiteral("size"), data2.size()}}}},
                {QStringLiteral("total"), data1.size() + data2.size()}})
            .toJson();
    const HttpResp prep =
        httpReq(port, "POST", "/api/prepare", prepareBody, "application/json; charset=utf-8");
    const QJsonObject prepObj = QJsonDocument::fromJson(prep.body).object();
    const QString ticket = prepObj.value(QStringLiteral("ticket")).toString();
    CHECK(prep.status == 200 && ticket.size() == 32 && arrivedTicket == ticket,
          "prepare returns 32-hex ticket and emits requestArrived");
    CHECK(arrivedPeer.contains(QStringLiteral("网页 · iPad")), "UA parsed as iPad");
    CHECK(arrivedFiles.size() == 2 && arrivedFiles.at(0).name == QStringLiteral("evil.jpg") &&
              arrivedFiles.at(1).name == QStringLiteral("中文 图.png"),
          "prepare sanitizes file names");

    const HttpResp pending = httpReq(port, "GET", "/api/ticket/" + ticket.toUtf8());
    CHECK(pending.status == 200 && pending.body.contains("pending"), "ticket pending");

    const QByteArray boundary = "----WebUploadTestBoundary";
    const QByteArray mp = multipart(boundary, {{QStringLiteral("../../evil.jpg"), data1},
                                               {QStringLiteral("中文 图.png"), data2}});
    const HttpResp early = httpReq(port, "POST", "/api/upload/" + ticket.toUtf8(), mp,
                                   "multipart/form-data; boundary=" + boundary);
    CHECK(early.status == 409, "upload before accept rejected with 409");

    srv.reject(ticket);
    const HttpResp rejected = httpReq(port, "GET", "/api/ticket/" + ticket.toUtf8());
    CHECK(rejected.status == 200 && rejected.body.contains("rejected"), "reject updates ticket");
    CHECK(finishedCount == 0, "reject emits finished(0)");

    // 第二轮：确认后上传
    const HttpResp prep2 =
        httpReq(port, "POST", "/api/prepare", prepareBody, "application/json; charset=utf-8");
    const QString ticket2 =
        QJsonDocument::fromJson(prep2.body).object().value(QStringLiteral("ticket")).toString();
    srv.accept(ticket2);
    const HttpResp accepted = httpReq(port, "GET", "/api/ticket/" + ticket2.toUtf8());
    CHECK(accepted.status == 200 && accepted.body.contains("accepted"), "accept updates ticket");
    const HttpResp done = httpReq(port, "POST", "/api/upload/" + ticket2.toUtf8(), mp,
                                  "multipart/form-data; boundary=" + boundary);
    CHECK(done.status == 200 && done.body.contains("\"count\":2"), "accepted multipart upload 200");
    const QString p1 = recvDir.filePath(QStringLiteral("evil.jpg"));
    const QString p2 = recvDir.filePath(QStringLiteral("中文 图.png"));
    const auto readFile = [](const QString &path) -> QByteArray
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };
    CHECK(QFile::exists(p1) && readFile(p1) == data1, "sanitized file1 landed intact");
    CHECK(QFile::exists(p2) && readFile(p2) == data2, "UTF-8 file2 landed intact");
    CHECK(!QFile::exists(p1 + QStringLiteral(".part")) &&
              !QFile::exists(p2 + QStringLiteral(".part")),
          "no .part residue");
    CHECK(finishedCount == 2, "finished count = 2");

    // 限额：超过 200 张 / 500 MB
    QJsonArray tooMany;
    for (int i = 0; i < 201; ++i)
        tooMany.append(QJsonObject{{QStringLiteral("name"), QStringLiteral("a.jpg")},
                                   {QStringLiteral("size"), 100}});
    const HttpResp overCount =
        httpReq(port, "POST", "/api/prepare",
                QJsonDocument(QJsonObject{{QStringLiteral("files"), tooMany}}).toJson(),
                "application/json; charset=utf-8");
    CHECK(overCount.status == 400, "more than 200 files rejected");
    const HttpResp overSize = httpReq(
        port, "POST", "/api/prepare",
        QJsonDocument(
            QJsonObject{{QStringLiteral("files"),
                         QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("big.jpg")},
                                                {QStringLiteral("size"), 600LL * 1024 * 1024}}}}})
            .toJson(),
        "application/json; charset=utf-8");
    CHECK(overSize.status == 413, "over 500MB batch rejected");

    srv.stop();
    CHECK(!srv.running() && httpReq(port, "GET", "/").status == 0, "stop closes listener");

    if (g_fail == 0)
    {
        fprintf(stderr, "ALL PASS\n");
        return 0;
    }
    fprintf(stderr, "%d FAILURES\n", g_fail);
    return 1;
}
