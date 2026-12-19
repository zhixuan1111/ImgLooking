#include "core/lanshare/discovery.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QTimer>
#include <QUdpSocket>
#include <QUuid>

namespace lanshare
{

namespace
{
constexpr int kUdpPort = 49500; // 占用时绑定 0（只发不收），不影响主实例
constexpr int kBeatMs = 2000;   // 心跳间隔
constexpr int kExpireMs = 6000; // 无心跳判离线
} // namespace

LanDiscovery::LanDiscovery(QObject *parent)
    : QObject(parent), m_id(QUuid::createUuid().toString(QUuid::WithoutBraces))
{
    m_sock = new QUdpSocket(this);
    connect(m_sock, &QUdpSocket::readyRead, this, &LanDiscovery::readPending);

    m_beat = new QTimer(this);
    m_beat->setInterval(kBeatMs);
    connect(m_beat, &QTimer::timeout, this, [this]() { sendHello(false); });

    m_expire = new QTimer(this);
    m_expire->setInterval(1000);
    connect(m_expire, &QTimer::timeout, this, &LanDiscovery::expireStale);
}

LanDiscovery::~LanDiscovery()
{
    stop();
}

void LanDiscovery::start(const QString &selfName, int tcpPort)
{
    if (m_running)
        return;
    m_name = selfName;
    m_port = tcpPort;
    // ShareAddress：同机多实例都能收到广播（副实例只看不发）
    if (!m_sock->bind(QHostAddress::AnyIPv4, kUdpPort,
                      QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint))
    {
        qWarning("lanshare: UDP %d bind failed, discovery receive disabled", kUdpPort);
    }
    m_running = true;
    sendHello(false);
    m_beat->start();
    m_expire->start();
}

void LanDiscovery::stop()
{
    if (!m_running)
        return;
    m_running = false;
    m_beat->stop();
    m_expire->stop();
    if (m_advertise)
        sendHello(true); // 让对方立刻把自己从列表里摘掉
    m_sock->close();
    if (!m_table.isEmpty())
    {
        m_table.clear();
        m_seen.clear();
        emit devicesChanged();
    }
}

void LanDiscovery::setAdvertise(bool on)
{
    if (m_advertise == on)
        return;
    m_advertise = on;
    if (m_running)
        sendHello(false); // 状态变化立刻广播一次，不等下一个心跳
}

QVector<LanDiscovery::Device> LanDiscovery::devices() const
{
    return m_table.values().toVector();
}

void LanDiscovery::sendHello(bool bye)
{
    QJsonObject obj;
    obj.insert(QStringLiteral("app"), QStringLiteral("ImgLooking"));
    obj.insert(QStringLiteral("v"), 1);
    obj.insert(QStringLiteral("id"), m_id);
    if (bye)
    {
        obj.insert(QStringLiteral("t"), QStringLiteral("bye"));
    }
    else
    {
        obj.insert(QStringLiteral("t"), QStringLiteral("hello"));
        obj.insert(QStringLiteral("name"), m_name);
        obj.insert(QStringLiteral("port"), m_port);
        // 关闭「允许接收」后继续发心跳，但带 recv:false —— 对端收到即摘除，
        // 不用等 6 秒过期；同时对方列表里依然不出现（发送端过滤 recv:false）
        obj.insert(QStringLiteral("recv"), m_advertise);
    }
    const QByteArray data = QJsonDocument(obj).toJson(QJsonDocument::Compact);

    QList<QHostAddress> targets;
    // 逐网卡定向广播：多网卡（有线 + 无线 + 虚拟网卡）时全局广播只走一个接口
    const auto ifaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &ni : ifaces)
    {
        if (!(ni.flags() & QNetworkInterface::CanBroadcast) ||
            !(ni.flags() & QNetworkInterface::IsUp) || ni.flags() & QNetworkInterface::IsLoopBack)
            continue;
        for (const QNetworkAddressEntry &e : ni.addressEntries())
        {
            if (e.ip().protocol() != QAbstractSocket::IPv4Protocol)
                continue;
            const QHostAddress bc = e.broadcast();
            if (!bc.isNull())
                targets.append(bc);
        }
    }
    targets.append(QHostAddress::Broadcast); // 255.255.255.255 兜底

    for (const QHostAddress &t : targets)
        m_sock->writeDatagram(data, t, kUdpPort);
}

void LanDiscovery::readPending()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    bool changed = false;
    while (m_sock->hasPendingDatagrams())
    {
        QByteArray data;
        data.resize(int(m_sock->pendingDatagramSize()));
        QHostAddress from;
        m_sock->readDatagram(data.data(), data.size(), &from);
        const QJsonObject obj = QJsonDocument::fromJson(data).object();
        if (obj.value(QStringLiteral("app")).toString() != QLatin1String("ImgLooking"))
            continue;
        const QString id = obj.value(QStringLiteral("id")).toString();
        if (id.isEmpty() || id == m_id) // 自过滤
            continue;

        if (obj.value(QStringLiteral("t")).toString() == QLatin1String("bye"))
        {
            if (m_table.remove(id))
            {
                m_seen.remove(id);
                changed = true;
            }
            continue;
        }
        if (obj.value(QStringLiteral("t")).toString() != QLatin1String("hello"))
            continue;
        // 声明「不允许接收」的 hello：立刻从列表摘掉（对方关了开关）
        if (!obj.value(QStringLiteral("recv")).toBool())
        {
            if (m_table.remove(id))
            {
                m_seen.remove(id);
                changed = true;
            }
            continue;
        }

        Device d;
        d.id = id;
        d.name = obj.value(QStringLiteral("name")).toString();
        if (d.name.isEmpty())
            d.name = QStringLiteral("未知设备");
        d.host = from.toString();
        // UDP 包源地址可能是 IPv6 映射形式，规范化成纯 IPv4
        if (d.host.startsWith(QLatin1String("::ffff:")))
            d.host.remove(0, 7);
        d.port = obj.value(QStringLiteral("port")).toInt();

        const bool fresh = !m_table.contains(id);
        m_table.insert(id, d);
        m_seen.insert(id, now);
        if (fresh)
            changed = true;
    }
    if (changed)
        emit devicesChanged();
}

void LanDiscovery::expireStale()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    bool changed = false;
    for (auto it = m_seen.begin(); it != m_seen.end();)
    {
        if (now - it.value() > kExpireMs)
        {
            m_table.remove(it.key());
            it = m_seen.erase(it);
            changed = true;
        }
        else
        {
            ++it;
        }
    }
    if (changed)
        emit devicesChanged();
}

} // namespace lanshare
