#include "core/lanshare/webupload.h"

#include "core/lanshare/service.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUuid>

#include <algorithm>

namespace
{
constexpr qint64 kMaxBatchBytes = 500LL * 1024 * 1024; // 单批总量 500 MB
constexpr int kMaxPrepareBody = 256 * 1024;
constexpr int kMaxPartHeader = 8 * 1024;
constexpr int kMaxRequestHead = 16 * 1024;
constexpr qint64 kTicketTtlMs = 60 * 1000;
constexpr int kIdleMs = 30 * 1000;
constexpr qint64 kChunk = 1024 * 1024;

QString htmlEscape(const QString &s)
{
    QString out = s;
    out.replace(QLatin1Char('&'), QStringLiteral("&amp;"));
    out.replace(QLatin1Char('<'), QStringLiteral("&lt;"));
    out.replace(QLatin1Char('>'), QStringLiteral("&gt;"));
    out.replace(QLatin1Char('"'), QStringLiteral("&quot;"));
    return out;
}

QByteArray statusText(int code)
{
    switch (code)
    {
    case 200:
        return "OK";
    case 400:
        return "Bad Request";
    case 403:
        return "Forbidden";
    case 404:
        return "Not Found";
    case 409:
        return "Conflict";
    case 413:
        return "Payload Too Large";
    default:
        return "Internal Server Error";
    }
}

QByteArray httpResponse(int status, const QByteArray &body, const QByteArray &contentType)
{
    QByteArray out = "HTTP/1.1 " + QByteArray::number(status) + " " + statusText(status) +
                     "\r\nContent-Type: " + contentType +
                     "\r\nContent-Length: " + QByteArray::number(body.size()) +
                     "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n";
    out.append(body);
    return out;
}
} // namespace

struct WebUploadServer::Ticket : QObject
{
    explicit Ticket(QObject *parent) : QObject(parent)
    {
    }
    enum St
    {
        Pending,
        Accepted,
        Rejected,
        Expired,
        Done,
        Failed
    };
    QString id;
    QString peerIp;
    QString device;
    QVector<lanshare::IncomingFile> files;
    qint64 total = 0;
    QString dir;
    St st = Pending;
    qint64 bornMs = 0;
    int received = 0;
    qint64 uploadedBytes = 0;
    QStringList saved;
    QString error;
};

struct WebUploadServer::Conn : QObject
{
    explicit Conn(QObject *parent) : QObject(parent)
    {
    }
    enum Phase
    {
        ReadHead,
        ReadPrepare,
        ReadUpload
    };
    enum MpPhase
    {
        MpBoundary,
        MpHeader,
        MpBody
    };
    QTcpSocket *sock = nullptr;
    QByteArray in;
    QByteArray method;
    QByteArray path;
    QByteArray contentType;
    QByteArray userAgent;
    QByteArray boundary;
    QByteArray delim;
    qint64 contentLength = -1;
    qint64 bodyRead = 0;
    Phase phase = ReadHead;
    MpPhase mp = MpBoundary;
    Ticket *ticket = nullptr;
    QFile file;
    QString finalPath;
    qint64 fileWritten = 0;
    int fileIndex = -1;
    QTimer *watch = nullptr;
    qint64 lastProgressMs = 0;
    qint64 lastProgressBytes = 0;
    qint64 lastWatchMs = 0;
};

WebUploadServer::WebUploadServer(QObject *parent) : QObject(parent)
{
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, &WebUploadServer::onNewConnection);
    auto *gc = new QTimer(this);
    gc->setInterval(1000);
    connect(gc, &QTimer::timeout, this, &WebUploadServer::expireTickets);
    gc->start();
}

WebUploadServer::~WebUploadServer()
{
    stop();
}

bool WebUploadServer::start(int preferredPort)
{
    if (m_server->isListening())
        return true;
    for (int p = preferredPort; p < preferredPort + 10; ++p)
    {
        if (m_server->listen(QHostAddress::AnyIPv4, quint16(p)))
        {
            m_port = p;
            return true;
        }
    }
    qWarning("webupload: no free TCP port in [%d, %d)", preferredPort, preferredPort + 10);
    m_port = 0;
    return false;
}

void WebUploadServer::stop()
{
    if (m_server->isListening())
        m_server->close();
    m_port = 0;
    const auto conns = m_conns;
    m_conns.clear();
    for (Conn *c : conns)
    {
        c->sock->disconnect(c);
        if (c->file.isOpen())
        {
            c->file.close();
            c->file.remove();
        }
        c->sock->abort();
        c->sock->deleteLater();
        c->deleteLater();
    }
    const auto tickets = m_tickets;
    m_tickets.clear();
    for (Ticket *t : tickets)
        t->deleteLater();
}

bool WebUploadServer::running() const
{
    return m_server->isListening();
}

QString WebUploadServer::url() const
{
    if (!running())
        return QString();
    return QStringLiteral("http://%1:%2/").arg(LanShareService::localAddress()).arg(m_port);
}

WebUploadServer::Ticket *WebUploadServer::ticketFor(const QString &id)
{
    for (Ticket *t : m_tickets)
        if (t->id == id)
            return t;
    return nullptr;
}

void WebUploadServer::accept(const QString &ticketId)
{
    Ticket *t = ticketFor(ticketId);
    if (!t || t->st != Ticket::Pending)
        return;
    t->st = Ticket::Accepted;
    t->bornMs = QDateTime::currentMSecsSinceEpoch(); // 确认后给足 60 秒传字节
    QDir().mkpath(t->dir);
}

void WebUploadServer::reject(const QString &ticketId, const QString & /*reason*/)
{
    Ticket *t = ticketFor(ticketId);
    if (!t || t->st != Ticket::Pending)
        return;
    t->st = Ticket::Rejected;
    // 与 LanReceiver::reject 一致：拒绝不弹"接收失败"
    emit finished(t->id, 0, QString(), QStringList());
}

void WebUploadServer::cancel(const QString &ticketId)
{
    Ticket *t = ticketFor(ticketId);
    if (!t)
        return;
    if (t->st == Ticket::Pending || t->st == Ticket::Accepted)
    {
        t->st = Ticket::Failed;
        emit finished(t->id, t->received, QStringLiteral("已取消"), t->saved);
    }
    for (Conn *c : m_conns)
        if (c->ticket == t)
            finishConn(c);
}

void WebUploadServer::expireTickets()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (int i = m_tickets.size() - 1; i >= 0; --i)
    {
        Ticket *t = m_tickets.at(i);
        if (t->st == Ticket::Pending || t->st == Ticket::Accepted)
        {
            if (now - t->bornMs <= kTicketTtlMs)
                continue;
            const bool wasPending = (t->st == Ticket::Pending);
            t->st = Ticket::Expired;
            emit finished(t->id, t->received,
                          wasPending ? QStringLiteral("确认超时") : QStringLiteral("上传超时"),
                          t->saved);
        }
        m_tickets.removeAt(i);
        t->deleteLater();
    }
}

QString WebUploadServer::deviceFromUA(const QString &ua) const
{
    const QString s = ua.toLower();
    if (s.contains(QStringLiteral("ipad")))
        return QStringLiteral("iPad");
    if (s.contains(QStringLiteral("iphone")))
        return QStringLiteral("iPhone");
    if (s.contains(QStringLiteral("android")))
        return QStringLiteral("Android");
    if (s.contains(QStringLiteral("macintosh")) || s.contains(QStringLiteral("mac os")))
        return QStringLiteral("Mac");
    if (s.contains(QStringLiteral("windows")))
        return QStringLiteral("Windows");
    if (s.contains(QStringLiteral("linux")))
        return QStringLiteral("Linux");
    return QStringLiteral("其他设备");
}

void WebUploadServer::onNewConnection()
{
    while (QTcpSocket *s = m_server->nextPendingConnection())
    {
        auto *c = new Conn(this);
        c->sock = s;
        lanshare::tuneTcpSocket(s);
        c->watch = new QTimer(c);
        c->watch->setSingleShot(true);
        c->watch->setInterval(kIdleMs);
        connect(c->watch, &QTimer::timeout, c, [this, c]() { finishConn(c); });
        connect(s, &QTcpSocket::disconnected, c,
                [this, c]()
                {
                    if (c->phase == Conn::ReadUpload && c->ticket &&
                        c->ticket->st == Ticket::Accepted)
                    {
                        c->ticket->st = Ticket::Failed;
                        emit finished(c->ticket->id, c->ticket->received,
                                      QStringLiteral("连接中断"), c->ticket->saved);
                    }
                    finishConn(c);
                });
        connect(s, &QTcpSocket::readyRead, c,
                [this, c]()
                {
                    const qint64 now = QDateTime::currentMSecsSinceEpoch();
                    if (now - c->lastWatchMs >= 100)
                    {
                        c->lastWatchMs = now;
                        c->watch->start(kIdleMs);
                    }
                    c->in.append(c->sock->readAll());
                    handleRequest(c);
                });
        m_conns.append(c);
    }
}

void WebUploadServer::sendResponse(Conn *c, int status, const QByteArray &body,
                                   const QByteArray &contentType)
{
    c->sock->write(httpResponse(status, body, contentType));
    c->sock->flush();
    finishConn(c);
}

void WebUploadServer::writeJson(Conn *c, int status, const QByteArray &json)
{
    sendResponse(c, status, json, "application/json; charset=utf-8");
}

void WebUploadServer::writeText(Conn *c, int status, const QByteArray &text,
                                const QByteArray &contentType)
{
    sendResponse(c, status, text, contentType);
}

void WebUploadServer::finishConn(Conn *c, const QByteArray & /*response*/)
{
    if (!m_conns.contains(c))
        return;
    c->sock->disconnect(c);
    if (c->file.isOpen())
    {
        c->file.close();
        c->file.remove(); // 清掉 .part 残留
    }
    QMetaObject::invokeMethod(c->sock, &QTcpSocket::disconnectFromHost, Qt::QueuedConnection);
    m_conns.removeOne(c);
    // 与 LanReceiver::finishConn 同理：Win32 事件队列可能还挂着本 socket 的通知事件，
    // 延迟销毁避免 doActivate 悬垂
    QTimer::singleShot(5000, this,
                       [c]()
                       {
                           c->sock->deleteLater();
                           c->deleteLater();
                       });
}

void WebUploadServer::handleRequest(Conn *c)
{
    if (c->phase == Conn::ReadHead)
    {
        const int end = c->in.indexOf("\r\n\r\n");
        if (end < 0)
        {
            if (c->in.size() > kMaxRequestHead)
                writeText(c, 400, "Bad Request", "text/plain; charset=utf-8");
            return;
        }
        const QByteArray head = c->in.left(end);
        c->in.remove(0, end + 4);
        const QList<QByteArray> lines = head.split('\n');
        const QList<QByteArray> req =
            lines.isEmpty() ? QList<QByteArray>() : lines.first().trimmed().split(' ');
        if (req.size() < 2)
        {
            writeText(c, 400, "Bad Request", "text/plain; charset=utf-8");
            return;
        }
        c->method = req.at(0);
        c->path = req.at(1).split('?').first();
        QByteArray ua;
        for (int i = 1; i < lines.size(); ++i)
        {
            const int colon = lines.at(i).indexOf(':');
            if (colon <= 0)
                continue;
            const QByteArray key = lines.at(i).left(colon).trimmed().toLower();
            const QByteArray val = lines.at(i).mid(colon + 1).trimmed();
            if (key == "content-length")
                c->contentLength = val.toLongLong();
            else if (key == "content-type")
                c->contentType = val;
            else if (key == "user-agent")
                ua = val;
        }
        c->userAgent = ua;

        if (c->method == "GET" && c->path == "/")
        {
            writeText(c, 200, indexHtml(), "text/html; charset=utf-8");
            return;
        }
        if (c->method == "POST" && c->path == "/api/prepare")
        {
            if (c->contentLength < 0 || c->contentLength > kMaxPrepareBody)
            {
                writeJson(c, 413,
                          "{\"error\":\"\xe8\xaf\xb7\xe6\xb1\x82\xe8\xbf\x87\xe5\xa4\xa7\"}");
                return;
            }
            c->phase = Conn::ReadPrepare;
            handleRequest(c);
            return;
        }
        if (c->method == "GET" && c->path.startsWith("/api/ticket/"))
        {
            handleTicketStatus(c, QString::fromUtf8(c->path.mid(12)));
            return;
        }
        if (c->method == "POST" && c->path.startsWith("/api/upload/"))
        {
            const int bpos = c->contentType.indexOf("boundary=");
            if (bpos < 0 || c->contentLength <= 0 ||
                c->contentLength > kMaxBatchBytes + 4 * 1024 * 1024)
            {
                writeJson(
                    c, 400,
                    "{\"error\":\"\xe8\xaf\xb7\xe6\xb1\x82\xe6\xa0\xbc\xe5\xbc\x8f\xe9\x94\x99\xe8\xaf\xaf\"}");
                return;
            }
            Ticket *t = ticketFor(QString::fromUtf8(c->path.mid(12)));
            if (!t || t->peerIp != c->sock->peerAddress().toString())
            {
                writeJson(c, 403,
                          "{\"error\":\"\xe6\x97\xa0\xe6\x95\x88\xe5\x87\xad\xe6\x8d\xae\"}");
                return;
            }
            if (t->st != Ticket::Accepted)
            {
                writeJson(
                    c, 409,
                    "{\"error\":\"\xe7\x94\xb5\xe8\x84\x91\xe6\x9c\xaa\xe5\x90\x8c\xe6\x84\x8f\xe6\x8e\xa5\xe6\x94\xb6\"}");
                return;
            }
            QByteArray boundary = c->contentType.mid(bpos + 9).trimmed();
            if (boundary.size() >= 2 && boundary.startsWith('"') && boundary.endsWith('"'))
                boundary = boundary.mid(1, boundary.size() - 2);
            if (boundary.isEmpty() || boundary.size() > 200)
            {
                writeJson(c, 400, "{\"error\":\"boundary \xe9\x9d\x9e\xe6\xb3\x95\"}");
                return;
            }
            c->ticket = t;
            c->boundary = boundary;
            c->delim = QByteArray("\r\n--") + boundary;
            c->phase = Conn::ReadUpload;
            c->mp = Conn::MpBoundary;
            c->in.prepend("\r\n"); // 让首段 boundary 也统一带 \r\n 前缀
            streamMultipart(c);
            return;
        }
        writeText(c, 404, "Not Found", "text/plain; charset=utf-8");
        return;
    }

    if (c->phase == Conn::ReadPrepare)
    {
        if (c->in.size() < c->contentLength)
            return;
        handlePrepare(c, c->in.left(int(c->contentLength)));
        return;
    }

    if (c->phase == Conn::ReadUpload)
        streamMultipart(c);
}

void WebUploadServer::handlePrepare(Conn *c, const QByteArray &body)
{
    const QByteArray ua = c->userAgent;
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(body, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
    {
        writeJson(
            c, 400,
            "{\"error\":\"\xe8\xaf\xb7\xe6\xb1\x82\xe6\xa0\xbc\xe5\xbc\x8f\xe9\x94\x99\xe8\xaf\xaf\"}");
        return;
    }
    const QJsonArray arr = doc.object().value(QStringLiteral("files")).toArray();
    if (arr.isEmpty() || arr.size() > lanshare::kMaxFiles)
    {
        writeJson(
            c, 400,
            "{\"error\":\"\xe6\x96\x87\xe4\xbb\xb6\xe6\x95\xb0\xe9\x87\x8f\xe8\xb6\x85\xe9\x99\x90\"}");
        return;
    }

    QVector<lanshare::IncomingFile> files;
    qint64 total = 0;
    for (const QJsonValue &v : arr)
    {
        if (!v.isObject())
        {
            writeJson(
                c, 400,
                "{\"error\":\"\xe6\x96\x87\xe4\xbb\xb6\xe6\xa0\xbc\xe5\xbc\x8f\xe9\x94\x99\xe8\xaf\xaf\"}");
            return;
        }
        const QJsonObject o = v.toObject();
        const QString name = lanshare::sanitizeFileName(o.value(QStringLiteral("name")).toString());
        const double sz = o.value(QStringLiteral("size")).toDouble(-1);
        if (name.isEmpty() || sz <= 0 || sz > double(lanshare::kMaxFileSize))
        {
            writeJson(
                c, 400,
                "{\"error\":\"\xe6\x96\x87\xe4\xbb\xb6\xe5\x90\x8d\xe6\x88\x96\xe5\xa4\xa7\xe5\xb0\x8f\xe9\x9d\x9e\xe6\xb3\x95\"}");
            return;
        }
        lanshare::IncomingFile f;
        f.name = name;
        f.size = qint64(sz);
        files.append(f);
        total += f.size;
    }
    if (total <= 0 || total > kMaxBatchBytes)
    {
        writeJson(
            c, 413,
            "{\"error\":\"\xe6\x80\xbb\xe5\xa4\xa7\xe5\xb0\x8f\xe8\xb6\x85\xe8\xbf\x87 500 MB\"}");
        return;
    }

    auto *t = new Ticket(this);
    t->id = QUuid::createUuid().toString(QUuid::WithoutBraces).remove(QLatin1Char('-'));
    t->peerIp = c->sock->peerAddress().toString();
    t->device = deviceFromUA(QString::fromUtf8(ua));
    t->files = files;
    t->total = total;
    t->dir = m_dir;
    t->bornMs = QDateTime::currentMSecsSinceEpoch();
    m_tickets.append(t);

    emit requestArrived(t->id, QStringLiteral("网页 · %1").arg(t->device), files, total);
    writeJson(c, 200,
              QByteArray("{\"ticket\":\"") + t->id.toUtf8() +
                  QByteArray("\",\"status\":\"pending\"}"));
}

void WebUploadServer::handleTicketStatus(Conn *c, const QString &id)
{
    Ticket *t = ticketFor(id);
    if (!t)
    {
        writeJson(c, 404, "{\"status\":\"expired\"}");
        return;
    }
    if (t->peerIp != c->sock->peerAddress().toString())
    {
        writeJson(c, 403, "{\"error\":\"forbidden\"}");
        return;
    }
    const char *st = "pending";
    switch (t->st)
    {
    case Ticket::Pending:
        st = "pending";
        break;
    case Ticket::Accepted:
        st = "accepted";
        break;
    case Ticket::Rejected:
        st = "rejected";
        break;
    case Ticket::Done:
        st = "accepted";
        break;
    case Ticket::Expired:
        st = "expired";
        break;
    default:
        st = "rejected";
        break;
    }
    writeJson(c, 200, QByteArray("{\"status\":\"") + st + QByteArray("\"}"));
}

void WebUploadServer::streamMultipart(Conn *c)
{
    Ticket *t = c->ticket;
    const auto fail = [&](const QString &msg)
    {
        if (t && (t->st == Ticket::Accepted || t->st == Ticket::Pending))
        {
            t->st = Ticket::Failed;
            emit finished(t->id, t->received, msg, t->saved);
        }
        const QByteArray body = QByteArray("{\"error\":\"") + msg.toUtf8() + QByteArray("\"}");
        writeJson(c, 400, body);
    };

    for (;;)
    {
        if (c->mp == Conn::MpBoundary)
        {
            // 上一文件收完后若紧跟最终边界 "--"，此处直接收尾
            if (c->in.startsWith("--"))
            {
                if (c->file.isOpen())
                {
                    fail(QStringLiteral("上传不完整"));
                    return;
                }
                if (!t || t->received != t->files.size())
                {
                    fail(QStringLiteral("文件数量与清单不符"));
                    return;
                }
                t->st = Ticket::Done;
                emit finished(t->id, t->received, QString(), t->saved);
                writeJson(c, 200,
                          QByteArray("{\"ok\":true,\"count\":") + QByteArray::number(t->received) +
                              QByteArray("}"));
                return;
            }
            const int pos = c->in.indexOf(c->delim);
            if (pos < 0 || pos + c->delim.size() + 2 > c->in.size())
            {
                if (c->bodyRead >= c->contentLength)
                {
                    fail(QStringLiteral("multipart 格式不完整"));
                    return;
                }
                return;
            }
            if (c->in.mid(pos + c->delim.size(), 2) == "--")
            {
                if (c->file.isOpen())
                {
                    fail(QStringLiteral("上传不完整"));
                    return;
                }
                if (!t || t->received != t->files.size())
                {
                    fail(QStringLiteral("文件数量与清单不符"));
                    return;
                }
                t->st = Ticket::Done;
                emit finished(t->id, t->received, QString(), t->saved);
                writeJson(c, 200,
                          QByteArray("{\"ok\":true,\"count\":") + QByteArray::number(t->received) +
                              QByteArray("}"));
                return;
            }
            c->in.remove(0, pos + c->delim.size() + 2); // 跳过分隔符后的 \r\n
            c->mp = Conn::MpHeader;
        }

        if (c->mp == Conn::MpHeader)
        {
            const int end = c->in.indexOf("\r\n\r\n");
            if (end < 0)
            {
                if (c->in.size() > kMaxPartHeader || c->bodyRead >= c->contentLength)
                {
                    fail(QStringLiteral("multipart 头部非法"));
                    return;
                }
                return;
            }
            const QByteArray hdr = c->in.left(end);
            c->in.remove(0, end + 4);
            // 解析 filename="..."（兼容带引号 / 不带引号，中文按 UTF-8 原样传）
            QString fileName;
            const int dpos = hdr.toLower().indexOf("content-disposition");
            if (dpos >= 0)
            {
                const int fpos = hdr.indexOf("filename=", dpos);
                if (fpos >= 0)
                {
                    QByteArray raw = hdr.mid(fpos + 9).trimmed();
                    const int semi = raw.indexOf(';');
                    if (semi >= 0)
                        raw = raw.left(semi);
                    raw = raw.trimmed();
                    if (raw.startsWith('"'))
                    {
                        const int q = raw.indexOf('"', 1);
                        if (q > 0)
                            raw = raw.mid(1, q - 1);
                    }
                    fileName = QString::fromUtf8(raw);
                }
            }
            if (fileName.isEmpty())
            {
                c->mp = Conn::MpBoundary;
                continue;
            }
            if (t->received >= t->files.size())
            {
                fail(QStringLiteral("文件数量超出清单"));
                return;
            }
            const QString safe = lanshare::sanitizeFileName(fileName);
            c->finalPath = lanshare::conflictFreePath(t->dir, safe);
            c->file.setFileName(c->finalPath + QStringLiteral(".part"));
            if (!c->file.open(QIODevice::WriteOnly))
            {
                fail(QStringLiteral("无法写入接收目录"));
                return;
            }
            c->fileIndex = t->received;
            c->fileWritten = 0;
            c->lastProgressMs = 0;
            c->lastProgressBytes = 0;
            c->mp = Conn::MpBody;
        }

        if (c->mp == Conn::MpBody)
        {
            const qint64 expected = t->files.at(c->fileIndex).size;
            const int pos = c->in.indexOf(c->delim);
            QByteArray chunk;
            bool last = false;
            if (pos >= 0)
            {
                chunk = c->in.left(pos);
                c->in.remove(0, pos + c->delim.size());
                if (c->in.startsWith("\r\n"))
                    c->in.remove(0, 2); // 边界行末尾的 CRLF；最终边界后是 "--" 不删
                last = true;
            }
            else if (c->in.size() > c->delim.size())
            {
                const int keep = c->delim.size() - 1;
                chunk = c->in.left(c->in.size() - keep);
                c->in.remove(0, chunk.size());
            }
            if (!chunk.isEmpty())
            {
                if (c->file.write(chunk) != chunk.size())
                {
                    fail(QStringLiteral("写入接收目录失败"));
                    return;
                }
                c->fileWritten += chunk.size();
                t->uploadedBytes += chunk.size();
                if (c->fileWritten > expected)
                {
                    fail(QStringLiteral("文件大小与清单不符"));
                    return;
                }
                const qint64 now = QDateTime::currentMSecsSinceEpoch();
                if (now - c->lastProgressMs >= 80 ||
                    t->uploadedBytes - c->lastProgressBytes >= 256 * 1024)
                {
                    c->lastProgressMs = now;
                    c->lastProgressBytes = t->uploadedBytes;
                    emit receiveProgress(t->id, c->fileIndex, t->uploadedBytes, t->total);
                }
            }
            if (!last)
                return;
            if (c->fileWritten != expected)
            {
                fail(QStringLiteral("文件大小与清单不符"));
                return;
            }
            c->file.close();
            QString finalPath = c->file.fileName();
            finalPath.chop(5);
            QFile::remove(finalPath); // conflictFreePath 已保证不覆盖，防竞态双保险
            if (!QFile::rename(c->file.fileName(), finalPath))
            {
                fail(QStringLiteral("落盘失败"));
                return;
            }
            ++t->received;
            t->saved.append(finalPath);
            c->lastProgressMs = QDateTime::currentMSecsSinceEpoch();
            c->lastProgressBytes = t->uploadedBytes;
            emit receiveProgress(t->id, c->fileIndex, t->uploadedBytes, t->total);
            // 非最终边界后已跳过 CRLF，直接解析下一部分头；最终边界留给 MpBoundary 收尾
            c->mp = c->in.startsWith("--") ? Conn::MpBoundary : Conn::MpHeader;
        }
    }
}

QByteArray WebUploadServer::indexHtml() const
{
    const QString name =
        htmlEscape(m_computerName.isEmpty() ? LanShareService::selfName() : m_computerName);
    QByteArray html = R"HTML(<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>ImgLooking 扫码传图</title>
<style>
:root{--primary:#7c72e0;--primary-hover:#6e64dc;--bg:#f6f5f2;--card:#fff;--text:#26252b;--muted:#76757f;--line:#e7e5e0;--soft:#f0eefb}
*{box-sizing:border-box}
body{margin:0;min-height:100vh;background:var(--bg);color:var(--text);font:16px/1.5 -apple-system,BlinkMacSystemFont,"Segoe UI","PingFang SC","Microsoft YaHei",sans-serif;display:flex;align-items:center;justify-content:center;padding:20px}
.card{width:100%;max-width:520px;background:var(--card);border:1px solid var(--line);border-radius:18px;padding:28px;box-shadow:0 8px 30px rgba(40,36,70,.06)}
.badge{display:inline-block;background:var(--soft);color:var(--primary);font-size:12px;font-weight:600;padding:4px 10px;border-radius:999px;margin-bottom:12px}
h1{margin:0 0 4px;font-size:22px;font-weight:600;word-break:break-all}
.sub{margin:0 0 20px;color:var(--muted);font-size:13px}
.btn{display:block;width:100%;min-height:50px;border:1px solid var(--line);border-radius:12px;background:#fff;color:var(--text);font-size:16px;font-weight:600;cursor:pointer;padding:12px 16px}
.btn:active{transform:scale(.99)}
.btn.primary{background:var(--primary);border-color:var(--primary);color:#fff;margin-top:14px}
.btn.primary:hover{background:var(--primary-hover)}
.btn.primary:disabled{opacity:.55;cursor:not-allowed}
#cameraBtn{margin-top:10px;display:none}
#cameraBtn.show{display:block}
.drop{margin-top:14px;border:1.5px dashed var(--line);border-radius:12px;padding:18px 12px;text-align:center;color:var(--muted);font-size:13px}
.thumbs{display:grid;grid-template-columns:repeat(auto-fill,minmax(76px,1fr));gap:8px;margin-top:14px}
.thumb{position:relative;aspect-ratio:1;border-radius:9px;overflow:hidden;background:var(--bg);border:1px solid var(--line)}
.thumb img{width:100%;height:100%;object-fit:cover;display:block}
.thumb span{position:absolute;left:0;right:0;bottom:0;background:rgba(0,0,0,.45);color:#fff;font-size:10px;padding:2px 4px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.meta{margin-top:10px;color:var(--muted);font-size:13px}
.bar{height:8px;background:var(--soft);border-radius:999px;overflow:hidden;margin-top:10px;display:none}
.bar.show{display:block}
.bar>i{display:block;height:100%;width:0;background:var(--primary);transition:width .2s}
.status{margin-top:10px;min-height:22px;font-size:14px;color:var(--muted)}
.status.ok{color:#2f8f5b}.status.err{color:#c94a4a}
.foot{margin-top:18px;padding-top:14px;border-top:1px solid var(--line);color:var(--muted);font-size:12px}
@media(max-width:520px){body{padding:10px;align-items:flex-start}.card{padding:20px;border-radius:14px}h1{font-size:19px}}
</style>
</head>
<body>
<main class="card">
  <div class="badge">ImgLooking · 扫码传图</div>
  <h1>传图到 __COMPUTER__</h1>
  <p class="sub">选择图片后，需在电脑端点「接收」才会开始传输</p>
  <input id="picker" type="file" multiple accept="image/*" hidden>
  <input id="camera" type="file" accept="image/*" capture="environment" hidden>
  <button class="btn" id="pickBtn" type="button">＋ 选择图片（可多选）</button>
  <button class="btn" id="cameraBtn" type="button">拍照上传</button>
  <div id="drop" class="drop">手机 / 平板 / 电脑均可使用，支持多选与拍照</div>
  <div id="thumbs" class="thumbs"></div>
  <div id="meta" class="meta"></div>
  <button class="btn primary" id="sendBtn" type="button" disabled>发送到电脑</button>
  <div id="bar" class="bar"><i id="barFill"></i></div>
  <div id="status" class="status"></div>
  <div class="foot">仅同一局域网可用 · 单批最多 __MAX_FILES__ 张 / 500 MB · 不经过任何外部服务器</div>
</main>
<script>
(function(){
  var MAX_FILES=__MAX_FILES__;
  var picker=document.getElementById('picker'),camera=document.getElementById('camera');
  var pickBtn=document.getElementById('pickBtn'),cameraBtn=document.getElementById('cameraBtn');
  var drop=document.getElementById('drop'),thumbs=document.getElementById('thumbs');
  var meta=document.getElementById('meta'),sendBtn=document.getElementById('sendBtn');
  var bar=document.getElementById('bar'),barFill=document.getElementById('barFill'),status=document.getElementById('status');
  var files=[],busy=false,ticket=null,pollTimer=null;
  var mobile=/Android|iPhone|iPad|iPod|Mobile/i.test(navigator.userAgent)||('ontouchstart' in window);
  if(mobile)cameraBtn.classList.add('show');
  function fmt(n){return n>=1048576?(n/1048576).toFixed(1)+' MB':n>=1024?Math.round(n/1024)+' KB':n+' B'}
  function isPic(f){return /^image\//.test(f.type)||/\.(jpe?g|png|gif|webp|bmp|heic|heif|avif|tiff?|svg)$/i.test(f.name)}
  function setStatus(text,cls){status.textContent=text;status.className='status'+(cls?' '+cls:'')}
  function render(){
    thumbs.innerHTML='';var total=0;
    for(var i=0;i<files.length;i++){
      var f=files[i];total+=f.size;
      if(!isPic(f))continue;
      var d=document.createElement('div');d.className='thumb';
      var img=document.createElement('img');img.src=URL.createObjectURL(f);img.alt=f.name;
      var lab=document.createElement('span');lab.textContent=f.name;
      d.appendChild(img);d.appendChild(lab);thumbs.appendChild(d);
    }
    meta.textContent=files.length?'已选 '+files.length+' 张 · 共 '+fmt(total):'';
    drop.style.display=files.length?'none':'block';
    sendBtn.disabled=!files.length||busy;
  }
  function take(list){
    var arr=Array.prototype.slice.call(list||[]).filter(isPic);
    if(!arr.length){setStatus('请选择图片文件','err');return}
    if(arr.length>MAX_FILES){setStatus('一次最多发送 '+MAX_FILES+' 张','err');return}
    files=arr;bar.classList.remove('show');barFill.style.width='0%';
    setStatus('');render();
  }
  pickBtn.onclick=function(){picker.click()};
  cameraBtn.onclick=function(){camera.click()};
  picker.onchange=function(){take(picker.files)};
  camera.onchange=function(){take(camera.files)};
  sendBtn.onclick=function(){if(files.length&&!busy)startUpload()};
  function fail(msg){busy=false;ticket=null;sendBtn.disabled=!files.length;setStatus(msg,'err')}
  function startUpload(){
    busy=true;sendBtn.disabled=true;bar.classList.add('show');barFill.style.width='0%';
    setStatus('正在等待电脑确认…');
    var list=[];for(var i=0;i<files.length;i++)list.push({name:files[i].name,size:files[i].size});
    var xhr=new XMLHttpRequest();
    xhr.open('POST','/api/prepare',true);
    xhr.setRequestHeader('Content-Type','application/json');
    xhr.onload=function(){
      if(xhr.status!==200){fail('电脑已关闭上传或请求无效');return}
      try{ticket=JSON.parse(xhr.responseText).ticket}catch(e){fail('电脑返回异常');return}
      poll();
    };
    xhr.onerror=function(){fail('无法连接电脑，请确认开关已打开且在同一局域网')};
    xhr.send(JSON.stringify({files:list,total:list.reduce(function(a,b){return a+b.size},0)}));
  }
  function poll(){
    if(!ticket)return;
    var xhr=new XMLHttpRequest();
    xhr.open('GET','/api/ticket/'+encodeURIComponent(ticket),true);
    xhr.onload=function(){
      if(xhr.status!==200){fail('电脑已关闭上传');return}
      var st='';
      try{st=JSON.parse(xhr.responseText).status}catch(e){fail('电脑返回异常');return}
      if(st==='pending'){pollTimer=setTimeout(poll,150)}
      else if(st==='accepted'){sendBytes()}
      else if(st==='rejected'){fail('电脑端已拒绝本次上传，可重新选择发送')}
      else{fail('等待确认超时，请重新发送')}
    };
    xhr.onerror=function(){fail('电脑已关闭上传')};
    xhr.send();
  }
  function sendBytes(){
    setStatus('电脑已同意，正在发送…');
    var fd=new FormData();
    for(var i=0;i<files.length;i++)fd.append('files',files[i],files[i].name);
    var xhr=new XMLHttpRequest();
    xhr.open('POST','/api/upload/'+encodeURIComponent(ticket),true);
    xhr.upload.onprogress=function(e){
      if(e.lengthComputable){
        var p=Math.round(e.loaded*100/e.total);
        barFill.style.width=p+'%';setStatus('正在发送… '+p+'%');
      }
    };
    xhr.onload=function(){
      if(xhr.status===200){busy=false;ticket=null;barFill.style.width='100%';setStatus('已发送 '+files.length+' 张图片 ✓','ok')}
      else{fail('发送失败，请重试')}
    };
    xhr.onerror=function(){fail('连接中断，请重试')};
    xhr.send(fd);
  }
})();
</script>
</body>
</html>
)HTML";
    html.replace("__COMPUTER__", name.toUtf8());
    html.replace("__MAX_FILES__", QByteArray::number(lanshare::kMaxFiles));
    return html;
}
