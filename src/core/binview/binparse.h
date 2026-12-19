#pragma once

#include <QByteArray>
#include <QFile>
#include <QString>
#include <QVector>

// 格式感知的二进制查看核心层：字段树 + 诊断，纯逻辑无 UI。
// 每种格式一个 parser（parser_*.cpp），经 formats()/parse() 的注册表接入，
// 以后加格式 = 加一个 parser 文件 + 在 parsers.h 声明 + 注册一行。
namespace binview
{

// 高亮级别：A=结构字段（头/块头/长度/类型），B=载荷（像素/压缩块/码流），C=异常
enum class Class
{
    Struct = 0,
    Payload = 1,
    Anomaly = 2
};

// 字段树的节点。offset/size 是字节区间（供 UI 双向联动），value 是解析值文本。
struct Field
{
    QString name;
    qint64 offset = 0;
    qint64 size = 0;
    QString value;
    Class cls = Class::Struct;
    QVector<Field> children;
};

// 一条诊断：偏移 + 期望 + 实际 + 可能原因
struct Diagnostic
{
    qint64 offset = -1;
    qint64 size = 0;
    QString expect;
    QString actual;
    QString reason;
    bool fatal = false; // 致命（解析在此提前终止）
};

// 裸流（NV12 / YUV420P）解析参数；stride<=0 时按 width 处理
struct Params
{
    int width = 0;
    int height = 0;
    int frames = 0; // <=0 表示按文件大小尽量取整
    int stride = 0;
};

struct Result
{
    bool ok = false;
    QString formatId;   // png / jpeg / bmp / h264 / h265 / nv12 / yuv420p
    QString formatName; // 显示名
    bool confirmed = false;
    QString confidence; // 展示文本：「确认」/「猜测 · 中」/「按用户参数」
    QString note;       // 识别说明 / 失败原因与建议
    Field root;         // 虚根，children 是顶层字段
    QVector<Diagnostic> diagnostics;
};

struct FormatInfo
{
    QString id;
    QString name;
    bool needParams; // 需要用户给宽高帧参数（裸流）
};

QVector<FormatInfo> formats();

// 有界按需读取：打开文件后按偏移量小段读，绝不整读大文件
class Reader
{
public:
    explicit Reader(const QString &path);
    ~Reader();
    bool open();
    void close();
    qint64 size() const
    {
        return m_size;
    }
    QString path() const
    {
        return m_path;
    }
    // 读取 [offset, offset+len)；越界部分截断；文件打不开/读失败返回空
    QByteArray read(qint64 offset, qint64 len);

private:
    QString m_path;
    QFile m_file;
    qint64 m_size = 0;
};

// 格式识别：魔数优先，其次扩展名 + 内容佐证。
// out 置 true = 确认（魔数/扩展名+内容一致），false = 猜测（仅内容特征）。
// 返回 "unknown" 时 note 给出原因与建议。
QString detect(const QString &suffix, qint64 fileSize, const QByteArray &head, bool *confirmed,
               QString *note);

// 解析入口。formatId 来自 detect()/用户手动指定；裸流需要 params。
Result parse(const QString &path, const QString &formatId, const Params &params);

// PNG CRC-32（增量式，供 parser 与测试共用）
quint32 crc32Update(quint32 crc, const uchar *data, qint64 len);

// 把字节显示为 "89 50 4E 47 …" 预览（最多 maxBytes 个字节）
QString hexPreview(const QByteArray &data, int maxBytes = 8);

} // namespace binview
