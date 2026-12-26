#include "core/lanshare/sender.h"

#include "core/lanshare/protocol.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QTcpSocket>
#include <QTimer>

namespace lanshare
{

namespace
{
constexpr int kConnectMs = 3 * 1000;
constexpr int kHandshakeMs = 35 * 1000; // 接收端 UI 决策最长 30 秒，要比它长
constexpr int kIdleMs = 30 * 1000;
constexpr qint64 kChunk = 2 * 1024 * 1024;
} // namespace

LanSender::LanSender(QObject *parent) : QObject(parent)
{
    m_sock = new QTcpSocket(this);
    m_watch = new QTimer(this);
    m_watch->setSingleShot(true);

    connect(m_sock, &QTcpSocket::connected, this,
            [this]()
            {
                // Qt5 Windows 在 connectToHost 之前设置 socket 选项会被忽略，必须建连后再调
                tuneTcpSocket(m_sock);
                // 组 hello：只统计打得开的文件
                QJsonArray arr;
                for (const Job &j : m_jobs)
                    arr.append(QJsonObject{{QStringLiteral("name"), j.name},
                                           {QStringLiteral("size"), double(j.size)}});
                QJsonObject hello;
                hello.insert(QStringLiteral("t"), QStringLiteral("hello"));
                hello.insert(QStringLiteral("v"), 1);
                hello.insert(QStringLiteral("name"), QSysInfo::machineHostName());
                hello.insert(QStringLiteral("files"), arr);
                m_sock->write(encodeFrame(hello));
                m_st = WaitAccept;
                m_errorStage = QStringLiteral("对方无响应");
                watchdog(kHandshakeMs);
            });
    connect(m_sock, &QTcpSocket::bytesWritten, this,
            [this](qint64 n)
            {
                // WaitAck 也要记账：小文件的整个 body 会在 nextFile() 里同步写完，
                // 状态先切到 WaitAck，bytesWritten 之后才到；不带上它进度会停在 0
                if (m_st == WriteBody || m_st == WaitAck)
                {
                    m_sent += n;
                    const qint64 now = QDateTime::currentMSecsSinceEpoch();
                    // 每个 TCP 分段都发 progress 会让 UI 每秒重绘数百次并反过来拖慢吞吐；
                    // 80ms 或 256KB 节流一次，文件收尾时无条件补发
                    if (now - m_lastProgressMs >= 80 ||
                        m_sent - m_lastProgressBytes >= 256 * 1024 ||
                        (m_st == WaitAck && m_sock->bytesToWrite() == 0))
                    {
                        m_lastProgressMs = now;
                        m_lastProgressBytes = m_sent;
                        emit progress(m_sent, m_total);
                    }
                    // 有字节进展就给看门狗续命：看门狗只管"没有进展"，
                    // 不能按传输总时长算，否则慢网络传大文件会在半路被误杀
                    if (now - m_lastWatchMs >= 100)
                    {
                        m_lastWatchMs = now;
                        m_watch->start(kIdleMs);
                    }
                }
                if (m_st == WriteBody)
                    writeNextChunk();
            });
    connect(m_sock, &QTcpSocket::readyRead, this,
            [this]()
            {
                m_buf.append(m_sock->readAll());
                while (m_st == WaitAccept || m_st == WaitAck || m_st == WaitBye)
                {
                    QJsonObject frame;
                    if (!decodeFrame(m_buf, &frame))
                        return;
                    if (frame.isEmpty())
                    {
                        fail(QStringLiteral("协议错误"));
                        return;
                    }
                    const QString t = frame.value(QStringLiteral("t")).toString();
                    if (m_st == WaitAccept && t == QLatin1String("accept"))
                    {
                        m_index = -1;
                        nextFile();
                        return;
                    }
                    if (m_st == WaitAccept && t == QLatin1String("reject"))
                    {
                        const QString reason = frame.value(QStringLiteral("reason")).toString();
                        emit rejected(reason);
                        QString msg;
                        if (reason == QLatin1String("disabled"))
                            msg = QStringLiteral("对方已关闭接收");
                        else if (reason == QLatin1String("busy"))
                            msg = QStringLiteral("对方没有及时确认");
                        else if (reason == QLatin1String("badType"))
                            msg = QStringLiteral("对方拒收非图片文件");
                        else if (reason == QLatin1String("user"))
                            msg = QStringLiteral("对方拒绝了本次传输");
                        else
                            msg = QStringLiteral("对方拒绝了本次传输（%1）").arg(reason);
                        fail(msg, /*silent=*/true);
                        return;
                    }
                    if (m_st == WaitAck && t == QLatin1String("ack"))
                    {
                        const bool ok = frame.value(QStringLiteral("ok")).toBool();
                        if (!ok)
                        {
                            const QString err = frame.value(QStringLiteral("error")).toString();
                            fail(err == QLatin1String("diskError")
                                     ? QStringLiteral("对方磁盘写入失败")
                                     : QStringLiteral("对方接收失败"));
                            return;
                        }
                        ++m_confirmed;
                        nextFile();
                        return;
                    }
                    if (m_st == WaitBye && t == QLatin1String("bye"))
                    {
                        m_st = Idle;
                        m_watch->stop();
                        m_sock->disconnectFromHost();
                        emit finished(m_confirmed, QString());
                        return;
                    }
                    fail(QStringLiteral("协议错误"));
                    return;
                }
            });
    connect(m_sock, &QTcpSocket::errorOccurred, this,
            [this](QAbstractSocket::SocketError)
            {
                if (m_st == Idle)
                    return;
                fail(m_st == Connecting ? QStringLiteral("无法连接对方（可能没开接收或防火墙拦截）")
                                        : QStringLiteral("连接中断"));
            });
    connect(m_watch, &QTimer::timeout, this,
            [this]()
            {
                if (m_st == Idle)
                    return;
                fail(m_errorStage + QStringLiteral("（超时）"));
            });
}

LanSender::~LanSender()
{
    m_sock->abort();
}

void LanSender::sendTo(const QString &host, int port, const QStringList &paths)
{
    if (m_st != Idle)
    {
        emit finished(0, QStringLiteral("已有传输在进行"));
        return;
    }
    m_jobs.clear();
    m_total = 0;
    for (const QString &p : paths)
    {
        const QFileInfo fi(p);
        if (!fi.isFile() || !fi.isReadable())
            continue;
        Job j;
        j.path = p;
        j.name = fi.fileName();
        j.size = fi.size();
        if (j.size <= 0 || j.size > kMaxFileSize)
            continue;
        m_jobs.append(j);
        m_total += j.size;
    }
    if (m_jobs.isEmpty() || m_jobs.size() > kMaxFiles)
    {
        emit finished(0, QStringLiteral("没有可发送的文件"));
        return;
    }

    m_sent = 0;
    m_lastProgressMs = 0;
    m_lastProgressBytes = 0;
    m_lastWatchMs = 0;
    m_confirmed = 0;
    m_index = -1;
    m_fileRemaining = 0;
    m_st = Connecting;
    m_errorStage = QStringLiteral("连接对方");
    watchdog(kConnectMs);
    m_sock->connectToHost(host, quint16(port));
}

void LanSender::cancel()
{
    if (m_st == Idle)
        return;
    fail(QStringLiteral("已取消"), /*silent=*/true);
}

void LanSender::fail(const QString &error, bool silent)
{
    Q_UNUSED(silent);
    m_st = Idle;
    m_watch->stop();
    // 不能在 readyRead 处理器里直接 abort 同一个 socket：
    // Qt5.15 Win32 分发器返回 canReadNotification 时会访问已释放的
    // socketEngine 导致段错误。排队到下一轮事件循环再断。
    QMetaObject::invokeMethod(m_sock, &QTcpSocket::abort, Qt::QueuedConnection);
    emit finished(m_confirmed, error);
}

void LanSender::nextFile()
{
    if (m_index + 1 >= m_jobs.size())
    {
        m_sock->write(encodeFrame(QJsonObject{{QStringLiteral("t"), QStringLiteral("done")}}));
        m_st = WaitBye;
        m_errorStage = QStringLiteral("对方无响应");
        watchdog(kIdleMs);
        return;
    }
    ++m_index;
    const Job &j = m_jobs.at(m_index);
    m_file = std::make_unique<QFile>(j.path);
    if (!m_file->open(QIODevice::ReadOnly))
    {
        fail(QStringLiteral("无法读取本地文件 %1").arg(j.name));
        return;
    }
    m_fileRemaining = j.size;
    emit fileStarted(m_index, m_jobs.size(), j.name);
    m_sock->write(encodeFrame(QJsonObject{{QStringLiteral("t"), QStringLiteral("file")},
                                          {QStringLiteral("i"), m_index},
                                          {QStringLiteral("size"), double(j.size)}}));
    m_st = WriteBody;
    m_errorStage = QStringLiteral("传输中");
    watchdog(kIdleMs);
    writeNextChunk();
}

void LanSender::writeNextChunk()
{
    if (m_st != WriteBody || m_fileRemaining <= 0)
        return;
    // 套接字写缓冲积累过多就暂停，等 bytesWritten 再续（自然的背压）
    if (m_sock->bytesToWrite() > 4 * kChunk)
        return;
    while (m_fileRemaining > 0 && m_sock->bytesToWrite() <= 4 * kChunk)
    {
        const qint64 want = qMin<qint64>(kChunk, m_fileRemaining);
        const QByteArray chunk = m_file->read(want);
        if (chunk.isEmpty())
        {
            fail(QStringLiteral("读取本地文件失败"));
            return;
        }
        m_sock->write(chunk);
        m_fileRemaining -= chunk.size();
    }
    if (m_fileRemaining <= 0)
    {
        m_file.reset(); // 发完，等 ack
        m_st = WaitAck; // 必须切走，否则 readyRead 会把 ack 帧丢弃
        watchdog(kIdleMs);
    }
}

void LanSender::watchdog(int ms)
{
    m_watch->start(ms);
}

} // namespace lanshare
