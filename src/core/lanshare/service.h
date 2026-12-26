#pragma once

#include <QObject>
#include <QVector>

#include "core/lanshare/discovery.h"
#include "core/lanshare/protocol.h"
#include "core/lanshare/receiver.h"

namespace lanshare
{
class LanSender;
}
class WebUploadServer;

// ---------------------------------------------------------------------------
// 局域网传图对外唯一入口：聚合发现 / 接收 / 发送，读写 QSettings。
// 懒启动：面板打开（或需要发送）时 ensureStarted()，main.cpp 退出时 shutdown()。
// ---------------------------------------------------------------------------
class LanShareService : public QObject
{
    Q_OBJECT

public:
    static LanShareService *instance();

    static QString selfName();     // 本机主机名（设备列表展示用）
    static QString localAddress(); // 本机局域网 IPv4（默认路由出口，展示用）
    static QString localAddressForPeer(const QString &peerIp); // 与对端同网段的本机 IPv4
    static QString defaultSaveDir();                           // 图片\ImgLooking 接收

    void ensureStarted();
    void shutdown();
    bool started() const
    {
        return m_started;
    }

    bool receiveEnabled() const;
    void setReceiveEnabled(bool on); // 会同步开关广播

    // 跨设备上传（9000 端口网页，默认关闭、按需监听）
    bool webUploadEnabled() const;
    void setWebUploadEnabled(bool on);
    int webUploadPort() const;
    QString webUploadUrl() const;
    WebUploadServer *rawWebUpload() const
    {
        return m_web;
    } // 测试用

    QString saveDir() const;
    void setSaveDir(const QString &dir);

    QVector<lanshare::LanDiscovery::Device> devices() const;

    void sendTo(const lanshare::LanDiscovery::Device &dev, const QStringList &paths);
    void acceptRequest(const QString &token);
    void rejectRequest(const QString &token, const QString &reason = QString());
    void cancelReceive(const QString &token);

    lanshare::LanSender *rawSender() const
    {
        return m_send;
    } // 回环测试用

signals:
    void devicesChanged();
    void requestArrived(const QString &token, const QString &peerName,
                        const QVector<lanshare::IncomingFile> &files, qint64 total);
    void receiveProgress(const QString &token, int index, qint64 received, qint64 total);
    void receiveFinished(const QString &token, int count, const QString &error,
                         const QStringList &savedPaths);

    void sendRejected(const QString &reason);
    void sendProgress(qint64 sent, qint64 total);
    void sendFileStarted(int index, int count, const QString &name);
    void sendFinished(int count, const QString &error);

private:
    explicit LanShareService(QObject *parent = nullptr);

    lanshare::LanDiscovery *m_disc = nullptr;
    lanshare::LanReceiver *m_recv = nullptr;
    lanshare::LanSender *m_send = nullptr;
    WebUploadServer *m_web = nullptr;
    bool m_started = false;
};
