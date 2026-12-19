#pragma once

#include <QHash>
#include <QObject>
#include <QVector>

class QTimer;
class QUdpSocket;

namespace lanshare
{

// ---------------------------------------------------------------------------
// 设备发现：UDP 广播心跳。
//
// - 每 2 秒向每个网卡的广播地址 + 255.255.255.255 各发一条 hello
//   （只发全局广播在多网卡机器上会走错接口，对端永远看不到）
// - 收到 hello 刷新表项，6 秒无更新判离线；收到 bye 立即移除
// - 只有「允许接收」的一端才广播（m_advertise）；关闭后只收不发、也不出现在
//   别人的列表里 —— "我在等收图"是用户主动进入的状态
// - 自过滤：收到自己的 id 丢弃
// ---------------------------------------------------------------------------
class LanDiscovery : public QObject
{
    Q_OBJECT

public:
    struct Device
    {
        QString id;
        QString name;
        QString host; // 对方的 IPv4
        int port = 0; // 对方的 TCP 端口
    };

    explicit LanDiscovery(QObject *parent = nullptr);
    ~LanDiscovery() override;

    void start(const QString &selfName, int tcpPort);
    void stop();
    // 允许接收开关：开 = 广播自己；关 = 停止广播并立即发 bye
    void setAdvertise(bool on);

    QVector<Device> devices() const;

signals:
    void devicesChanged();

private:
    void sendHello(bool bye);
    void readPending();
    void expireStale();

    QUdpSocket *m_sock = nullptr;
    QTimer *m_beat = nullptr;
    QTimer *m_expire = nullptr;
    QString m_id;
    QString m_name;
    int m_port = 0;
    bool m_advertise = false;
    bool m_running = false;
    QHash<QString, Device> m_table;
    QHash<QString, qint64> m_seen; // id → 最后心跳时间戳（ms）
};

} // namespace lanshare
