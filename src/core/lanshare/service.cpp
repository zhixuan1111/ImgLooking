#include "core/lanshare/service.h"

#include "core/lanshare/sender.h"
#include "core/lanshare/webupload.h"
#include "core/urlshare/util.h"

#include <QDir>
#include <QNetworkInterface>
#include <QSettings>
#include <QStandardPaths>

namespace
{

QSettings *settings()
{
    static QSettings s(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
    return &s;
}

} // namespace

LanShareService::LanShareService(QObject *parent) : QObject(parent)
{
    m_disc = new lanshare::LanDiscovery(this);
    connect(m_disc, &lanshare::LanDiscovery::devicesChanged, this,
            &LanShareService::devicesChanged);

    m_recv = new lanshare::LanReceiver(this);
    connect(m_recv, &lanshare::LanReceiver::requestArrived, this, &LanShareService::requestArrived);
    connect(m_recv, &lanshare::LanReceiver::fileProgress, this, &LanShareService::receiveProgress);
    connect(m_recv, &lanshare::LanReceiver::finished, this, &LanShareService::receiveFinished);

    m_send = new lanshare::LanSender(this);
    connect(m_send, &lanshare::LanSender::rejected, this, &LanShareService::sendRejected);
    connect(m_send, &lanshare::LanSender::progress, this, &LanShareService::sendProgress);
    connect(m_send, &lanshare::LanSender::fileStarted, this, &LanShareService::sendFileStarted);
    connect(m_send, &lanshare::LanSender::finished, this, &LanShareService::sendFinished);

    m_web = new WebUploadServer(this);
    connect(m_web, &WebUploadServer::requestArrived, this, &LanShareService::requestArrived);
    connect(m_web, &WebUploadServer::receiveProgress, this, &LanShareService::receiveProgress);
    connect(m_web, &WebUploadServer::finished, this, &LanShareService::receiveFinished);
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
    // 与图片 URL 分享共用同一套网卡过滤，避免 VPN/TUN 抢默认路由时
    // 展示 28.0.0.1 这类局域网不可达地址（扫码/手输网址会失败）
    return urlshare::localIPv4();
}

QString LanShareService::localAddressForPeer(const QString &peerIp)
{
    const QHostAddress peer(peerIp);
    if (peer.protocol() != QAbstractSocket::IPv4Protocol)
        return localAddress();
    // 找与对端同子网的本机地址 —— 对端能直接到达的就是它
    const auto ifaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &ni : ifaces)
    {
        if (!(ni.flags() & QNetworkInterface::IsUp) || ni.flags() & QNetworkInterface::IsLoopBack)
            continue;
        for (const QNetworkAddressEntry &e : ni.addressEntries())
        {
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
    return QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) +
           QStringLiteral("/ImgLooking 接收");
}

void LanShareService::ensureStarted()
{
    if (m_started)
        return;
    m_started = true;
    if (!m_recv->start(saveDir()))
    {
        qWarning("lanshare: TCP listen failed, receive disabled this session");
        return;
    }
    m_recv->setAccepting(receiveEnabled());
    m_disc->start(selfName(), m_recv->port());
    // 开机不广播：只有用户打开「允许接收」才出现在别人列表里
    m_disc->setAdvertise(receiveEnabled());
    m_web->setComputerName(selfName());
    m_web->setSaveDir(saveDir());
    if (webUploadEnabled())
        m_web->start(webUploadPort());
}

void LanShareService::shutdown()
{
    if (!m_started)
        return;
    m_started = false;
    m_send->cancel();
    m_disc->stop(); // 发 bye，让对方列表立刻摘掉自己
    m_recv->stop();
    m_web->stop();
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

bool LanShareService::webUploadEnabled() const
{
    return settings()->value(QStringLiteral("lan/webUploadEnabled"), false).toBool();
}

void LanShareService::setWebUploadEnabled(bool on)
{
    settings()->setValue(QStringLiteral("lan/webUploadEnabled"), on);
    ensureStarted();
    m_web->setComputerName(selfName());
    m_web->setSaveDir(saveDir());
    if (on)
        m_web->start(webUploadPort());
    else
        m_web->stop();
}

int LanShareService::webUploadPort() const
{
    int p = settings()->value(QStringLiteral("lan/webPort"), 9000).toInt();
    if (p < 1 || p > 65535)
        p = 9000;
    return p;
}

QString LanShareService::webUploadUrl() const
{
    return m_web->running() ? m_web->url() : QString();
}

QString LanShareService::saveDir() const
{
    return settings()->value(QStringLiteral("lan/saveDir"), defaultSaveDir()).toString();
}

void LanShareService::setSaveDir(const QString &dir)
{
    settings()->setValue(QStringLiteral("lan/saveDir"), dir);
    m_recv->setSaveDir(dir);
    m_web->setSaveDir(dir);
}

QVector<lanshare::LanDiscovery::Device> LanShareService::devices() const
{
    return m_disc->devices();
}

void LanShareService::sendTo(const lanshare::LanDiscovery::Device &dev, const QStringList &paths)
{
    ensureStarted();
    m_send->sendTo(dev.host, dev.port, paths);
}

void LanShareService::acceptRequest(const QString &token)
{
    m_recv->accept(token);
    m_web->accept(token);
}

void LanShareService::rejectRequest(const QString &token, const QString &reason)
{
    m_recv->reject(token, reason);
    m_web->reject(token, reason);
}

void LanShareService::cancelReceive(const QString &token)
{
    m_recv->cancel(token);
    m_web->cancel(token);
}
