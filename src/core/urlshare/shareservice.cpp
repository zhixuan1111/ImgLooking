#include "core/urlshare/shareservice.h"

#include "core/urlshare/config.h"
#include "core/urlshare/util.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QRegularExpression>
#include <QUrl>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUuid>

#include <algorithm>

namespace urlshare
{
namespace
{

QString resolveDataDir()
{
    const QString env = qEnvironmentVariable("IMGLOOKING_URLSHARE_DIR");
    if (!env.isEmpty())
        return env;
    QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (base.isEmpty())
        base = QDir::tempPath() + QStringLiteral("/ImgLooking");
    return base + QStringLiteral("/urlshare");
}

QByteArray reasonPhrase(int code)
{
    switch (code)
    {
    case 200:
        return "OK";
    case 400:
        return "Bad Request";
    case 404:
        return "Not Found";
    case 405:
        return "Method Not Allowed";
    case 410:
        return "Gone";
    case 413:
        return "Payload Too Large";
    case 431:
        return "Request Header Fields Too Large";
    default:
        return "OK";
    }
}

const char *kPageCss = R"CSS(
:root { color-scheme: light dark; }
* { box-sizing: border-box; }
html, body { height: 100%; margin: 0; }
body { background: #f4f3ef; color: #23231f;
  font-family: "Segoe UI", "Microsoft YaHei", system-ui, sans-serif;
  display: flex; flex-direction: column; align-items: center; justify-content: center;
  min-height: 100vh; padding: 24px 16px; }
.card { display: flex; flex-direction: column; align-items: center; gap: 14px;
  max-width: 100%; }
img { display: block; max-width: 100%; max-height: calc(100vh - 110px);
  border-radius: 10px; box-shadow: 0 6px 28px rgba(0,0,0,.14);
  background: #fff; }
h1 { font-size: 20px; font-weight: 600; margin: 0; }
p { margin: 0; color: #6a6862; font-size: 14px; line-height: 1.6; text-align: center;
  max-width: 420px; }
footer { margin-top: 4px; color: #94918a; font-size: 12px; line-height: 1.7;
  text-align: center; }
.dim { color: #a3a099; font-size: 11px; }
.brand { display: inline-flex; align-items: center; gap: 6px; }
.dot { width: 7px; height: 7px; border-radius: 50%; background: #7c72e0; display: inline-block; }
ul { list-style: none; margin: 0; padding: 0; text-align: left; max-height: 60vh;
  overflow: auto; width: min(560px, 100%); }
li { padding: 6px 10px; border-bottom: 1px solid rgba(128,128,128,.18);
  font-size: 13px; word-break: break-all; }
a { color: #7c72e0; text-decoration: none; }
a:hover { text-decoration: underline; }
@media (prefers-color-scheme: dark) {
  body { background: #1c1b19; color: #ecebe6; }
  p { color: #a9a69e; }
  footer, .dim { color: #85827b; }
  img { background: #262522; box-shadow: 0 6px 28px rgba(0,0,0,.45); }
}
)CSS";

QString pageShell(const QString &title, const QString &bodyHtml)
{
    return QStringLiteral("<!doctype html><html lang=\"zh-CN\"><head>"
                          "<meta charset=\"utf-8\">"
                          "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
                          "<meta name=\"robots\" content=\"noindex,nofollow\">"
                          "<title>%1</title><style>%2</style></head>"
                          "<body>%3</body></html>")
        .arg(urlshare::htmlEscape(title), QString::fromUtf8(kPageCss), bodyHtml);
}

QString messagePageHtml(const QString &title, const QString &message)
{
    const QString body = QStringLiteral("<main class=\"card\"><h1>%1</h1><p>%2</p></main>"
                                        "<footer><span class=\"brand\"><span class=\"dot\"></span>"
                                        "ImgLooking 图片分享</span></footer>")
                             .arg(urlshare::htmlEscape(title), urlshare::htmlEscape(message));
    return pageShell(title, body);
}

QString viewerPageHtml(const QString &id, const QString &remainText)
{
    const QString body =
        QStringLiteral(
            "<main class=\"card\"><img src=\"/s/%1/raw\" alt=\"分享的图片\">"
            "</main><footer>由 ImgLooking 分享 · 此链接将在 <b>%2</b> 后失效"
            "<br><span class=\"dim\">此链接由分享者的软件直接提供，仅在对方软件运行期间可访问。</span>"
            "</footer>")
            .arg(id, urlshare::htmlEscape(remainText));
    return pageShell(QStringLiteral("图片分享"), body);
}

QString encodeRelPath(const QString &rel)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(rel, QByteArray("/")));
}

QString folderViewerPageHtml(const QString &token, const QString &encodedRel,
                             const QString &remainText)
{
    const QString body =
        QStringLiteral(
            "<main class=\"card\"><img src=\"/f/%1/raw/%2\" alt=\"分享的图片\">"
            "</main><footer>由 ImgLooking 分享 · 此链接将在 <b>%3</b> 后失效"
            "<br><a href=\"/f/%1/\">查看文件夹内全部图片</a>"
            "<br><span class=\"dim\">此链接由分享者的软件直接提供，仅在对方软件运行期间可访问。</span>"
            "</footer>")
            .arg(token, encodedRel, urlshare::htmlEscape(remainText));
    return pageShell(QStringLiteral("图片分享"), body);
}

QString folderIndexPageHtml(const FolderShare *fs, const QString &remainText)
{
    QStringList items;
    for (const QString &rel : fs->relPaths)
    {
        const QString enc = encodeRelPath(rel);
        items << QStringLiteral("<li><a href=\"/f/%1/view/%2\">%3</a> · "
                                "<a href=\"/f/%1/raw/%2\">原图</a></li>")
                     .arg(fs->token, enc, urlshare::htmlEscape(rel));
    }
    const QString body =
        QStringLiteral("<main class=\"card\"><h1>查看模式 · 文件夹目录</h1>"
                       "<p>共 %1 张图片 · 此链接将在 <b>%2</b> 后失效</p>"
                       "<p class=\"dim\">点击进入带有效期提示的查看页；链接含访问令牌，"
                       "到期或撤销后失效。</p>"
                       "<ul>%3</ul></main>"
                       "<footer><span class=\"brand\"><span class=\"dot\"></span>"
                       "ImgLooking 图片分享 · 查看模式</span></footer>")
            .arg(QString::number(fs->relPaths.size()), urlshare::htmlEscape(remainText),
                 items.join(QString()));
    return pageShell(QStringLiteral("文件夹目录 · 查看模式"), body);
}

QString directIndexPageHtml(const QStringList &relPaths, const QString &remainText)
{
    QStringList items;
    for (const QString &rel : relPaths)
    {
        const QString enc = encodeRelPath(rel);
        items << QStringLiteral("<li><a href=\"/%1\">%2</a></li>")
                     .arg(enc, urlshare::htmlEscape(rel));
    }
    const QString body =
        QStringLiteral("<main class=\"card\"><h1>直链模式 · 文件夹目录</h1>"
                       "<p>共 %1 张图片 · 此分享将在 <b>%2</b> 后失效</p>"
                       "<p class=\"dim\">点击文件名直接打开原图；把链接末尾的相对路径换成列表中"
                       "其他路径即可访问对应图片。链接不含访问令牌，撤销或到期后立即失效。</p>"
                       "<ul>%3</ul></main>"
                       "<footer><span class=\"brand\"><span class=\"dot\"></span>"
                       "ImgLooking 图片直链 · 直链模式</span></footer>")
            .arg(QString::number(relPaths.size()), urlshare::htmlEscape(remainText),
                 items.join(QString()));
    return pageShell(QStringLiteral("文件夹目录 · 直链模式"), body);
}

// 图片直链响应头与 Python 内置文件服务保持一致：不附加 CSP sandbox / nosniff，
// 否则浏览器会把独立图片退化成左上角贴边渲染，而不是居中的图片查看器。
void appendImageHeaders(QByteArray &resp, const QByteArray &mime, qint64 size)
{
    resp += "HTTP/1.1 200 OK\r\n";
    resp += "Content-Type: " + mime + "\r\n";
    resp += "Content-Length: " + QByteArray::number(size) + "\r\n";
    resp += "Cache-Control: no-store\r\n";
    resp += "Connection: close\r\n\r\n";
}

} // namespace

ShareService::ShareService(const QString &dataDir, QObject *parent)
    : QObject(parent), m_dataDir(dataDir.isEmpty() ? resolveDataDir() : dataDir)
{
    QDir().mkpath(m_dataDir + QStringLiteral("/objects"));
    QDir().mkpath(m_dataDir + QStringLiteral("/thumbs"));
    loadHistory();
    loadFolderHistory();

    m_timer = new QTimer(this);
    m_timer->setInterval(30000);
    connect(m_timer, &QTimer::timeout, this, &ShareService::purgeExpiredNow);
    syncTimer();
}

// 过期清理闹钟只在「还有活着的副本需要到期清理」时运行；
// 没有记录 / 全部已撤销或已清理时停掉，避免常驻后台空转。
void ShareService::syncTimer()
{
    if (!m_timer)
        return;
    bool need = false;
    for (const ShareRecord *r : m_records)
    {
        if (!r->revoked && !r->objectPath.isEmpty())
        {
            need = true;
            break;
        }
    }
    if (!need)
    {
        for (const FolderShare *fs : m_folders)
        {
            if (!fs->revoked && !fs->relPaths.isEmpty())
            {
                need = true;
                break;
            }
        }
    }
    if (need && !m_timer->isActive())
        m_timer->start();
    else if (!need && m_timer->isActive())
        m_timer->stop();
}

ShareService::~ShareService()
{
    stopServer();
    qDeleteAll(m_records);
    m_records.clear();
    m_byId.clear();
    qDeleteAll(m_folders);
    m_folders.clear();
    m_folderById.clear();
}

ShareService &ShareService::instance()
{
    // 故意不析构（随进程退出）：避免静态析构与 socket 事件顺序打架
    static ShareService *s = new ShareService();
    return *s;
}

qint64 ShareService::nowMs() const
{
    return QDateTime::currentMSecsSinceEpoch();
}

bool ShareService::isActive(const ShareRecord *r, qint64 now)
{
    return r && !r->revoked && now < r->expiresAt && !r->objectPath.isEmpty();
}

bool ShareService::isExpired(const ShareRecord *r, qint64 now)
{
    return r && !r->revoked && now >= r->expiresAt;
}

// ---------------------------------------------------------------------------
// 记录仓库
// ---------------------------------------------------------------------------

void ShareService::loadHistory()
{
    m_loaded = true;
    QDir dir(m_dataDir);
    const Settings st = loadSettings();
    if (!st.rememberRecords)
    {
        // 「不记住」：清掉上次留下的记录与对象，避免旧链接在本机继续可访问
        wipeDataDir();
        return;
    }
    QFile f(m_dataDir + QStringLiteral("/records.json"));
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    f.close();
    if (!doc.isArray())
        return;
    const QJsonArray arr = doc.array();
    const qint64 now = nowMs();
    for (const QJsonValue &v : arr)
    {
        const QJsonObject o = v.toObject();
        ShareRecord *r = new ShareRecord;
        r->id = o.value(QStringLiteral("id")).toString();
        r->url = o.value(QStringLiteral("url")).toString();
        r->sourceKey = o.value(QStringLiteral("sourceKey")).toString();
        r->sourcePath = o.value(QStringLiteral("sourcePath")).toString();
        r->sourceUrl = o.value(QStringLiteral("sourceUrl")).toString();
        r->name = o.value(QStringLiteral("name")).toString();
        r->mime = o.value(QStringLiteral("mime")).toString();
        r->sizeBytes = qint64(o.value(QStringLiteral("size")).toDouble());
        r->width = o.value(QStringLiteral("width")).toInt();
        r->height = o.value(QStringLiteral("height")).toInt();
        r->createdAt = qint64(o.value(QStringLiteral("createdAt")).toDouble());
        r->expiresAt = qint64(o.value(QStringLiteral("expiresAt")).toDouble());
        r->revoked = o.value(QStringLiteral("revoked")).toBool(false);
        const QString objName = o.value(QStringLiteral("object")).toString();
        if (!objName.isEmpty())
        {
            const QString p = m_dataDir + QStringLiteral("/objects/") + objName;
            if (QFileInfo::exists(p))
                r->objectPath = p;
        }
        const QString thumbName = o.value(QStringLiteral("thumb")).toString();
        if (!thumbName.isEmpty())
        {
            const QString p = m_dataDir + QStringLiteral("/thumbs/") + thumbName;
            if (QFileInfo::exists(p))
            {
                r->thumbPath = p;
                r->thumb.load(p);
            }
        }
        if (r->id.isEmpty() || r->url.isEmpty() || r->sourceKey.isEmpty())
        {
            delete r;
            continue;
        }
        if (!r->objectPath.isEmpty() && !isActive(r, now) && now >= r->expiresAt && !r->revoked)
        {
            // 过期副本：读进来时顺手删掉本体
            QFile::remove(r->objectPath);
            r->objectPath.clear();
        }
        m_records.append(r);
    }
    std::sort(m_records.begin(), m_records.end(), [](const ShareRecord *a, const ShareRecord *b)
              { return a->createdAt > b->createdAt; });
    for (ShareRecord *r : m_records)
        m_byId.insert(r->id, r);
    trimHistory();
}

void ShareService::persist()
{
    const Settings st = loadSettings();
    QJsonArray arr;
    if (st.rememberRecords)
    {
        for (const ShareRecord *r : m_records)
        {
            QJsonObject o;
            o.insert(QStringLiteral("id"), r->id);
            o.insert(QStringLiteral("url"), r->url);
            o.insert(QStringLiteral("sourceKey"), r->sourceKey);
            o.insert(QStringLiteral("sourcePath"), r->sourcePath);
            o.insert(QStringLiteral("sourceUrl"), r->sourceUrl);
            o.insert(QStringLiteral("name"), r->name);
            o.insert(QStringLiteral("mime"), r->mime);
            o.insert(QStringLiteral("size"), double(r->sizeBytes));
            o.insert(QStringLiteral("width"), r->width);
            o.insert(QStringLiteral("height"), r->height);
            o.insert(QStringLiteral("createdAt"), double(r->createdAt));
            o.insert(QStringLiteral("expiresAt"), double(r->expiresAt));
            o.insert(QStringLiteral("revoked"), r->revoked);
            o.insert(QStringLiteral("object"),
                     r->objectPath.isEmpty() ? QString() : QFileInfo(r->objectPath).fileName());
            o.insert(QStringLiteral("thumb"),
                     r->thumbPath.isEmpty() ? QString() : QFileInfo(r->thumbPath).fileName());
            arr.append(o);
        }
    }
    QSaveFile f(m_dataDir + QStringLiteral("/records.json"));
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    f.commit();
    persistFolders();
    syncTimer();
}

void ShareService::loadFolderHistory()
{
    const Settings st = loadSettings();
    if (!st.rememberRecords)
    {
        wipeDataDir();
        return;
    }
    QFile f(m_dataDir + QStringLiteral("/folders.json"));
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    f.close();
    if (!doc.isArray())
        return;
    const qint64 now = nowMs();
    bool sawDirect = false;
    for (const QJsonValue &v : doc.array())
    {
        const QJsonObject o = v.toObject();
        FolderShare *fs = new FolderShare;
        fs->token = o.value(QStringLiteral("token")).toString();
        fs->rootPath = o.value(QStringLiteral("rootPath")).toString();
        fs->baseUrl = o.value(QStringLiteral("baseUrl")).toString();
        fs->createdAt = qint64(o.value(QStringLiteral("createdAt")).toDouble());
        fs->expiresAt = qint64(o.value(QStringLiteral("expiresAt")).toDouble());
        fs->revoked = o.value(QStringLiteral("revoked")).toBool(false);
        for (const QJsonValue &p : o.value(QStringLiteral("relPaths")).toArray())
        {
            const QString rel = p.toString();
            if (!rel.isEmpty())
                fs->relPaths.append(rel);
        }
        if (fs->token.isEmpty() || fs->rootPath.isEmpty() || fs->baseUrl.isEmpty() ||
            fs->relPaths.isEmpty())
        {
            delete fs;
            continue;
        }
        if (!fs->revoked && now >= fs->expiresAt)
        {
            fs->revoked = true;
            fs->relPaths.clear();
        }
        const bool isDirect = o.value(QStringLiteral("direct")).toBool(false);
        if (isDirect && !fs->revoked)
        {
            m_directToken = fs->token;
            sawDirect = true;
        }
        m_folders.append(fs);
        m_folderById.insert(fs->token, fs);
    }
    std::sort(m_folders.begin(), m_folders.end(), [](const FolderShare *a, const FolderShare *b)
              { return a->createdAt > b->createdAt; });
    if (!sawDirect)
    {
        // 兼容旧版 folders.json：没有 direct 标记时取最新一份有效分享
        for (const FolderShare *fs : m_folders)
        {
            if (!fs->revoked)
            {
                m_directToken = fs->token;
                break;
            }
        }
    }
    trimFolderHistory();
}

void ShareService::persistFolders()
{
    QJsonArray arr;
    if (loadSettings().rememberRecords)
    {
        for (const FolderShare *fs : m_folders)
        {
            QJsonObject o;
            o.insert(QStringLiteral("token"), fs->token);
            o.insert(QStringLiteral("rootPath"), fs->rootPath);
            o.insert(QStringLiteral("baseUrl"), fs->baseUrl);
            o.insert(QStringLiteral("createdAt"), double(fs->createdAt));
            o.insert(QStringLiteral("expiresAt"), double(fs->expiresAt));
            o.insert(QStringLiteral("revoked"), fs->revoked);
            o.insert(QStringLiteral("direct"), fs->token == m_directToken);
            QJsonArray paths;
            for (const QString &rel : fs->relPaths)
                paths.append(rel);
            o.insert(QStringLiteral("relPaths"), paths);
            arr.append(o);
        }
    }
    QSaveFile f(m_dataDir + QStringLiteral("/folders.json"));
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    f.commit();
}

void ShareService::trimFolderHistory()
{
    // 最多保留 20 份文件夹分享：先淘汰失效的，再淘汰最旧的
    while (m_folders.size() > 20)
    {
        int victim = -1;
        for (int i = m_folders.size() - 1; i >= 0; --i)
        {
            if (!isActiveFolder(m_folders.at(i), nowMs()))
            {
                victim = i;
                break;
            }
        }
        if (victim < 0)
            victim = m_folders.size() - 1;
        delete m_folders.takeAt(victim);
        m_folderById.clear();
        for (FolderShare *fs : m_folders)
            m_folderById.insert(fs->token, fs);
    }
}

void ShareService::wipeDataDir()
{
    QDir dir(m_dataDir);
    for (const QString &sub : {QStringLiteral("objects"), QStringLiteral("thumbs")})
    {
        QDir d(m_dataDir + QLatin1Char('/') + sub);
        for (const QString &name : d.entryList(QDir::Files))
            d.remove(name);
    }
    QFile::remove(m_dataDir + QStringLiteral("/records.json"));
    QFile::remove(m_dataDir + QStringLiteral("/folders.json"));
    Q_UNUSED(dir)
}

void ShareService::trimHistory()
{
    // 最多 50 条：先淘汰最旧的已失效记录；还不够才动最旧的有效记录（同时撤销）
    while (m_records.size() > 50)
    {
        int victim = -1;
        for (int i = m_records.size() - 1; i >= 0; --i)
        {
            if (!isActive(m_records.at(i), nowMs()))
            {
                victim = i;
                break;
            }
        }
        if (victim < 0)
            victim = m_records.size() - 1;
        removeRecordRaw(m_records.at(victim));
    }
}

void ShareService::deleteRecordFiles(ShareRecord *r)
{
    if (!r->objectPath.isEmpty())
    {
        QFile::remove(r->objectPath);
        r->objectPath.clear();
    }
    if (!r->thumbPath.isEmpty())
    {
        QFile::remove(r->thumbPath);
        r->thumbPath.clear();
    }
}

void ShareService::revokeRaw(ShareRecord *r)
{
    if (!r)
        return;
    r->revoked = true;
    if (!r->objectPath.isEmpty())
    {
        QFile::remove(r->objectPath);
        r->objectPath.clear();
    }
}

void ShareService::removeRecordRaw(ShareRecord *r)
{
    if (!r)
        return;
    deleteRecordFiles(r);
    m_records.removeAll(r);
    m_byId.remove(r->id);
    delete r;
}

QString ShareService::newId() const
{
    for (;;)
    {
        const QString raw = QUuid::createUuid().toRfc4122().toHex(); // 128 bit → 32 hex
        if (!m_byId.contains(raw))
            return raw;
    }
}

QString ShareService::viewUrlFor(const QString &id) const
{
    return baseUrl() + QStringLiteral("/s/") + id;
}

ShareRecord *ShareService::record(const QString &id) const
{
    return m_byId.value(id, nullptr);
}

QVector<ShareRecord *> ShareService::recordsForSource(const QString &sourceKey) const
{
    QVector<ShareRecord *> out;
    for (ShareRecord *r : m_records)
        if (r->sourceKey == sourceKey)
            out.append(r);
    return out; // 保持新 → 旧
}

int ShareService::activeCountForSource(const QString &sourceKey) const
{
    int n = 0;
    for (ShareRecord *r : m_records)
        if (r->sourceKey == sourceKey && isActive(r, nowMs()))
            ++n;
    return n;
}

bool ShareService::hasActiveRecords() const
{
    const qint64 now = nowMs();
    for (const ShareRecord *r : m_records)
    {
        if (isActive(r, now))
            return true;
    }
    for (const FolderShare *fs : m_folders)
    {
        if (isActiveFolder(fs, now))
            return true;
    }
    return false;
}

bool ShareService::isActiveFolder(const FolderShare *fs, qint64 now)
{
    return fs && !fs->revoked && now < fs->expiresAt && !fs->relPaths.isEmpty();
}

void ShareService::enforceSourcePolicy(const QString &sourceKey, const QString &keepId)
{
    const Settings st = loadSettings();
    const qint64 now = nowMs();
    const int allowedOthers = st.keepOldOnRegen ? 2 : 0; // 保留策略：每图最多 3 条有效
    int kept = 0;
    for (ShareRecord *r : m_records)
    {
        if (r->sourceKey != sourceKey || r->id == keepId)
            continue;
        if (!isActive(r, now))
            continue;
        if (kept < allowedOthers)
        {
            ++kept;
            continue;
        }
        revokeRaw(r);
    }
}

ShareRecord *ShareService::createLink(const QByteArray &bytes, const QString &sourceKey,
                                      const QString &name, const QImage &thumb, int width,
                                      int height, const QString &sourcePath,
                                      const QString &sourceUrl, QString *error,
                                      qint64 expiresAtOverrideMs)
{
    auto setErr = [error](const QString &msg)
    {
        if (error)
            *error = msg;
    };
    QString serverErr;
    if (!ensureServerStarted(&serverErr))
    {
        setErr(QStringLiteral("分享服务启动失败：%1").arg(serverErr));
        return nullptr;
    }
    const Settings st = loadSettings();
    const qint64 maxBytes = qint64(st.maxSizeMb) * 1024 * 1024;
    if (bytes.size() > maxBytes)
    {
        setErr(QStringLiteral("图片超过分享服务允许的大小（%1 MB）").arg(st.maxSizeMb));
        return nullptr;
    }
    QString mime = sniffMime(bytes);
    if (mime.isEmpty())
    {
        setErr(QStringLiteral("无法识别这张图片的格式，无法生成链接"));
        return nullptr;
    }
    const QString ext = extensionForMime(mime);

    QDir().mkpath(m_dataDir + QStringLiteral("/objects"));
    QDir().mkpath(m_dataDir + QStringLiteral("/thumbs"));
    const QString id = newId();
    const QString objectPath =
        m_dataDir + QStringLiteral("/objects/") + id + QLatin1Char('.') + ext;
    {
        QSaveFile f(objectPath);
        if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit())
        {
            QFile::remove(objectPath);
            setErr(QStringLiteral("无法写入分享缓存，请检查磁盘空间"));
            return nullptr;
        }
    }
    QString thumbPath;
    if (!thumb.isNull())
    {
        thumbPath = m_dataDir + QStringLiteral("/thumbs/") + id + QStringLiteral(".png");
        if (!thumb.save(thumbPath, "PNG"))
            thumbPath.clear();
    }

    const qint64 now = nowMs();
    ShareRecord *r = new ShareRecord;
    r->id = id;
    r->url = viewUrlFor(id);
    r->sourceKey = sourceKey;
    r->sourcePath = sourcePath;
    r->sourceUrl = sourceUrl;
    r->name = name.isEmpty() ? QStringLiteral("图片") : name;
    r->mime = mime;
    r->objectPath = objectPath;
    r->thumbPath = thumbPath;
    r->sizeBytes = bytes.size();
    r->width = width;
    r->height = height;
    r->createdAt = now;
    r->expiresAt =
        expiresAtOverrideMs > 0 ? expiresAtOverrideMs : now + qint64(st.expiryHours) * 3600 * 1000;
    r->revoked = false;
    r->thumb = thumb;

    m_records.prepend(r);
    m_byId.insert(r->id, r);
    // 先按新策略处理旧链接，再裁剪历史；最后统一落盘与通知
    enforceSourcePolicy(sourceKey, id);
    trimHistory();
    persist();
    emit recordsChanged();
    return m_byId.value(id, nullptr);
}

bool ShareService::revoke(const QString &id)
{
    ShareRecord *r = m_byId.value(id, nullptr);
    if (!r)
        return false;
    if (r->revoked)
        return true;
    revokeRaw(r);
    persist();
    emit recordsChanged();
    return true;
}

FolderShare *ShareService::folderShare(const QString &token) const
{
    return m_folderById.value(token, nullptr);
}

FolderShare *ShareService::directFolderShare() const
{
    FolderShare *fs = m_folderById.value(m_directToken, nullptr);
    return fs && isActiveFolder(fs, nowMs()) ? fs : nullptr;
}

QString ShareService::folderIndexUrlFor(const QString &token) const
{
    return baseUrl() + QStringLiteral("/f/") + token + QLatin1Char('/');
}

QString ShareService::folderDirectIndexUrl() const
{
    return baseUrl() + QLatin1Char('/');
}

QString ShareService::folderDirectUrlFor(const FolderShare *fs, const QString &relPath)
{
    return fs ? fs->baseUrl + QLatin1Char('/') + encodeRelPath(relPath) : QString();
}

QString ShareService::folderRawUrlFor(const FolderShare *fs, const QString &relPath)
{
    return fs ? fs->baseUrl + QStringLiteral("/f/") + fs->token + QStringLiteral("/raw/") +
                    encodeRelPath(relPath)
              : QString();
}

QString ShareService::folderViewUrlFor(const FolderShare *fs, const QString &relPath)
{
    return fs ? fs->baseUrl + QStringLiteral("/f/") + fs->token + QStringLiteral("/view/") +
                    encodeRelPath(relPath)
              : QString();
}

FolderShare *ShareService::createFolderShare(const QString &rootPath, const QStringList &relPaths,
                                             QString *error, qint64 expiresAtOverrideMs)
{
    auto setErr = [error](const QString &msg)
    {
        if (error)
            *error = msg;
    };
    const QDir root(rootPath);
    if (rootPath.isEmpty() || !root.exists())
    {
        setErr(QStringLiteral("文件夹不存在或已被移动"));
        return nullptr;
    }
    const QString rootCanon = QDir(root.canonicalPath()).cleanPath(root.canonicalPath());
    QStringList clean;
    QSet<QString> seen;
    for (QString rel : relPaths)
    {
        rel.replace(QLatin1Char('\\'), QLatin1Char('/'));
        while (rel.startsWith(QLatin1Char('/')))
            rel.remove(0, 1);
        if (rel.isEmpty() || rel.contains(QLatin1String("..")) || rel.contains(QLatin1Char('\0')) ||
            QDir::isAbsolutePath(rel))
            continue;
        const QString abs = QDir::cleanPath(rootCanon + QLatin1Char('/') + rel);
        const QFileInfo fi(abs);
        if (!fi.exists() || !fi.isFile())
            continue;
        const QString canon = fi.canonicalFilePath();
        if (!canon.startsWith(rootCanon + QLatin1Char('/')))
            continue;
        if (!seen.contains(rel))
        {
            seen.insert(rel);
            clean.append(rel);
        }
    }
    if (clean.isEmpty())
    {
        setErr(QStringLiteral("没有可分享的图片文件"));
        return nullptr;
    }
    QString serverErr;
    if (!ensureServerStarted(&serverErr))
    {
        setErr(QStringLiteral("分享服务启动失败：%1").arg(serverErr));
        return nullptr;
    }
    const Settings st = loadSettings();
    const qint64 now = nowMs();
    auto *fs = new FolderShare;
    fs->token = newId();
    fs->rootPath = rootCanon;
    fs->relPaths = clean;
    fs->baseUrl = baseUrl();
    fs->createdAt = now;
    fs->expiresAt =
        expiresAtOverrideMs > 0 ? expiresAtOverrideMs : now + qint64(st.expiryHours) * 3600 * 1000;
    fs->revoked = false;
    m_folders.prepend(fs);
    m_folderById.insert(fs->token, fs);
    m_directToken = fs->token;
    trimFolderHistory();
    persist();
    emit recordsChanged();
    return m_folderById.value(fs->token, nullptr);
}

bool ShareService::revokeFolderShare(const QString &token)
{
    FolderShare *fs = m_folderById.value(token, nullptr);
    if (!fs)
        return false;
    fs->revoked = true;
    fs->relPaths.clear();
    if (m_directToken == token)
        m_directToken.clear();
    persist();
    emit recordsChanged();
    return true;
}

bool ShareService::dropRecordsForSource(const QString &sourceKey, bool revokeActive)
{
    const QVector<ShareRecord *> list = recordsForSource(sourceKey);
    if (list.isEmpty())
        return false;
    for (ShareRecord *r : list)
    {
        if (revokeActive)
            revokeRaw(r);
        removeRecordRaw(r);
    }
    persist();
    emit recordsChanged();
    return true;
}

void ShareService::clearAllData()
{
    const QVector<ShareRecord *> all = m_records;
    for (ShareRecord *r : all)
    {
        deleteRecordFiles(r);
        delete r;
    }
    m_records.clear();
    m_byId.clear();
    qDeleteAll(m_folders);
    m_folders.clear();
    m_folderById.clear();
    m_directToken.clear();
    wipeDataDir();
    persist();
    emit recordsChanged();
}

void ShareService::purgeExpiredNow()
{
    const qint64 now = nowMs();
    bool changed = false;
    for (FolderShare *fs : m_folders)
    {
        if (!fs->revoked && now >= fs->expiresAt)
        {
            fs->revoked = true;
            fs->relPaths.clear();
            changed = true;
        }
    }
    for (ShareRecord *r : m_records)
    {
        if (!r->revoked && now >= r->expiresAt && !r->objectPath.isEmpty())
        {
            QFile::remove(r->objectPath);
            r->objectPath.clear();
            changed = true;
        }
    }
    if (changed)
    {
        persist();
        emit recordsChanged();
    }
    syncTimer();
}

// ---------------------------------------------------------------------------
// 设置变更
// ---------------------------------------------------------------------------

void ShareService::reloadConfig()
{
    const Settings st = loadSettings();
    if (m_server && m_server->isListening() && st.port != m_requestedPort)
    {
        stopServer();
        if (st.serviceEnabled)
            ensureServerStarted();
    }
    if (!st.rememberRecords)
        persist(); // 写空列表：下次启动不再恢复历史
    emit serverStateChanged();
}

// ---------------------------------------------------------------------------
// 内置 HTTP 服务
// ---------------------------------------------------------------------------

bool ShareService::serverRunning() const
{
    return m_server && m_server->isListening();
}

int ShareService::serverPort() const
{
    return serverRunning() ? int(m_server->serverPort()) : 0;
}

bool ShareService::serviceEnabled() const
{
    return loadSettings().serviceEnabled;
}

void ShareService::setServiceEnabled(bool on)
{
    Settings st = loadSettings();
    st.serviceEnabled = on;
    saveSettings(st);
}

QString ShareService::serverError() const
{
    return m_lastError;
}

QString ShareService::baseUrl() const
{
    const Settings st = loadSettings();
    if (!st.publicBase.isEmpty())
        return st.publicBase;
    return QStringLiteral("http://%1:%2")
        .arg(localIPv4())
        .arg(serverPort() > 0 ? serverPort() : st.port);
}

bool ShareService::ensureServerStarted(QString *error)
{
    if (serverRunning())
        return true;
    if (!m_server)
    {
        m_server = new QTcpServer(this);
        connect(m_server, &QTcpServer::newConnection, this, &ShareService::onNewConnection);
    }
    const Settings st = loadSettings();
    m_requestedPort = st.port;
    bool ok = false;
    for (int p = m_requestedPort; p < m_requestedPort + 10 && p <= 65535; ++p)
    {
        if (m_server->listen(QHostAddress::AnyIPv4, quint16(p)))
        {
            ok = true;
            break;
        }
    }
    if (!ok)
    {
        m_lastError = QStringLiteral("端口 %1 被占用，请在设置中更换端口").arg(m_requestedPort);
        if (error)
            *error = m_lastError;
        emit serverStateChanged();
        return false;
    }
    m_lastError.clear();
    emit serverStateChanged();
    return true;
}

void ShareService::stopServer()
{
    if (!m_server)
        return;
    const bool was = m_server->isListening();
    if (was)
        m_server->close();
    const auto socks = m_conns.keys();
    for (QTcpSocket *s : socks)
    {
        s->disconnect(this);
        s->abort();
        s->deleteLater();
    }
    qDeleteAll(m_conns);
    m_conns.clear();
    if (was)
        emit serverStateChanged();
}

void ShareService::onNewConnection()
{
    while (m_server && m_server->hasPendingConnections())
    {
        QTcpSocket *sock = m_server->nextPendingConnection();
        m_conns.insert(sock, new Conn);
        connect(sock, &QTcpSocket::readyRead, this, [this, sock]() { onReadyRead(sock); });
        connect(sock, &QTcpSocket::disconnected, this,
                [this, sock]()
                {
                    Conn *c = m_conns.take(sock);
                    delete c;
                    sock->deleteLater();
                });
    }
}

void ShareService::sendHtml(QTcpSocket *sock, int code, const QString &reason, const QString &html,
                            bool headOnly)
{
    const QByteArray body = html.toUtf8();
    QByteArray resp;
    resp += "HTTP/1.1 " + QByteArray::number(code) + " " + reason.toUtf8() + "\r\n";
    resp += "Content-Type: text/html; charset=utf-8\r\n";
    resp += "Content-Length: " + QByteArray::number(body.size()) + "\r\n";
    resp += "Cache-Control: no-store\r\n";
    resp += "X-Content-Type-Options: nosniff\r\n";
    resp += "Referrer-Policy: no-referrer\r\n";
    resp += "Content-Security-Policy: default-src 'none'; img-src 'self' data:; "
            "style-src 'unsafe-inline'\r\n";
    resp += "Connection: close\r\n\r\n";
    if (!headOnly)
        resp += body;
    sock->write(resp);
    sock->disconnectFromHost();
}

void ShareService::onReadyRead(QTcpSocket *sock)
{
    Conn *c = m_conns.value(sock, nullptr);
    if (!c)
        return;
    c->buf += sock->readAll();
    if (c->handled)
        return;
    if (c->buf.size() > 65536)
    {
        sendHtml(
            sock, 431, QString::fromLatin1(reasonPhrase(431)),
            messagePageHtml(QStringLiteral("请求过大"), QStringLiteral("请直接打开分享链接。")),
            false);
        c->handled = true;
        return;
    }
    const int headEnd = c->buf.indexOf("\r\n\r\n");
    if (headEnd < 0)
        return;
    const QByteArray head = c->buf.left(headEnd);
    QList<QByteArray> lines = head.split('\n');
    if (lines.isEmpty())
    {
        sock->disconnectFromHost();
        return;
    }
    const QList<QByteArray> reqLine = lines.takeFirst().trimmed().split(' ');
    if (reqLine.size() < 2)
    {
        sendHtml(
            sock, 400, QString::fromLatin1(reasonPhrase(400)),
            messagePageHtml(QStringLiteral("请求无效"), QStringLiteral("请直接打开分享链接。")),
            false);
        c->handled = true;
        return;
    }
    QHash<QByteArray, QByteArray> headers;
    for (const QByteArray &raw : lines)
    {
        const QByteArray line = raw.trimmed();
        const int colon = line.indexOf(':');
        if (colon <= 0)
            continue;
        headers.insert(line.left(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
    }
    c->handled = true;
    handleRequest(sock, reqLine.at(0).toUpper(), reqLine.at(1), headers);
}

void ShareService::handleRequest(QTcpSocket *sock, const QByteArray &method,
                                 const QByteArray &target,
                                 const QHash<QByteArray, QByteArray> &headers)
{
    const bool headOnly = method == "HEAD";
    if (method != "GET" && method != "HEAD")
    {
        sendHtml(
            sock, 405, QString::fromLatin1(reasonPhrase(405)),
            messagePageHtml(QStringLiteral("不支持的请求"), QStringLiteral("请直接打开分享链接。")),
            false);
        return;
    }

    QString path = QString::fromUtf8(target);
    const int q = path.indexOf(QLatin1Char('?'));
    if (q >= 0)
        path = path.left(q);

    auto notFound = [&]()
    {
        sendHtml(sock, 404, QString::fromLatin1(reasonPhrase(404)),
                 messagePageHtml(QStringLiteral("链接不存在"),
                                 QStringLiteral("请检查链接是否复制完整。")),
                 headOnly);
    };
    auto expiredPage = [&](bool expired)
    {
        if (expired)
        {
            sendHtml(sock, 410, QString::fromLatin1(reasonPhrase(410)),
                     messagePageHtml(
                         QStringLiteral("链接已过期"),
                         QStringLiteral(
                             "这张图片的查看期限已结束。如仍需查看，请联系分享者重新生成链接。")),
                     headOnly);
        }
        else
        {
            sendHtml(sock, 410, QString::fromLatin1(reasonPhrase(410)),
                     messagePageHtml(QStringLiteral("链接已失效"),
                                     QStringLiteral("分享者已停止分享这张图片。")),
                     headOnly);
        }
    };

    if (path.startsWith(QLatin1String("/f/")))
    {
        handleFolderRequest(sock, method, path.mid(3), headOnly);
        return;
    }
    if (!path.startsWith(QLatin1String("/s/")))
    {
        handleDirectRequest(sock, method, path, headOnly);
        return;
    }
    QString rest = path.mid(3);
    bool wantsImage = false;
    if (rest.endsWith(QLatin1String("/raw")))
    {
        rest.chop(4);
        wantsImage = true;
    }
    if (!QRegularExpression(QStringLiteral("^[0-9a-f]{16,64}$")).match(rest).hasMatch())
    {
        notFound();
        return;
    }

    ShareRecord *r = record(rest);
    if (!r)
    {
        notFound();
        return;
    }
    const qint64 now = nowMs();
    if (r->revoked)
    {
        expiredPage(false);
        return;
    }
    if (now >= r->expiresAt)
    {
        expiredPage(true);
        return;
    }
    if (r->objectPath.isEmpty() || !QFileInfo::exists(r->objectPath))
    {
        expiredPage(false);
        return;
    }

    // 是否直接返回图片字节：/raw、<img> 加载（Sec-Fetch-Dest: image）、或 Accept 以 image/ 开头
    if (!wantsImage)
    {
        const QByteArray dest = headers.value("sec-fetch-dest").toLower();
        const QByteArray accept = headers.value("accept").trimmed().toLower();
        if (dest == "image" || accept.startsWith("image/"))
            wantsImage = true;
    }

    if (wantsImage)
    {
        QFile f(r->objectPath);
        if (!f.open(QIODevice::ReadOnly))
        {
            expiredPage(false);
            return;
        }
        const QByteArray data = f.readAll();
        f.close();
        QByteArray resp;
        appendImageHeaders(resp, r->mime.toUtf8(), data.size());
        if (!headOnly)
            resp += data;
        sock->write(resp);
        sock->disconnectFromHost();
        return;
    }

    const QString remain = remainingText(r->expiresAt - now);
    sendHtml(sock, 200, QStringLiteral("OK"), viewerPageHtml(r->id, remain), headOnly);
}

void ShareService::handleFolderRequest(QTcpSocket *sock, const QByteArray &method,
                                       const QString &rest, bool headOnly)
{
    Q_UNUSED(method)
    auto sendPage = [&](int code, const QString &title, const QString &msg)
    {
        sendHtml(sock, code, QString::fromLatin1(reasonPhrase(code)), messagePageHtml(title, msg),
                 headOnly);
    };
    const QString token = rest.section(QLatin1Char('/'), 0, 0);
    const FolderShare *fs = folderShare(token);
    if (!QRegularExpression(QStringLiteral("^[0-9a-f]{16,64}$")).match(token).hasMatch() || !fs)
    {
        sendPage(404, QStringLiteral("链接不存在"), QStringLiteral("请检查链接是否复制完整。"));
        return;
    }
    const qint64 now = nowMs();
    if (fs->revoked)
    {
        sendPage(410, QStringLiteral("链接已失效"), QStringLiteral("分享者已停止分享这个文件夹。"));
        return;
    }
    if (now >= fs->expiresAt)
    {
        sendPage(
            410, QStringLiteral("链接已过期"),
            QStringLiteral("这个文件夹的查看期限已结束。如仍需查看，请联系分享者重新生成链接。"));
        return;
    }
    const QString rootCanon = QDir(fs->rootPath).canonicalPath();
    if (rootCanon.isEmpty())
    {
        sendPage(410, QStringLiteral("链接已失效"),
                 QStringLiteral("分享的文件夹已不存在或被移动。"));
        return;
    }

    const QString tail = rest.mid(token.size());
    if (tail.isEmpty() || tail == QLatin1String("/"))
    {
        sendHtml(sock, 200, QStringLiteral("OK"),
                 folderIndexPageHtml(fs, remainingText(fs->expiresAt - now)), headOnly);
        return;
    }

    QString relEnc;
    if (tail.startsWith(QLatin1String("/raw/")))
        relEnc = tail.mid(5);
    else if (tail.startsWith(QLatin1String("/view/")))
        relEnc = tail.mid(6);
    else
    {
        sendPage(404, QStringLiteral("链接不存在"), QStringLiteral("请检查链接是否复制完整。"));
        return;
    }
    const bool wantsRaw = tail.startsWith(QLatin1String("/raw/"));

    QString rel = QUrl::fromPercentEncoding(relEnc.toUtf8());
    rel.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (rel.startsWith(QLatin1Char('/')))
        rel.remove(0, 1);
    // 相对路径白名单精确匹配：既支持子目录，也彻底杜绝 '../' 任意文件读取
    if (rel.isEmpty() || rel.contains(QLatin1String("..")) || !fs->relPaths.contains(rel))
    {
        sendPage(404, QStringLiteral("图片不存在"),
                 QStringLiteral("这个文件夹里没有对应的图片，请检查相对路径。"));
        return;
    }
    const QFileInfo fi(QDir::cleanPath(rootCanon + QLatin1Char('/') + rel));
    const QString canon = fi.canonicalFilePath();
    if (!fi.exists() || !fi.isFile() || !canon.startsWith(rootCanon + QLatin1Char('/')))
    {
        sendPage(410, QStringLiteral("图片已失效"), QStringLiteral("这张图片已被移动或删除。"));
        return;
    }
    if (!wantsRaw)
    {
        sendHtml(
            sock, 200, QStringLiteral("OK"),
            folderViewerPageHtml(token, encodeRelPath(rel), remainingText(fs->expiresAt - now)),
            headOnly);
        return;
    }
    const qint64 maxBytes = qint64(loadSettings().maxSizeMb) * 1024 * 1024;
    if (fi.size() > maxBytes)
    {
        sendPage(413, QStringLiteral("图片过大"),
                 QStringLiteral("这张图片超过分享服务允许的大小上限。"));
        return;
    }
    QFile f(fi.absoluteFilePath());
    if (!f.open(QIODevice::ReadOnly))
    {
        sendPage(410, QStringLiteral("图片已失效"), QStringLiteral("无法读取这张图片。"));
        return;
    }
    const QByteArray data = f.readAll();
    f.close();
    const QString mime = sniffMime(data);
    if (mime.isEmpty())
    {
        sendPage(404, QStringLiteral("不是图片"), QStringLiteral("这个文件不是支持的图片格式。"));
        return;
    }
    QByteArray resp;
    appendImageHeaders(resp, mime.toUtf8(), data.size());
    if (!headOnly)
        resp += data;
    sock->write(resp);
    sock->disconnectFromHost();
}

void ShareService::handleDirectRequest(QTcpSocket *sock, const QByteArray &method,
                                       const QString &path, bool headOnly)
{
    Q_UNUSED(method)
    auto sendPage = [&](int code, const QString &title, const QString &msg)
    {
        sendHtml(sock, code, QString::fromLatin1(reasonPhrase(code)), messagePageHtml(title, msg),
                 headOnly);
    };
    const qint64 now = nowMs();
    // 无令牌直链只认「当前这一份」文件夹分享：目录页绝不混入之前分享过的其他文件夹，
    // 撤销或到期后立即 404，也不会回退到更早的分享
    const FolderShare *fs = m_folderById.value(m_directToken, nullptr);
    if (!fs || !isActiveFolder(fs, now) || QDir(fs->rootPath).canonicalPath().isEmpty())
    {
        sendPage(404, QStringLiteral("链接不存在"),
                 QStringLiteral(
                     "当前没有有效的图片直链分享，请先在 ImgLooking 的「图片 URL」面板生成链接。"));
        return;
    }

    if (path == QLatin1String("/") || path.isEmpty())
    {
        QStringList all = fs->relPaths;
        all.sort();
        sendHtml(sock, 200, QStringLiteral("OK"),
                 directIndexPageHtml(all, remainingText(fs->expiresAt - now)), headOnly);
        return;
    }

    QString rel = QUrl::fromPercentEncoding(path.toUtf8());
    rel.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (rel.startsWith(QLatin1Char('/')))
        rel.remove(0, 1);
    if (rel.isEmpty() || rel.contains(QLatin1String("..")) || QDir::isAbsolutePath(rel))
    {
        sendPage(404, QStringLiteral("图片不存在"),
                 QStringLiteral("这个文件夹里没有对应的图片，请检查相对路径。"));
        return;
    }
    const Settings st = loadSettings();
    const qint64 maxBytes = qint64(st.maxSizeMb) * 1024 * 1024;
    if (!fs->relPaths.contains(rel))
    {
        sendPage(404, QStringLiteral("图片不存在"),
                 QStringLiteral("这个文件夹里没有对应的图片，请检查相对路径。"));
        return;
    }
    const QString rootCanon = QDir(fs->rootPath).canonicalPath();
    const QFileInfo fi(QDir::cleanPath(rootCanon + QLatin1Char('/') + rel));
    const QString canon = fi.canonicalFilePath();
    if (!fi.exists() || !fi.isFile() || !canon.startsWith(rootCanon + QLatin1Char('/')))
    {
        sendPage(410, QStringLiteral("图片已失效"), QStringLiteral("这张图片已被移动或删除。"));
        return;
    }
    if (fi.size() > maxBytes)
    {
        sendPage(413, QStringLiteral("图片过大"),
                 QStringLiteral("这张图片超过分享服务允许的大小上限。"));
        return;
    }
    QFile f(fi.absoluteFilePath());
    if (!f.open(QIODevice::ReadOnly))
    {
        sendPage(410, QStringLiteral("图片已失效"), QStringLiteral("无法读取这张图片。"));
        return;
    }
    const QByteArray data = f.readAll();
    f.close();
    const QString mime = sniffMime(data);
    if (mime.isEmpty())
    {
        sendPage(404, QStringLiteral("不是图片"), QStringLiteral("这个文件不是支持的图片格式。"));
        return;
    }
    QByteArray resp;
    appendImageHeaders(resp, mime.toUtf8(), data.size());
    if (!headOnly)
        resp += data;
    sock->write(resp);
    sock->disconnectFromHost();
}

} // namespace urlshare
