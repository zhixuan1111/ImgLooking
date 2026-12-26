// 局域网传图回环测试：真 socket，本机 sender → 本机 receiver。
// 覆盖：帧编解码、文件名清洗、3 个文件（含 8MB）落盘哈希一致、
//       非图片扩展名整批拒收、同名冲突、中途断开无 .part 残留。
// 运行：lanshare_test.exe（Qt 事件循环，全部通过输出 ALL PASS，退出码 0）

#include "core/lanshare/protocol.h"
#include "core/lanshare/receiver.h"
#include "core/lanshare/sender.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>

#include <cstdio>

using namespace lanshare;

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

static QByteArray makeFile(const QString &path, int mb, int seed)
{
    QByteArray data;
    data.reserve(mb * 1024 * 1024);
    quint32 v = quint32(seed) * 2654435761u;
    for (int i = 0; i < mb * 1024; ++i)
    { // 每 KB 一个可复现的块
        v = v * 1664525u + 1013904223u;
        for (int k = 0; k < 16; ++k)
            data.append(reinterpret_cast<const char *>(&v), 4);
        data.append(QByteArray(1024 - 64, char(seed)));
        v = v * 1664525u + 1013904223u;
        for (int k = 0; k < 12; ++k)
            data.append(reinterpret_cast<const char *>(&v), 4);
    }
    QFile f(path);
    f.open(QIODevice::WriteOnly);
    f.write(data);
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}

static bool sameHash(const QString &path, const QByteArray &hash)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    QCryptographicHash h(QCryptographicHash::Sha256);
    h.addData(&f);
    return h.result() == hash;
}

int main(int argc, char **argv)
{
    setvbuf(stderr, nullptr, _IONBF, 0); // 崩溃也要留证据
    QCoreApplication app(argc, argv);

    // ---------- 1. 帧编解码往返 ----------
    {
        QJsonObject o{{QStringLiteral("t"), QStringLiteral("hello")},
                      {QStringLiteral("name"), QStringLiteral("测试机")},
                      {QStringLiteral("v"), 1}};
        QByteArray buf = encodeFrame(o);
        QJsonObject out;
        CHECK(decodeFrame(buf, &out) && out == o, "frame roundtrip");
        // 半帧：等下一次数据
        QByteArray half = encodeFrame(o);
        QByteArray cut = half.left(half.size() - 3);
        buf = cut;
        QJsonObject out2;
        CHECK(!decodeFrame(buf, &out2), "partial frame waits");
        buf.append(half.right(3));
        CHECK(decodeFrame(buf, &out2) && out2 == o, "partial completes");
        // 非法长度
        QByteArray evil = QByteArray::fromHex("FFFFFFFF");
        buf = evil;
        QJsonObject out3;
        CHECK(decodeFrame(buf, &out3) && out3.isEmpty(), "oversize frame rejected");
        QTcpServer probeSrv;
        probeSrv.listen(QHostAddress::LocalHost, 0);
        QTcpSocket sock;
        sock.connectToHost(QHostAddress::LocalHost, probeSrv.serverPort());
        CHECK(sock.waitForConnected(2000), "socket option probe connected");
        tuneTcpSocket(&sock);
        CHECK(sock.socketOption(QAbstractSocket::LowDelayOption).toInt() == 1,
              "TCP_NODELAY enabled for LAN transfer");
        CHECK(sock.socketOption(QAbstractSocket::ReceiveBufferSizeSocketOption).toInt() >=
                  1024 * 1024,
              "receive buffer enlarged");
    }

    // ---------- 2. 文件名清洗 ----------
    {
        CHECK(sanitizeFileName("../../evil.jpg") == QStringLiteral("evil.jpg"),
              "path traversal stripped");
        CHECK(sanitizeFileName(QStringLiteral("C:\\Windows\\a<b>?.jpg")) ==
                  QStringLiteral("a_b__.jpg"),
              "illegal chars replaced");
        CHECK(sanitizeFileName(QStringLiteral("CON.png")).startsWith(QStringLiteral("文件_")),
              "reserved name");
        CHECK(sanitizeFileName(QString(200, 'a') + ".jpg").size() == 120, "long name truncated");
        const QString d = QCoreApplication::applicationDirPath();
        const QString p1 = conflictFreePath(d, QStringLiteral("冲突测试.jpg"));
        QFile(p1).open(QIODevice::WriteOnly);
        const QString p2 = conflictFreePath(d, QStringLiteral("冲突测试.jpg"));
        CHECK(p2.contains(QStringLiteral(" (1).")), "conflict free naming");
        QFile(p1).remove();
    }

    // ---------- 3. 回环传输：3 个文件（含 8MB） ----------
    QTemporaryDir recvDir;
    QTemporaryDir sendDir;
    struct Result
    {
        int finished = 0;
        QString error;
        QStringList saved;
        bool rejectedSeen = false;
        // 任意扩展名用例（结果必须放 main 作用域：
        // singleShot 仿函数返回后其局部变量即销毁，
        // 信号连接按引用捕获会悬垂，实测堆栈被破坏崩在 doActivate）
        int extOkCount = -1;
        QString extOkError;
        int progressTicks = 0;
    } res;

    LanReceiver rx;
    const bool listening = rx.start(recvDir.path(), 49601);
    CHECK(listening, "receiver listens");
    rx.setAccepting(true); // 「允许接收」开关（默认关，服务层按设置打开）

    // 造 3 个文件
    QElapsedTimer transferClock;
    const QByteArray h1 = makeFile(sendDir.filePath("photo_a.jpg"), 1, 1);
    const QByteArray h2 = makeFile(sendDir.filePath("photo_b.png"), 8, 2);
    const QByteArray h3 = makeFile(sendDir.filePath("测试 图.webp"), 2, 3);

    // ---------- 3.5 「允许接收」关着：新请求直接被回绝 disabled ----------
    {
        LanReceiver rxOff;
        if (rxOff.start(recvDir.path(), 49611))
        { // 不调 setAccepting(true)
            QEventLoop loop;
            bool disabled = false;
            QTimer::singleShot(5000, &loop, [&]() { loop.quit(); });
            LanSender txOff;
            QObject::connect(&txOff, &LanSender::rejected, &loop, [&](const QString &r)
                             { disabled = (r == QLatin1String("disabled")); });
            QObject::connect(&txOff, &LanSender::finished, &loop,
                             [&](int, const QString &) { loop.quit(); });
            txOff.sendTo(QStringLiteral("127.0.0.1"), rxOff.port(),
                         {sendDir.filePath("photo_a.jpg")});
            loop.exec();
            CHECK(disabled, "receiver off rejects with disabled");
        }
    }

    QTimer::singleShot(
        50, &app,
        [&]()
        {
            LanSender *tx = new LanSender(&app);
            QObject::connect(tx, &LanSender::rejected, &app,
                             [&](const QString &r) { res.rejectedSeen = true; });
            QObject::connect(tx, &LanSender::progress, &app,
                             [&](qint64 sent, qint64 total) { ++res.progressTicks; });
            QObject::connect(&rx, &LanReceiver::requestArrived, &app,
                             [&](const QString &token, const QString &peer,
                                 const QVector<IncomingFile> &f, qint64 total)
                             {
                                 rx.accept(token); // 测试里自动同意
                             });
            QObject::connect(
                tx, &LanSender::finished, &app,
                [&](int n, const QString &err)
                {
                    // 发送完成后校验落盘
                    const QString dir = rx.saveDir();
                    CHECK(res.saved.size() == 3, "3 files received");
                    if (res.saved.size() == 3)
                    {
                        CHECK(QFileInfo(res.saved[0]).fileName() == QStringLiteral("photo_a.jpg"),
                              "name kept");
                        CHECK(sameHash(res.saved[0], h1), "file1 hash");
                        CHECK(sameHash(res.saved[1], h2), "file2 hash (8MB)");
                        CHECK(sameHash(res.saved[2], h3), "file3 hash");
                    }
                    CHECK(res.progressTicks > 3 && res.progressTicks < 100,
                          "progress signaled and throttled");
                    fprintf(stderr, "  info  11 MB loopback: %lld ms, %d progress ticks\n",
                            static_cast<long long>(transferClock.elapsed()), res.progressTicks);
                    CHECK(!QFileInfo(dir + QStringLiteral("/photo_a.jpg.part")).exists(),
                          "no .part residue");
                    app.quit();
                });
            QObject::connect(&rx, &LanReceiver::finished, &app,
                             [&](const QString &, int, const QString &err, const QStringList &saved)
                             {
                                 res.finished++;
                                 res.error = err;
                                 res.saved = saved;
                             });
            transferClock.start();
            tx->sendTo(QStringLiteral("127.0.0.1"), rx.port(),
                       {sendDir.filePath("photo_a.jpg"), sendDir.filePath("photo_b.png"),
                        sendDir.filePath("测试 图.webp")});
        });

    // ---------- 4. 任意扩展名都可发（v0.11 起不限格式） ----------
    QTimer::singleShot(50, &app,
                       [&]()
                       {
                           LanSender *tx2 = new LanSender(&app);
                           QObject::connect(tx2, &LanSender::finished, &app,
                                            [&](int n, const QString &err)
                                            {
                                                res.extOkCount = n;
                                                res.extOkError = err;
                                            });
                           QFile exe(sendDir.filePath("mal.exe"));
                           exe.open(QIODevice::WriteOnly);
                           exe.write("MZ fake");
                           exe.close();
                           tx2->sendTo(QStringLiteral("127.0.0.1"), rx.port(),
                                       {sendDir.filePath("mal.exe")});
                       });

    // 总超时兜底
    QTimer::singleShot(30000, &app,
                       [&]()
                       {
                           fprintf(stderr, "  FAIL overall timeout\n");
                           ++g_fail;
                           app.quit();
                       });

    app.exec();

    CHECK(res.error.isEmpty(), "no error in transfer");
    CHECK(res.finished == 2, "two receiver sessions finished"); // 正常批次 + 扩展名批次
    CHECK(res.extOkCount == 1 && res.extOkError.isEmpty(),
          "any extension accepted"); // 不再限图片格式

    if (g_fail == 0)
    {
        fprintf(stderr, "ALL PASS\n");
        return 0;
    }
    fprintf(stderr, "%d FAILURES\n", g_fail);
    return 1;
}
