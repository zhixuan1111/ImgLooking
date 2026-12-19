#include "clipboard.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStringList>

namespace clipboard
{
namespace
{

// 关键词 → 是否要求后面紧跟分隔符。graph/flowchart 后面会带方向（graph TD），
// 其他类型后面允许行尾、空白或冒号（gitGraph:）
struct Signature
{
    const char *keyword;
};

const Signature kSignatures[] = {
    {"graph"},
    {"flowchart"},
    {"sequenceDiagram"},
    {"classDiagram"},
    {"classDiagram-v2"},
    {"stateDiagram"},
    {"stateDiagram-v2"},
    {"erDiagram"},
    {"journey"},
    {"gantt"},
    {"pie"},
    {"quadrantChart"},
    {"requirementDiagram"},
    {"gitGraph"},
    {"C4Context"},
    {"C4Container"},
    {"C4Component"},
    {"C4Dynamic"},
    {"C4Deployment"},
    {"mindmap"},
    {"timeline"},
    {"zenuml"},
    {"sankey-beta"},
    {"xychart-beta"},
    {"block-beta"},
    {"packet-beta"},
    {"architecture-beta"},
    {"kanban"},
    {"radar-beta"},
};

// 关键词后面必须是行尾 / 空白 / 冒号，避免 "graphics" 之类被误判
bool keywordBoundary(const QString &line, int pos)
{
    if (pos >= line.size())
        return true;
    const QChar c = line.at(pos);
    return c.isSpace() || c == QLatin1Char(':');
}

bool looksLikeSvg(const QString &text)
{
    const QString t = text.trimmed();
    if (t.startsWith(QLatin1String("<svg"), Qt::CaseInsensitive))
        return true;
    // 带 XML 声明 / DOCTYPE / 注释头的 SVG：头部里有 <svg 就算
    if (t.startsWith(QLatin1String("<?xml"), Qt::CaseInsensitive) ||
        t.startsWith(QLatin1String("<!DOCTYPE"), Qt::CaseInsensitive) ||
        t.startsWith(QLatin1String("<!--")))
    {
        return t.left(4096).contains(QLatin1String("<svg"), Qt::CaseInsensitive);
    }
    return false;
}

} // namespace

QString stripFences(const QString &text)
{
    QString s = text;
    s.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    s = s.trimmed();
    if (!s.startsWith(QLatin1String("```")) && !s.startsWith(QLatin1String("~~~")))
        return s;

    // 去掉第一行（``` 或 ```mermaid）与结尾的 ```（如果复制时带上了）
    const int firstNl = s.indexOf(QLatin1Char('\n'));
    if (firstNl < 0)
        return QString();
    s = s.mid(firstNl + 1);
    if (s.endsWith(QLatin1String("```")) || s.endsWith(QLatin1String("~~~")))
        s.chop(3);
    return s.trimmed();
}

QString mermaidType(const QString &text)
{
    const QStringList lines = stripFences(text).split(QLatin1Char('\n'));
    bool inFrontMatter = false;
    bool frontMatterDone = false;
    for (const QString &rawLine : lines)
    {
        const QString line = rawLine.trimmed();
        if (line.isEmpty())
            continue;
        // YAML front matter（--- title: xxx ---）跳过
        if (!frontMatterDone && line == QLatin1String("---") && !inFrontMatter)
        {
            inFrontMatter = true;
            continue;
        }
        if (inFrontMatter)
        {
            if (line == QLatin1String("---"))
            {
                inFrontMatter = false;
                frontMatterDone = true;
            }
            continue;
        }
        // 注释与 init / theme 指令
        if (line.startsWith(QLatin1String("%%")))
            continue;
        for (const Signature &sig : kSignatures)
        {
            const QLatin1String kw(sig.keyword);
            if (line.startsWith(kw, Qt::CaseInsensitive) && keywordBoundary(line, kw.size()))
            {
                return QString::fromLatin1(sig.keyword);
            }
        }
        return QString(); // 第一个有效行不是图类型声明 → 不是 Mermaid
    }
    return QString();
}

Kind detect(const QString &text)
{
    const QString body = stripFences(text);
    if (body.isEmpty())
        return Kind::None;
    if (looksLikeSvg(body))
        return Kind::Svg;
    if (!mermaidType(body).isEmpty())
        return Kind::Mermaid;
    return Kind::None;
}

QString tempDir()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    if (base.isEmpty())
        base = QDir::tempPath();
    const QString dir = base + QStringLiteral("/ImgLooking/clipboard");
    QDir().mkpath(dir);
    return dir;
}

QString tempFileName(const QByteArray &data, const QString &suffix)
{
    const QByteArray hash = QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex();
    return QStringLiteral("paste-%1.%2").arg(QString::fromLatin1(hash.left(12)), suffix);
}

bool writeTemp(const QByteArray &data, const QString &fileName, QString *path, QString *error)
{
    const QString file = tempDir() + QLatin1Char('/') + fileName;

    QFile f(file);
    if (f.open(QIODevice::ReadOnly))
    {
        const bool same = f.readAll() == data;
        f.close();
        if (same)
        {
            if (path)
                *path = file;
            return true; // 内容没变：不刷新修改时间，让下游缓存继续命中
        }
    }
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        if (error)
            *error = f.errorString().isEmpty()
                         ? QStringLiteral("无法写入临时文件 %1").arg(QDir::toNativeSeparators(file))
                         : f.errorString();
        return false;
    }
    const bool ok = f.write(data) == data.size();
    f.close();
    if (!ok)
    {
        if (error)
            *error = QStringLiteral("写入临时文件失败");
        return false;
    }
    if (path)
        *path = file;
    return true;
}

bool isTempPath(const QString &path)
{
    if (path.isEmpty())
        return false;
    const QString dir = tempDir();
    return QFileInfo(path).absolutePath() == QDir(dir).absolutePath();
}

int cleanupTempFiles(int daysOld)
{
    const QDir dir(tempDir());
    if (!dir.exists())
        return 0;
    const QDateTime cutoff = QDateTime::currentDateTime().addDays(-daysOld);
    int removed = 0;
    const QFileInfoList entries = dir.entryInfoList(QDir::Files, QDir::Time);
    for (const QFileInfo &fi : entries)
    {
        if (fi.lastModified() < cutoff && QFile::remove(fi.absoluteFilePath()))
            ++removed;
    }
    return removed;
}

} // namespace clipboard
