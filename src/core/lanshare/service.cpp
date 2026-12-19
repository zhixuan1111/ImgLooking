#include "core/lanshare/service.h"

#include "core/lanshare/sender.h"

#include <QDir>
#include <QNetworkInterface>
#include <QSettings>
#include <QStandardPaths>
#include <QUdpSocket>

namespace {

QSettings *settings()
{
    static QSettings s(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
    return &s;
}

} // namespace

LanShareService::LanShareService(QObject *parent)
    : QObject(parent)
{
    m_disc = new lanshare::LanDiscovery(this);
    connect(m_disc, &lanshare::LanDiscovery::devicesChanged,
            this, &LanShareService::devicesChanged);

    m_recv = new lanshare::LanReceiver(this);
    connect(m_recv, &lanshare::LanReceiver::requestArrived,
            this, &LanShareService::requestArrived);
    connect(m_recv, &lanshare::LanReceiver::fileProgress,
            this, &LanShareService::receiveProgress);
    connect(m_recv, &lanshare::LanReceiver::finished,
            this, &LanShareService::receiveFinished);

    m_send = new lanshare::LanSender(this);
    connect(m_send, &lanshare::LanSender::rejected,
            this, &LanShareService::sendRejected);
    connect(m_send, &lanshare::LanSender::progress,
            this, &LanShareService::sendProgress);
    connect(m_send, &lanshare::LanSender::fileStarted,
            this, &LanShareService::sendFileStarted);
    connect(m_send, &lanshare::LanSender::finished,
            this, &LanShareService::sendFinished);
}

LanShareService *LanShareService::instance()
{
    static LanShareService s;
    return &s;
}

QString LanShareService::selfName()
{
    return QSysInfo::machineHostName();
}

QString LanShareService::localAddress()
{
    // 用 UDP "connect" 探测默认路由出口：操作系统为 8.8.8.8 选定的出口地址
    // 就是真正对外通信的网卡（不会误选 VMnet1/VMnet8 之类虚拟网卡）。
    // connectToHost 只查路由不发包，无网络时保持 Unconnected，走下面的兜底。
    {
        QUdpSocket probe;
        probe.connectToHost(QHostAddress(QStringLiteral("8.8.8.8")), 53);
        if (probe.state() == QAbstractSocket::ConnectedState) {
            const QHostAddress la = probe.localAddress();
            if (la.protocol() == QAbstractSocket::IPv4Protocol && !la.isNull() && !la.isLoopback())
                return la.toString();
        }
    }
    const auto ifaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &ni : ifaces) {
        if (!(ni.flags() & QNetworkInterface::IsUp) || ni.flags() & QNetworkInterface::IsLoopBack)
            continue;
        for (const QNetworkAddressEntry &e : ni.addressEntries()) {
            const QHostAddress ip = e.ip();
            if (ip.protocol() == QAbstractSocket::IPv4Protocol && !ip.isLoopback())
                return ip.toString();
        }
    }
    return QStringLiteral("127.0.0.1");
}

QString LanShareService::localAddressForPeer(const QString &peerIp)
{
    const QHostAddress peer(peerIp);
    if (peer.protocol() != QAbstractSocket::IPv4Protocol)
        return localAddress();
    // 找与对端同子网的本机地址 —— 对端能直接到达的就是它
    const auto ifaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &ni : ifaces) {
        if (!(ni.flags() & QNetworkInterface::IsUp) || ni.flags() & QNetworkInterface::IsLoopBack)
            continue;
        for (const QNetworkAddressEntry &e : ni.addressEntries()) {
            const QHostAddress ip = e.ip();
            if (ip.protocol() != QAbstractSocket::IPv4Protocol || ip.isNull() || ip.isLoopback())
                continue;
            // 同子网：peer & mask == ip & mask（Qt5 没有 prefixLengthFromNetmask）
            const quint32 mask = e.netmask().toIPv4Address();
            if ((peer.toIPv4Address() & mask) == (ip.toIPv4Address() & mask))
                return ip.toString();
        }
    }
    return localAddress();
}

QString LanShareService::defaultSaveDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)
            + QStringLiteral("/ImgLooking 接收");
}

void LanShareService::ensureStarted()
{
    if (m_started)
        return;
    m_started = true;
    if (!m_recv->start(saveDir())) {
        qWarning("lanshare: TCP listen failed, receive disabled this session");
        return;
    }
    m_recv->setAccepting(receiveEnabled());
    m_disc->start(selfName(), m_recv->port());
    // 开机不广播：只有用户打开「允许接收」才出现在别人列表里
    m_disc->setAdvertise(receiveEnabled());
}

void LanShareService::shutdown()
{
    if (!m_started)
        return;
    m_started = false;
    m_send->cancel();
    m_disc->stop(); // 发 bye，让对方列表立刻摘掉自己
    m_recv->stop();
}

bool LanShareService::receiveEnabled() const
{
    return settings()->value(QStringLiteral("lan/recvEnabled"), false).toBool();
}

void LanShareService::setReceiveEnabled(bool on)
{
    settings()->setValue(QStringLiteral("lan/recvEnabled"), on);
    ensureStarted();
    // 双保险：TCP 层拒收新请求 + 心跳带 recv 标记让对端立刻摘除
    m_recv->setAccepting(on);
    m_disc->setAdvertise(on);
}

QString LanShareService::saveDir() const
{
    return settings()
            ->value(QStringLiteral("lan/saveDir"), defaultSaveDir())
            .toString();
}

void LanShareService::setSaveDir(const QString &dir)
{
    settings()->setValue(QStringLiteral("lan/saveDir"), dir);
    m_recv->setSaveDir(dir);
}

QVector<lanshare::LanDiscovery::Device> LanShareService::devices() const
{
    return m_disc->devices();
}

void LanShareService::sendTo(const lanshare::LanDiscovery::Device &dev,
                             const QStringList &paths)
{
    ensureStarted();
    m_send->sendTo(dev.host, dev.port, paths);
}

void LanShareService::acceptRequest(const QString &token)
{
    m_recv->accept(token);
}

void LanShareService::rejectRequest(const QString &token, const QString &reason)
{
    m_recv->reject(token, reason);
}

void LanShareService::cancelReceive(const QString &token)
{
    m_recv->cancel(token);
}
