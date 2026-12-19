#pragma once

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QString>

class QNetworkAccessManager;
class QNetworkReply;

// 单次远程图片下载：带进度、取消、100 MB 上限、重定向跟随与错误归一。
// 一个实例只负责一次加载；失败/成功/取消都会发一次信号（之后不再发）。
class RemoteLoader : public QObject
{
    Q_OBJECT

public:
    explicit RemoteLoader(QObject *parent = nullptr);
    ~RemoteLoader() override;

    void start(const QString &url);

public slots:
    void cancel();

signals:
    void progress(qint64 received, qint64 total);
    // 下载并校验通过（确为图片字节）
    void finished(const QByteArray &bytes, const QString &mime,
                  const QString &finalUrl, const QString &suggestedName);
    // category: cancel / toolarge / notimage / http / dns / timeout / tls / network
    void failed(const QString &message, const QString &category, int httpStatus);

private:
    void onFinished();

    QNetworkAccessManager *m_nam = nullptr;
    QPointer<QNetworkReply> m_reply;
    bool m_done = false;
    bool m_cancelled = false;
    bool m_oversize = false;
    QString m_url;
};
