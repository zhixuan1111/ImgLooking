#include "imageloader.h"

#include <QImageReader>
#include <QThread>

// ---------------------------------------------------------------------------
// LoadWorker
// ---------------------------------------------------------------------------

void LoadWorker::load(quint64 id, const QString &path, const YuvSpec &spec, bool hasSpec)
{
    if (id != m_latest.loadAcquire())
        return;
    emit finished(id, path, loadImage(path, hasSpec ? &spec : nullptr, true));
}

// ---------------------------------------------------------------------------
// ImageLoader
// ---------------------------------------------------------------------------

ImageLoader *ImageLoader::instance()
{
    // 故意不析构：线程随进程退出回收，避免静态析构顺序问题
    static ImageLoader *inst = new ImageLoader;
    return inst;
}

ImageLoader::ImageLoader()
{
    qRegisterMetaType<LoadedImage>("LoadedImage");

    m_thread = new QThread;
    m_thread->setObjectName(QStringLiteral("imageloader"));
    m_worker = new LoadWorker;
    m_worker->moveToThread(m_thread);
    connect(m_worker, &LoadWorker::finished, this, &ImageLoader::finished);
    m_thread->start();
}

quint64 ImageLoader::request(const QString &path, const YuvSpec &spec, bool hasSpec)
{
    const quint64 id = ++m_seq;
    LoadWorker *worker = m_worker;
    // 先投递「最新请求号」，再投递任务：队列保序，旧任务到时会自行放弃
    QMetaObject::invokeMethod(worker, [worker, id]() { worker->setLatest(id); },
                              Qt::QueuedConnection);
    QMetaObject::invokeMethod(worker,
                              [worker, id, path, spec, hasSpec]() {
                                  worker->load(id, path, spec, hasSpec);
                              },
                              Qt::QueuedConnection);
    return id;
}
