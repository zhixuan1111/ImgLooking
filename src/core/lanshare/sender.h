#pragma once

#include <QObject>
#include <QVector>

#include <memory>

class QFile;
class QTimer;
class QTcpSocket;

namespace lanshare
{

// ---------------------------------------------------------------------------
// 发送端：连上接收端后 hello → 逐文件 [file 头帧 + 裸字节] → 等 ack → done。
// 进度按「累计已发字节 / 总字节」发信号；2 MB 分块，等 bytesWritten 续发，
// 并节流 UI 进度信号避免每个 TCP 分段都触发重绘。
// ---------------------------------------------------------------------------
class LanSender : public QObject
{
    Q_OBJECT

public:
    explicit LanSender(QObject *parent = nullptr);
    ~LanSender() override;

    // 发送一批本地文件；结果通过 rejected/progress/fileStarted/finished 通知。
    // 一个 LanSender 同一时间只跑一个任务。
    void sendTo(const QString &host, int port, const QStringList &paths);
    void cancel();

signals:
    void rejected(const QString &reason); // user/tooLarge/badType/busy/badRequest
    void progress(qint64 sent, qint64 total);
    void fileStarted(int index, int count, const QString &name);
    // error 为空 = 成功；失败时 sentCount 是中断前已确认的文件数
    void finished(int sentCount, const QString &error);

private:
    enum St
    {
        Idle,
        Connecting,
        WaitAccept,
        WriteBody,
        WaitAck,
        WaitBye
    };
    void fail(const QString &error, bool silent = false);
    void writeNextChunk();
    void nextFile();
    void watchdog(int ms);

    QTcpSocket *m_sock = nullptr;
    QTimer *m_watch = nullptr;
    QByteArray m_buf;
    std::unique_ptr<QFile> m_file;
    St m_st = Idle;
    struct Job
    {
        QString path; // 本地路径
        QString name; // 发给对方的原始文件名
        qint64 size = 0;
    };
    QVector<Job> m_jobs;
    qint64 m_total = 0;
    qint64 m_sent = 0; // 累计已发（含文件体，不含控制帧）
    int m_index = -1;
    qint64 m_fileRemaining = 0;
    int m_confirmed = 0;  // 已收到 ack 的文件数
    QString m_errorStage; // 超时提示用
    qint64 m_lastProgressMs = 0;
    qint64 m_lastProgressBytes = 0;
    qint64 m_lastWatchMs = 0;
};

} // namespace lanshare
