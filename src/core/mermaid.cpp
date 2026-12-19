#include "mermaid.h"

#include "core/mermaid_native.h"

#include <QAtomicInt>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

namespace mermaid {
namespace {

// 排障用：IMGLOOKING_MERMAID_DEBUG=1 时把渲染细节写到临时目录的日志
// （GUI 程序没有控制台，stderr 看不到，所以落文件）
void debugLog(const QString &msg)
{
    if (!qEnvironmentVariableIsSet("IMGLOOKING_MERMAID_DEBUG"))
        return;
    const QString path = QDir::tempPath() + QStringLiteral("/imglooking-mermaid.log");
    QFile f(path);
    if (f.open(QIODevice::Append | QIODevice::Text)) {
        f.write(QDateTime::currentDateTime().toString(Qt::ISODate).toUtf8());
        f.write("  ");
        f.write(msg.toUtf8());
        f.write("\n");
    }
}

bool endsWithSuffix(const QString &path, const char *suffix)
{
    return path.endsWith(QLatin1Char('.') + QLatin1String(suffix), Qt::CaseInsensitive);
}

QAtomicInt &darkThemeFlag()
{
    static QAtomicInt flag(0);
    return flag;
}

bool darkThemeOn()
{
    return darkThemeFlag().loadAcquire() != 0;
}

QString cacheDir()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (base.isEmpty())
        base = QDir::tempPath() + QStringLiteral("/ImgLooking");
    const QString dir = base + QStringLiteral("/mermaid");
    QDir().mkpath(dir);
    return dir;
}

// 缓存键：内容 + 后端标识 + 深色主题状态。源文件一改或主题切换自然失效
QString cacheKeyFor(const QString &src)
{
    QFile f(src);
    QCryptographicHash hash(QCryptographicHash::Sha1);
    if (f.open(QIODevice::ReadOnly))
        hash.addData(&f);
    hash.addData(QByteArrayLiteral("merman-dll"));
    hash.addData(QByteArray(1, darkThemeOn() ? '1' : '0'));
    return QString::fromLatin1(hash.result().toHex());
}

QString cacheFilePath(const QString &src, const QString &suffix)
{
    return cacheDir() + QLatin1Char('/') + cacheKeyFor(src) + QLatin1Char('.') + suffix;
}

bool cacheFresh(const QString &cacheFile, const QString &src)
{
    return QFileInfo::exists(cacheFile)
            && QFileInfo(cacheFile).lastModified() >= QFileInfo(src).lastModified();
}

// 用内置 merman 渲染并写入缓存
bool renderToCache(const QString &src, const QString &suffix, QString *outPath,
                   QString *error)
{
    QFile in(src);
    if (!in.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("无法读取 Mermaid 源文件");
        return false;
    }
    const QByteArray source = in.readAll();
    in.close();

    // 原生层有自己的深色标记（渲染线程直连），每次渲染前同步一次
    native::setDarkTheme(darkThemeOn());

    QElapsedTimer timer;
    timer.start();
    QByteArray bytes;
    QString detail;
    const bool ok = suffix == QLatin1String("png")
            ? native::renderPng(source, 2, &bytes, &detail)
            : native::renderSvg(source, &bytes, &detail);
    if (!ok || bytes.isEmpty()) {
        debugLog(QStringLiteral("merman %1 FAILED: %2").arg(suffix, detail));
        if (error) {
            *error = detail.isEmpty()
                    ? QStringLiteral("内置 Mermaid 渲染库未能生成图形")
                    : detail;
        }
        return false;
    }

    const QString out = cacheFilePath(src, suffix);
    QSaveFile file(out);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()
        || !file.commit()) {
        if (error)
            *error = QStringLiteral("写入渲染缓存失败：%1").arg(out);
        return false;
    }
    debugLog(QStringLiteral("merman %1 in %2 ms (%3 bytes)")
                     .arg(suffix)
                     .arg(timer.elapsed())
                     .arg(bytes.size()));
    if (outPath)
        *outPath = out;
    return true;
}

} // namespace

bool isMermaidPath(const QString &path)
{
    return endsWithSuffix(path, "mmd") || endsWithSuffix(path, "mermaid");
}

void setDarkTheme(bool dark)
{
    // IMGLOOKING_MERMAID_DARK=1 强制按深色渲染（测试/排障用）
    if (qEnvironmentVariableIsSet("IMGLOOKING_MERMAID_DARK"))
        dark = qEnvironmentVariableIntValue("IMGLOOKING_MERMAID_DARK") != 0;
    darkThemeFlag().storeRelease(dark ? 1 : 0);
    native::setDarkTheme(dark);
}

bool canRender()
{
    return native::available();
}

bool renderForDisplay(const QString &src, QString *pngPath, QString *error)
{
    const QString png = cacheFilePath(src, QStringLiteral("png"));
    if (cacheFresh(png, src)) {
        debugLog(QStringLiteral("cache hit png: %1").arg(png));
        if (pngPath)
            *pngPath = png;
        return true;
    }
    return renderToCache(src, QStringLiteral("png"), pngPath, error);
}

bool renderVector(const QString &src, QString *svgPath, QString *error)
{
    const QString svg = cacheFilePath(src, QStringLiteral("svg"));
    if (cacheFresh(svg, src)) {
        if (svgPath)
            *svgPath = svg;
        return true;
    }
    return renderToCache(src, QStringLiteral("svg"), svgPath, error);
}

void shutdown()
{
    native::shutdown();
}

} // namespace mermaid
