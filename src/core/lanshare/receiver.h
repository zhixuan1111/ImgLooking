#pragma once

#include <QObject>
#include <QVector>

#include "core/lanshare/protocol.h"

class QTcpServer;

namespace lanshare
{

// ---------------------------------------------------------------------------
// 接收端：监听 TCP 端口，按「长度前缀 + JSON 帧握手、裸字节流传文件」的协议收图。
//
// 状态机（每连接独立）：WaitHello → WaitDecision（等 UI 确认）→
//   [file 头帧 → 裸字节 → ack] × N → WaitDone → bye
//
// 落盘安全（见 docs/lan-transfer-design.md §3.4）：
//   扩展名白名单、文件名清洗、防目录穿越（conflictFreePath 保证路径在目录内）、
//   .part 原子落盘、单文件 2GB / 单批 200 张限额
// ---------------------------------------------------------------------------
class LanReceiver : public QObject
{
    Q_OBJECT

public:
    explicit LanReceiver(QObject *parent = nullptr);
    ~LanReceiver() override;

    // 优先用 preferredPort，被占用则顺延，10 个都占满返回 false
    bool start(const QString &saveDir, int preferredPort = 49501);
    void stop();

    int port() const
    {
        return m_port;
    }
    QString saveDir() const
    {
        return m_dir;
    }
    void setSaveDir(const QString &dir)
    {
        m_dir = dir;
    }

    // 「允许接收」总开关：关闭后新请求一律自动回绝（进行中的传输不受影响）
    void setAccepting(bool on)
    {
        m_accepting = on;
    }
    bool accepting() const
    {
        return m_accepting;
    }

    // 回应 requestArrived；token 是本次请求的凭据
    void accept(const QString &token);
    void reject(const QString &token, const QString &reason);
    // 用户主动取消（含传输中断开面板）：断开连接、清除 .part 残留
    void cancel(const QString &token);

signals:
    void requestArrived(const QString &token, const QString &peerName,
                        const QVector<IncomingFile> &files, qint64 total);
    void fileProgress(const QString &token, int index, qint64 received, qint64 total);
    // error 为空 = 全部成功；savedPaths 是已成功落盘的完整路径（供自动打开第一张）
    void finished(const QString &token, int receivedCount, const QString &error,
                  const QStringList &savedPaths);

private:
    struct Conn;
    Conn *connFor(const QString &token);
    void onReadyRead(Conn *c);
    bool stepFrame(Conn *c, const QJsonObject &frame);
    void drainBody(Conn *c);
    void sendReject(Conn *c, const QString &reason);
    void finishConn(Conn *c);

    QTcpServer *m_server = nullptr;
    QString m_dir;
    int m_port = 0;
    bool m_accepting = false;
    QVector<Conn *> m_conns;
};

} // namespace lanshare
