#pragma once

#include <QAtomicInteger>
#include <QImage>
#include <QObject>

#include "core/imaging.h"

class QThread;

// 后台解码工作对象（跑在独立线程）
class LoadWorker : public QObject
{
    Q_OBJECT

public:
    void setLatest(quint64 id)
    {
        m_latest.storeRelease(id);
    }

public slots:
    void load(quint64 id, const QString &path, const YuvSpec &spec, bool hasSpec);

signals:
    void finished(quint64 id, const QString &path, const LoadedImage &loaded);

private:
    QAtomicInteger<quint64> m_latest{0};
};

// 全局加载器：同一时刻只有最后一次请求有效，过期的结果直接丢弃。
class ImageLoader : public QObject
{
    Q_OBJECT

public:
    static ImageLoader *instance();

    quint64 request(const QString &path, const YuvSpec &spec, bool hasSpec);

signals:
    void finished(quint64 id, const QString &path, const LoadedImage &loaded);

private:
    ImageLoader();

    QThread *m_thread = nullptr;
    LoadWorker *m_worker = nullptr;
    quint64 m_seq = 0;
};
