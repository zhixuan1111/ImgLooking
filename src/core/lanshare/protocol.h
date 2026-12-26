#pragma once

#include <QJsonObject>
#include <QString>
#include <QVector>

class QByteArray;
class QTcpSocket;

namespace lanshare
{

// ---------------------------------------------------------------------------
// 帧格式：[4 字节大端长度][JSON UTF-8]。
// 只用于握手/控制帧；文件体是裸字节流（长度由 file 帧声明），不逐块套 JSON，
// 否则大文件吞吐会掉一半以上。
// ---------------------------------------------------------------------------

QByteArray encodeFrame(const QJsonObject &obj);

// 从缓冲开头解析一帧。成功返回 true、*out 填充、并把已消费字节从 buf 头部移除；
// 数据不够时返回 false 且 buf 原样保留，等下一次数据到了再试；长度非法（超上限）时
// 返回 true 且 *out 为空对象，调用方应视为协议错误断开连接。
bool decodeFrame(QByteArray &buf, QJsonObject *out);

// 单帧长度上限：hello 最多 200 个文件条目，4MB 绰绰有余，同时挡住恶意巨帧
constexpr int kMaxFrame = 4 * 1024 * 1024;
constexpr int kMaxFiles = 200;
constexpr qint64 kMaxFileSize = qint64(2) * 1024 * 1024 * 1024; // 单文件 2 GB

// 文件名清洗：只取文件名（丢弃路径）、剔除非法字符与控制字符、
// 去 Windows 保留名、截断到 120 字符（保留扩展名）
QString sanitizeFileName(const QString &raw);

// 同名冲突：a.jpg → a (1).jpg，绝不覆盖已有文件
QString conflictFreePath(const QString &dir, const QString &name);

struct IncomingFile
{
    QString name;
    qint64 size = 0;
};

// 容错解析 hello 帧里的 files 数组；任一条目缺 name/size、size 非法或条目数超限
// 都返回 false（调用方应整批拒绝）
bool parseFileList(const QJsonObject &hello, QVector<IncomingFile> *out);

// 局域网传输套接字调优：关闭 Nagle（避免小控制帧 40ms 延迟确认），
// 扩大收发缓冲以适配 Wi-Fi 高延迟带宽积；在建连后立刻调用。
void tuneTcpSocket(QTcpSocket *sock);

} // namespace lanshare
