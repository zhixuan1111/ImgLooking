#pragma once

#include <QByteArray>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QString>
#include <QVector>

class QTcpServer;
class QTcpSocket;
class QTimer;

namespace urlshare
{

// 一条分享链接记录。对象本体与缩略图都存在本机数据目录里：
// dataDir/objects/<id>.<ext>、dataDir/thumbs/<id>.png、dataDir/records.json。
struct ShareRecord
{
    QString id;         // 随机 token（也是链接末段）
    QString url;        // 生成时确定的完整链接（后续改端口不影响旧链接文本）
    QString sourceKey;  // 图片来源身份："local:<abs path>" 或 "url:<normalized>"
    QString sourcePath; // 本地原图路径 / URL 临时缓存路径；纯历史记录可能为空
    QString sourceUrl;  // 来自 URL 加载的图片的原始地址
    QString name;       // 展示名（不含路径）
    QString mime;
    QString objectPath; // 服务端副本路径；撤销/过期清理后为空
    QString thumbPath;
    qint64 sizeBytes = 0;
    int width = 0;
    int height = 0;
    qint64 createdAt = 0;
    qint64 expiresAt = 0;
    bool revoked = false;
    QImage thumb;
};

// 一条「整个文件夹」分享记录：拿到一个随机 token，按白名单内的相对路径访问任意图片。
// 服务端直读原图，不复制副本；撤销或过期后整份分享立即失效。
struct FolderShare
{
    QString token;        // 随机 token（/f/<token>/ 的路径段）
    QString rootPath;     // 文件夹绝对路径
    QStringList relPaths; // 允许访问的图片相对路径白名单（'/' 分隔，不含前导 '/'）
    QString baseUrl;      // 生成时确定的基地址
    qint64 createdAt = 0;
    qint64 expiresAt = 0;
    bool revoked = false;
};

// 内置本机分享服务 + 链接记录仓库。
// - 在 0.0.0.0 上监听一个 HTTP 端口，直接向拿到链接的人提供图片与失效页；
// - 记录与图片副本落盘，软件运行期间（跨重启）到期前一直可访问；
// - 到期/撤销立即在访问层拒绝，副本文件在到期时由定时清理删除。
class ShareService : public QObject
{
    Q_OBJECT

public:
    explicit ShareService(const QString &dataDir = QString(), QObject *parent = nullptr);
    ~ShareService() override;

    static ShareService &instance();

    // —— 服务 ——
    bool ensureServerStarted(QString *error = nullptr);
    void stopServer();
    bool serverRunning() const;
    int serverPort() const;
    // 分享服务总开关（设置页胶囊开关）：关掉后不再随面板激活自动启动
    bool serviceEnabled() const;
    void setServiceEnabled(bool on);
    QString serverError() const;
    // 生成链接时使用的基地址：publicBase（若设置）或 http://<本机局域网IP>:<实际端口>
    QString baseUrl() const;
    QString dataDir() const
    {
        return m_dataDir;
    }
    // 设置变更后调用：端口变了就重启监听；关闭「记住记录」会清空落盘列表
    void reloadConfig();

    // —— 链接 ——
    // 成功返回新记录（归本服务所有，勿 delete）；失败返回 nullptr 并写入 error。
    // expiresAtOverrideMs > 0 仅用于测试（指定绝对到期时刻）。
    ShareRecord *createLink(const QByteArray &bytes, const QString &sourceKey, const QString &name,
                            const QImage &thumb, int width, int height, const QString &sourcePath,
                            const QString &sourceUrl, QString *error,
                            qint64 expiresAtOverrideMs = 0);
    bool revoke(const QString &id);
    // 文件夹分享：生成 / 查询 / 撤销；relPaths 是相对 rootPath 的图片路径（统一 '/'）
    FolderShare *createFolderShare(const QString &rootPath, const QStringList &relPaths,
                                   QString *error, qint64 expiresAtOverrideMs = 0);
    FolderShare *folderShare(const QString &token) const;
    // 当前无令牌直链指向的文件夹分享（未撤销未过期时非空）
    FolderShare *directFolderShare() const;
    QVector<FolderShare *> folderShares() const
    {
        return m_folders;
    } // 新 → 旧
    bool revokeFolderShare(const QString &token);
    QString folderIndexUrlFor(const QString &token) const;
    QString folderDirectIndexUrl() const;
    static QString folderRawUrlFor(const FolderShare *fs, const QString &relPath);
    static QString folderViewUrlFor(const FolderShare *fs, const QString &relPath);
    static QString folderDirectUrlFor(const FolderShare *fs, const QString &relPath);
    static bool isActiveFolder(const FolderShare *fs, qint64 now);
    // 撤销（可选）并删除某张图的全部记录元数据（不改本地原图）
    bool dropRecordsForSource(const QString &sourceKey, bool revokeActive);
    // 撤销全部有效链接并清空全部记录与副本（「清除本机记录」）
    void clearAllData();

    QVector<ShareRecord *> records() const
    {
        return m_records;
    } // 新 → 旧
    QVector<ShareRecord *> recordsForSource(const QString &sourceKey) const;
    ShareRecord *record(const QString &id) const;
    int activeCountForSource(const QString &sourceKey) const;
    bool hasActiveRecords() const; // 是否存在仍有效的链接（供按需停用判断）

    void purgeExpiredNow();
    qint64 nowMs() const;
    static bool isActive(const ShareRecord *r, qint64 nowMs);
    static bool isExpired(const ShareRecord *r, qint64 nowMs);

signals:
    void recordsChanged();
    void serverStateChanged();

private:
    struct Conn
    {
        QByteArray buf;
        bool handled = false;
    };

    void loadHistory();
    void persist();
    void loadFolderHistory();
    void persistFolders();
    void trimFolderHistory();
    void syncTimer();
    void wipeDataDir();
    void trimHistory();
    void enforceSourcePolicy(const QString &sourceKey, const QString &keepId);
    void revokeRaw(ShareRecord *r);
    void deleteRecordFiles(ShareRecord *r);
    void removeRecordRaw(ShareRecord *r);
    QString newId() const;
    QString viewUrlFor(const QString &id) const;

    void onNewConnection();
    void onReadyRead(QTcpSocket *sock);
    void handleRequest(QTcpSocket *sock, const QByteArray &method, const QByteArray &target,
                       const QHash<QByteArray, QByteArray> &headers);
    void handleFolderRequest(QTcpSocket *sock, const QByteArray &method, const QString &rest,
                             bool headOnly);
    void handleDirectRequest(QTcpSocket *sock, const QByteArray &method, const QString &path,
                             bool headOnly);
    void sendHtml(QTcpSocket *sock, int code, const QString &reason, const QString &html,
                  bool headOnly);

    QString m_dataDir;
    bool m_loaded = false;
    QVector<ShareRecord *> m_records; // 新 → 旧
    QHash<QString, ShareRecord *> m_byId;
    QVector<FolderShare *> m_folders; // 新 → 旧
    QHash<QString, FolderShare *> m_folderById;
    QString m_directToken; // 当前无令牌直链指向的文件夹分享（撤销即清空，不回退旧分享）
    QTcpServer *m_server = nullptr;
    QHash<QTcpSocket *, Conn *> m_conns;
    QTimer *m_timer = nullptr;
    QString m_lastError;
    int m_requestedPort = 0;
};

} // namespace urlshare
