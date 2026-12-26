#pragma once

#include <QObject>
#include <QVector>

#include "core/lanshare/protocol.h"

class QTcpServer;

// ---------------------------------------------------------------------------
// 跨设备上传 HTTP 服务：默认关闭、按需监听 9000（占用顺延 9000-9009）。
// 两阶段协议（先确认、后传字节）：
//   GET  /                      → 内联响应式上传页
//   POST /api/prepare           → 校验清单、发 requestArrived，返回 ticket
//   GET  /api/ticket/<ticket>   → 轮询决策状态（来源 IP 绑定）
//   POST /api/upload/<ticket>   → accepted 后流式 multipart 落盘
// 不提供任何本地文件读取或目录浏览；文件名清洗 / .part 原子落盘复用 protocol.h。
// ---------------------------------------------------------------------------
class WebUploadServer : public QObject
{
    Q_OBJECT

public:
    explicit WebUploadServer(QObject *parent = nullptr);
    ~WebUploadServer() override;

    // 优先 preferredPort，被占用顺延 10 个端口；全部占用返回 false
    bool start(int preferredPort = 9000);
    void stop();
    bool running() const;

    int port() const
    {
        return m_port;
    }
    QString url() const; // http://<本机局域网 IP>:<port>/
    void setSaveDir(const QString &dir)
    {
        m_dir = dir;
    }
    void setComputerName(const QString &name)
    {
        m_computerName = name;
    }

    // 与 LanReceiver 同名的决策入口（由 LanShareService 转发）
    void accept(const QString &ticket);
    void reject(const QString &ticket, const QString &reason = QString());
    void cancel(const QString &ticket);

signals:
    void requestArrived(const QString &ticket, const QString &peerName,
                        const QVector<lanshare::IncomingFile> &files, qint64 total);
    void receiveProgress(const QString &ticket, int index, qint64 received, qint64 total);
    // error 为空 = 全部成功；savedPaths 是已落盘的完整路径
    void finished(const QString &ticket, int count, const QString &error,
                  const QStringList &savedPaths);

private:
    struct Ticket;
    struct Conn;

    void onNewConnection();
    void handleRequest(Conn *c);
    void handlePrepare(Conn *c, const QByteArray &body);
    void handleTicketStatus(Conn *c, const QString &id);
    void handleUpload(Conn *c, const QByteArray &body);
    void streamMultipart(Conn *c);
    void writeJson(Conn *c, int status, const QByteArray &json);
    void writeText(Conn *c, int status, const QByteArray &text, const QByteArray &contentType);
    void sendResponse(Conn *c, int status, const QByteArray &body, const QByteArray &contentType);
    void finishConn(Conn *c, const QByteArray &response = QByteArray());
    void expireTickets();
    Ticket *ticketFor(const QString &id);
    QString deviceFromUA(const QString &ua) const;
    QByteArray indexHtml() const;

    QTcpServer *m_server = nullptr;
    QString m_dir;
    QString m_computerName;
    int m_port = 0;
    QVector<Ticket *> m_tickets;
    QVector<Conn *> m_conns;
};
