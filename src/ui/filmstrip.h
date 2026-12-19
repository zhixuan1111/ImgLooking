#pragma once

#include <QHash>
#include <QListWidget>
#include <QSet>
#include <QStringList>
#include <QTimer>

#include "core/imaging.h"

class QThread;

// 缩略图解码工作对象：跑在独立线程里。
// 大图解码一次要几十毫秒，放在 UI 线程里翻页会一格一格地卡。
class ThumbLoader : public QObject
{
    Q_OBJECT

public:
    void setGeneration(int gen)
    {
        m_gen.storeRelease(gen);
    }

public slots:
    void load(int gen, const QString &path, int size, const YuvSpec &spec, bool hasSpec);

signals:
    void ready(int gen, const QString &path, const QImage &image);

private:
    QAtomicInt m_gen{0};
};

// 底部缩略图胶片条：只解码可见项，解码在后台线程
class FilmStrip : public QListWidget
{
    Q_OBJECT

public:
    explicit FilmStrip(QWidget *parent = nullptr);
    ~FilmStrip() override;

    void restyle();
    void setFiles(const QStringList &files, const QString &current);
    // path → 显示名（粘贴出来的临时文件用「Mermaid flowchart」代替 paste-3f2a….mmd）
    void setDisplayNames(const QHash<QString, QString> &names);
    void setCurrentPath(const QString &path);
    void setYuvSpec(const YuvSpec &spec, bool valid);
    // 主图已经解码好了，直接把缩略图填给对应项，省一次重复解码
    void provideThumb(const QString &path, const QImage &image);
    int currentIndex() const;

signals:
    void fileActivated(const QString &path);
    // 右键缩略图：globalPos 用于弹出菜单，path 为被右键的项（空串=空白处）
    void itemContextMenuRequested(const QPoint &globalPos, const QString &path);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;

private slots:
    void loadVisibleThumbs();
    void onThumbReady(int gen, const QString &path, const QImage &image);

private:
    void scheduleThumbs();
    void ensureLoader();
    void bumpGeneration();
    void applyThumb(int index, const QImage &image);
    // 缩略图基准尺寸随胶片条高度联动（拖拽调节高度时缩略图跟着变大变小）
    QSize thumbSize() const
    {
        return m_thumb;
    }
    void applyMetrics();

    QStringList m_files;
    QHash<QString, QString> m_names; // 自定义显示名（空表则用文件名）
    QSize m_thumb{104, 78};          // 当前缩略图尺寸（高度联动）
    QSet<int> m_loaded;              // 已有缩略图的项
    QSet<int> m_requested;           // 已排队等待解码的项
    QTimer m_timer;
    YuvSpec m_spec;
    bool m_hasSpec = false;
    bool m_syncing = false;

    QThread *m_thread = nullptr;
    ThumbLoader *m_loader = nullptr;
    int m_gen = 0;
};
