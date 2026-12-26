#include "core/lanshare/receiver.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUuid>

namespace lanshare
{

// ---------------------------------------------------------------------------
// 每连接状态机。Conn 以 QObject 承载并作为所有回调的 connect 上下文：
// 连接销毁时回调自动断开，不会出现悬垂指针。
// ---------------------------------------------------------------------------
struct LanReceiver::Conn : QObject
{
    explicit Conn(QObject *parent) : QObject(parent)
    {
    }
    enum St
    {
        WaitHello,
        WaitDecision,
        WaitFileHeader,
        WaitFileBody,
        WaitDone
    };

    QTcpSocket *sock = nullptr;
    QByteArray buf;
    QString token;
    QString peerName;
    St st = WaitHello;
    QVector<IncomingFile> files;
    int index = -1;       // 当前收到第几个文件（file 头帧声明）
    QFile file;           // 当前 .part 文件
    qint64 remaining = 0; // 当前文件还差多少字节
    qint64 fileTotal = 0;
    int received = 0;  // 已成功落盘数
    QStringList saved; // 已落盘的完整路径
    QString dir;
    QTimer *watch = nullptr; // 决策 35s / 传输闲置 30s
    qint64 lastProgressMs = 0;
    qint64 lastProgressBytes = 0;
    qint64 lastWatchMs = 0;
};

namespace
{
constexpr int kDecisionMs = 35 * 1000; // 等 UI 决策上限（UI 倒计时 30 秒 + 余量）
constexpr int kIdleMs = 30 * 1000;     // 传输中无字节进展的上限
constexpr qint64 kChunk = 2 * 1024 * 1024;
} // namespace

LanReceiver::LanReceiver(QObject *parent) : QObject(parent)
{
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this,
            [this]()
            {
                while (QTcpSocket *s = m_server->nextPendingConnection())
                {
                    auto *c = new Conn(this); // 随接收器销毁
                    c->sock = s;
                    tuneTcpSocket(s);
                    c->token = QUuid::createUuid().toString(QUuid::WithoutBraces);
                    c->dir = m_dir;
                    c->watch = new QTimer(c);
                    c->watch->setSingleShot(true);
                    connect(c->watch, &QTimer::timeout, c,
                            [this, c]()
                            {
                                if (c->st == Conn::WaitHello || c->st == Conn::WaitDecision)
                                {
                                    // 一直没等到确认（UI 应在 30 秒内问用户，这里兜底）
                                    c->sock->write(encodeFrame(QJsonObject{
                                        {QStringLiteral("t"), QStringLiteral("reject")},
                                        {QStringLiteral("reason"), QStringLiteral("busy")}}));
                                    c->sock->flush();
                                    emit finished(c->token, c->received, QStringLiteral("确认超时"),
                                                  c->saved);
                                }
                                else
                                {
                                    emit finished(c->token, c->received, QStringLiteral("传输超时"),
                                                  c->saved);
                                }
                                finishConn(c);
                            });
                    connect(s, &QTcpSocket::disconnected, c,
                            [this, c]()
                            {
                                // 半途断开：正常走完的是 WaitDone 之外的状态
                                if (c->st != Conn::WaitDone)
                                    emit finished(c->token, c->received, QStringLiteral("连接中断"),
                                                  c->saved);
                                finishConn(c);
                            });
                    connect(s, &QTcpSocket::readyRead, c, [this, c]() { onReadyRead(c); });
                    m_conns.append(c);
                }
            });
}

LanReceiver::~LanReceiver()
{
    stop();
}

bool LanReceiver::start(const QString &saveDir, int preferredPort)
{
    m_dir = saveDir;
    for (int p = preferredPort; p < preferredPort + 10; ++p)
    {
        if (m_server->listen(QHostAddress::AnyIPv4, quint16(p)))
        {
            m_port = p;
            return true;
        }
    }
    qWarning("lanshare recv: no free TCP port in [%d, %d)", preferredPort, preferredPort + 10);
    return false;
}

void LanReceiver::stop()
{
    if (m_server->isListening())
        m_server->close();
    const auto conns = m_conns;
    m_conns.clear();
    for (Conn *c : conns)
    {
        c->sock->abort();
        c->sock->deleteLater();
        c->deleteLater();
    }
}

// 统一的连接收尾：先摘掉以 c 为上下文的所有回调（abort 会同步触发
// disconnected，不摘会重入），再 abort。对象销毁延迟 5 秒 —— Win32 分发器的
// 事件队列里可能还挂着这条 socket 的 QReadNotifier 事件，立刻 deleteLater
// 会在排空队列时崩在 doActivate（实测），等事件彻底排空后再删最稳。
void LanReceiver::finishConn(Conn *c)
{
    if (!m_conns.contains(c))
        return;
    c->sock->disconnect(c);
    if (c->file.isOpen())
    {
        c->file.close();
        c->file.remove(); // 清掉 .part 残留，不让半截图留在接收目录
    }
    // 拒收/中断常发生在本 socket 的 readyRead 处理器里，直接 abort 会崩
    // （见 sender.cpp fail() 注释），同样排队处理
    QMetaObject::invokeMethod(c->sock, &QTcpSocket::abort, Qt::QueuedConnection);
    m_conns.removeOne(c);
    QTimer::singleShot(5000, this,
                       [c]()
                       {
                           c->sock->deleteLater();
                           c->deleteLater();
                       });
}

LanReceiver::Conn *LanReceiver::connFor(const QString &token)
{
    for (Conn *c : m_conns)
        if (c->token == token)
            return c;
    return nullptr;
}

void LanReceiver::accept(const QString &token)
{
    Conn *c = connFor(token);
    if (!c || c->st != Conn::WaitDecision)
        return;
    QDir().mkpath(m_dir);
    c->st = Conn::WaitFileHeader;
    c->sock->write(
        encodeFrame(QJsonObject{{QStringLiteral("t"), QStringLiteral("accept")},
                                {QStringLiteral("dir"), QDir::toNativeSeparators(m_dir)}}));
    c->watch->start(kIdleMs);
}

void LanReceiver::reject(const QString &token, const QString &reason)
{
    Conn *c = connFor(token);
    if (!c || c->st != Conn::WaitDecision)
        return;
    QJsonObject o;
    o.insert(QStringLiteral("t"), QStringLiteral("reject"));
    o.insert(QStringLiteral("reason"), reason.isEmpty() ? QStringLiteral("user") : reason);
    c->sock->write(encodeFrame(o));
    c->sock->flush();
    emit finished(token, 0, QString(), QStringList());
    finishConn(c);
}

void LanReceiver::cancel(const QString &token)
{
    Conn *c = connFor(token);
    if (!c)
        return;
    emit finished(c->token, c->received, QStringLiteral("已取消"), c->saved);
    finishConn(c);
}

void LanReceiver::onReadyRead(Conn *c)
{
    c->buf.append(c->sock->readAll());

    for (;;)
    {
        if (c->st == Conn::WaitFileBody)
        {
            drainBody(c);
            return; // 字节流阶段由 drainBody 推进；文件收完它会把状态切回去
        }
        QJsonObject frame;
        if (!decodeFrame(c->buf, &frame))
            return; // 帧没收齐，等下次数据
        if (frame.isEmpty() || !stepFrame(c, frame))
            return; // 协议错误或连接已收尾
    }
}

// 返回 false 表示连接已关闭
bool LanReceiver::stepFrame(Conn *c, const QJsonObject &frame)
{
    const QString t = frame.value(QStringLiteral("t")).toString();

    if (c->st == Conn::WaitHello && t == QLatin1String("hello"))
    {
        // 「允许接收」关着：直接回绝，别让发送端干等（开关语义要一致）
        if (!m_accepting)
        {
            sendReject(c, QStringLiteral("disabled"));
            emit finished(c->token, 0, QStringLiteral("已关闭接收"), QStringList());
            finishConn(c);
            return false;
        }
        c->peerName = frame.value(QStringLiteral("name")).toString();
        if (c->peerName.isEmpty())
            c->peerName = QStringLiteral("未知设备");
        if (!parseFileList(frame, &c->files))
        {
            sendReject(c, QStringLiteral("badRequest"));
            emit finished(c->token, 0, QStringLiteral("请求格式非法"), QStringList());
            finishConn(c);
            return false;
        }
        c->st = Conn::WaitDecision;
        c->watch->start(kDecisionMs);
        qint64 total = 0;
        for (const IncomingFile &f : c->files)
            total += f.size;
        emit requestArrived(c->token, c->peerName, c->files, total);
        return true;
    }

    if (c->st == Conn::WaitFileHeader && t == QLatin1String("file"))
    {
        const int i = frame.value(QStringLiteral("i")).toInt(-1);
        const qint64 size = qint64(frame.value(QStringLiteral("size")).toDouble());
        if (i < 0 || i >= c->files.size() || size <= 0 || size > kMaxFileSize)
        {
            emit finished(c->token, c->received, QStringLiteral("文件清单不匹配"), c->saved);
            finishConn(c);
            return false;
        }
        c->index = i;
        c->fileTotal = size;
        c->remaining = size;
        c->lastProgressMs = 0;
        c->lastProgressBytes = 0;
        c->lastWatchMs = 0;
        const QString finalPath = conflictFreePath(c->dir, sanitizeFileName(c->files.at(i).name));
        c->file.setFileName(finalPath + QStringLiteral(".part"));
        if (!c->file.open(QIODevice::WriteOnly))
        {
            emit finished(c->token, c->received, QStringLiteral("无法写入接收目录"), c->saved);
            finishConn(c);
            return false;
        }
        c->st = Conn::WaitFileBody;
        drainBody(c);
        return true;
    }

    if (c->st == Conn::WaitDone && t == QLatin1String("done"))
    {
        c->sock->write(encodeFrame(QJsonObject{{QStringLiteral("t"), QStringLiteral("bye")},
                                               {QStringLiteral("received"), c->received}}));
        c->sock->flush();
        emit finished(c->token, c->received, QString(), c->saved);
        finishConn(c);
        return false;
    }

    emit finished(c->token, c->received, QStringLiteral("协议错误"), c->saved);
    finishConn(c);
    return false;
}

void LanReceiver::sendReject(Conn *c, const QString &reason)
{
    c->sock->write(encodeFrame(QJsonObject{{QStringLiteral("t"), QStringLiteral("reject")},
                                           {QStringLiteral("reason"), reason}}));
    c->sock->flush();
}

void LanReceiver::drainBody(Conn *c)
{
    while (c->remaining > 0)
    {
        QByteArray chunk;
        if (!c->buf.isEmpty())
        {
            // file 头帧解析时，body 前段可能已经随包进了缓冲，必须先吃掉
            const qint64 want = qMin<qint64>(qint64(c->buf.size()), c->remaining);
            chunk = c->buf.left(int(want));
            c->buf.remove(0, int(want));
        }
        else if (c->sock->bytesAvailable() > 0)
        {
            chunk = c->sock->read(qMin<qint64>(kChunk, c->remaining));
        }
        else
        {
            break;
        }
        if (chunk.isEmpty())
            break;
        if (c->file.write(chunk) != chunk.size())
        {
            emit finished(c->token, c->received, QStringLiteral("写入接收目录失败"), c->saved);
            finishConn(c);
            return;
        }
        c->remaining -= chunk.size();
        const qint64 done = c->fileTotal - c->remaining;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        // 每个 TCP 分段都重启定时器 + 发进度信号会拖垮吞吐：节流到 100ms / 256KB
        if (now - c->lastWatchMs >= 100)
        {
            c->lastWatchMs = now;
            c->watch->start(kIdleMs);
        }
        if (c->remaining == 0 || now - c->lastProgressMs >= 80 ||
            done - c->lastProgressBytes >= 256 * 1024)
        {
            c->lastProgressMs = now;
            c->lastProgressBytes = done;
            emit fileProgress(c->token, c->index, done, c->fileTotal);
        }
    }
    if (c->remaining > 0)
        return; // 数据没到齐，等下次 readyRead

    if (c->file.isOpen())
    {
        c->file.close();
        // .part → 正式名，原子落盘（".part" 是我们自己加的 5 字节后缀）
        QString finalPath = c->file.fileName();
        finalPath.chop(5);
        QFile::remove(finalPath); // conflictFreePath 已保证不覆盖，防竞态双保险
        if (!QFile::rename(c->file.fileName(), finalPath))
        {
            emit finished(c->token, c->received, QStringLiteral("落盘失败"), c->saved);
            finishConn(c);
            return;
        }
        ++c->received;
        c->saved.append(finalPath);
        c->sock->write(
            encodeFrame(QJsonObject{{QStringLiteral("t"), QStringLiteral("ack")},
                                    {QStringLiteral("i"), c->index},
                                    {QStringLiteral("ok"), true},
                                    {QStringLiteral("saved"), QFileInfo(finalPath).fileName()}}));
        c->st = (c->index + 1 < c->files.size()) ? Conn::WaitFileHeader : Conn::WaitDone;
        c->watch->start(kIdleMs);
    }
}

} // namespace lanshare
