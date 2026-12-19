#include "filmstrip.h"

#include "icons.h"
#include "theme.h"

#include <QFileInfo>
#include <QPainter>
#include <QScrollBar>
#include <QThread>

namespace {

QPixmap placeholder(const QSize &size)
{
    QPixmap pm(size);
    pm.fill(QColor(0x26, 0x29, 0x2c));
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(0x3a, 0x3e, 0x43), 2));
    const qreal s = size.height();
    p.drawLine(QPointF(s * 0.3, s * 0.66), QPointF(s * 0.45, s * 0.48));
    p.drawLine(QPointF(s * 0.45, s * 0.48), QPointF(s * 0.58, s * 0.62));
    p.drawLine(QPointF(s * 0.58, s * 0.62), QPointF(s * 0.72, s * 0.44));
    p.drawEllipse(QPointF(s * 0.66, s * 0.32), s * 0.06, s * 0.06);
    p.end();
    return pm;
}

QPixmap fitInto(const QPixmap &src, const QSize &box)
{
    if (src.isNull())
        return src;
    return src.scaled(box, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

} // namespace

// ---------------------------------------------------------------------------
// ThumbLoader
// ---------------------------------------------------------------------------

void ThumbLoader::load(int gen, const QString &path, int size, const YuvSpec &spec, bool hasSpec)
{
    if (gen != m_gen.loadAcquire())
        return; // 已经切目录/换参数了，这一张不用解了
    const QImage thumb = readThumbnail(path, size, hasSpec ? &spec : nullptr);
    emit ready(gen, path, thumb);
}

// ---------------------------------------------------------------------------
// FilmStrip
// ---------------------------------------------------------------------------

FilmStrip::FilmStrip(QWidget *parent)
    : QListWidget(parent)
{
    setViewMode(QListView::IconMode);
    setFlow(QListView::LeftToRight);
    setWrapping(false);
    setResizeMode(QListView::Adjust);
    setMovement(QListView::Static);
    setIconSize(thumbSize());
    setGridSize(QSize(thumbSize().width() + 12, thumbSize().height() + 26));
    setSpacing(2);
    setUniformItemSizes(true);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setSelectionMode(QAbstractItemView::SingleSelection);
    restyle();
    connect(theme::notifier(), &theme::Notifier::changed, this, &FilmStrip::restyle);

    m_timer.setSingleShot(true);
    m_timer.setInterval(16);
    connect(&m_timer, &QTimer::timeout, this, &FilmStrip::loadVisibleThumbs);

    connect(this, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (!item || m_syncing)
            return;
        emit fileActivated(item->data(Qt::UserRole).toString());
    });
    connect(horizontalScrollBar(), &QScrollBar::valueChanged, this, [this]() { scheduleThumbs(); });

    // 右键菜单：先临时选中被右键的那项（资源管理器惯例），再把路径交出去。
    // 菜单内容与该路径是否为粘贴临时文件有关，组装在 MainWindow
    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QListWidget::customContextMenuRequested, this,
            [this](const QPoint &pos) {
                QListWidgetItem *item = itemAt(pos);
                if (!item)
                    return;
                setCurrentItem(item);
                emit itemContextMenuRequested(mapToGlobal(pos),
                                              item->data(Qt::UserRole).toString());
            });
}

void FilmStrip::restyle()
{
    setStyleSheet(QStringLiteral(
                      "QListWidget { background:%1; border:none; border-top:1px solid %2; }"
                      "QListWidget::item { color:%3; border-radius:8px; }"
                      "QListWidget::item:selected { background:%4; color:%5; }")
                      .arg(theme::bg().name(), theme::border().name(), theme::textDim().name(),
                           theme::selection().name(), theme::selectionText().name()));
    viewport()->update();
}

FilmStrip::~FilmStrip()
{
    if (m_thread) {
        m_thread->quit();
        m_thread->wait(2000);
    }
}

void FilmStrip::ensureLoader()
{
    if (m_loader)
        return;
    m_thread = new QThread;
    m_thread->setObjectName(QStringLiteral("thumbs"));
    m_loader = new ThumbLoader;
    m_loader->moveToThread(m_thread);
    connect(m_loader, &ThumbLoader::ready, this, &FilmStrip::onThumbReady, Qt::QueuedConnection);
    m_thread->start();
}

void FilmStrip::bumpGeneration()
{
    ++m_gen;
    ensureLoader();
    // 先把「新代号」投递到工作线程，再投递解码任务，保证旧任务被丢弃
    ThumbLoader *loader = m_loader;
    const int gen = m_gen;
    QMetaObject::invokeMethod(loader, [loader, gen]() { loader->setGeneration(gen); },
                              Qt::QueuedConnection);
}

void FilmStrip::setYuvSpec(const YuvSpec &spec, bool valid)
{
    m_spec = spec;
    m_hasSpec = valid;
    m_loaded.clear();
    m_requested.clear();
    for (int i = 0; i < count(); ++i)
        item(i)->setIcon(QIcon(placeholder(thumbSize())));
    bumpGeneration();
    scheduleThumbs();
}

void FilmStrip::setFiles(const QStringList &files, const QString &current)
{
    m_files = files;
    m_loaded.clear();
    m_requested.clear();
    m_syncing = true;
    clear();
    const QPixmap ph = placeholder(thumbSize());
    for (const QString &path : files) {
        // 粘贴出来的临时文件名是哈希，肉眼没法认；有自定义名就用它
        const QString name = m_names.value(path, QFileInfo(path).fileName());
        auto *item = new QListWidgetItem(QIcon(ph), name);
        item->setData(Qt::UserRole, path);
        item->setToolTip(path);
        item->setTextAlignment(Qt::AlignHCenter | Qt::AlignBottom);
        item->setSizeHint(QSize(thumbSize().width() + 12, thumbSize().height() + 26));
        addItem(item);
    }
    m_syncing = false;
    setCurrentPath(current);
    bumpGeneration();
    scheduleThumbs();
}

int FilmStrip::currentIndex() const
{
    return QListWidget::currentRow();
}

void FilmStrip::setDisplayNames(const QHash<QString, QString> &names)
{
    m_names = names;
}

void FilmStrip::setCurrentPath(const QString &path)
{
    for (int i = 0; i < count(); ++i) {
        if (item(i)->data(Qt::UserRole).toString() == path) {
            m_syncing = true;
            setCurrentRow(i);
            scrollToItem(item(i), QAbstractItemView::PositionAtCenter);
            m_syncing = false;
            scheduleThumbs();
            return;
        }
    }
}

void FilmStrip::applyThumb(int index, const QImage &image)
{
    if (index < 0 || index >= count())
        return;
    if (image.isNull())
        item(index)->setIcon(QIcon(placeholder(thumbSize())));
    else
        item(index)->setIcon(QIcon(fitInto(QPixmap::fromImage(image), thumbSize())));
    m_loaded.insert(index);
}

void FilmStrip::provideThumb(const QString &path, const QImage &image)
{
    const int index = m_files.indexOf(path);
    if (index < 0 || m_loaded.contains(index))
        return;
    applyThumb(index, image);
    m_requested.remove(index);
}

void FilmStrip::scheduleThumbs()
{
    if (!m_timer.isActive())
        m_timer.start();
}

void FilmStrip::loadVisibleThumbs()
{
    if (m_files.isEmpty())
        return;
    ensureLoader();

    const QRect view = viewport()->rect().adjusted(-200, 0, 200, 0);
    const QSize box = thumbSize();
    const int size = qMax(box.width(), box.height());
    const YuvSpec spec = m_spec;
    const bool hasSpec = m_hasSpec;
    const int gen = m_gen;
    ThumbLoader *loader = m_loader;

    int dispatched = 0;
    for (int i = 0; i < count() && dispatched < 12; ++i) {
        if (m_loaded.contains(i) || m_requested.contains(i))
            continue;
        if (!visualItemRect(item(i)).intersects(view))
            continue;
        m_requested.insert(i);
        const QString path = item(i)->data(Qt::UserRole).toString();
        QMetaObject::invokeMethod(loader,
                                  [loader, gen, path, size, spec, hasSpec]() {
                                      loader->load(gen, path, size, spec, hasSpec);
                                  },
                                  Qt::QueuedConnection);
        ++dispatched;
    }
}

void FilmStrip::onThumbReady(int gen, const QString &path, const QImage &image)
{
    if (gen != m_gen)
        return; // 过期结果
    const int index = m_files.indexOf(path);
    if (index < 0) {
        // 路径可能已被新的列表替换，按当前项再找一次
        for (int i = 0; i < count(); ++i) {
            if (item(i)->data(Qt::UserRole).toString() == path) {
                applyThumb(i, image);
                m_requested.remove(i);
                break;
            }
        }
        scheduleThumbs();
        return;
    }
    applyThumb(index, image);
    m_requested.remove(index);
    scheduleThumbs();
}

// 缩略图尺寸与胶片条高度联动：默认 112 高 → 104×78，拖大拖小都跟着缩放。
// 尺寸变化后旧缩略图形状不对，按新尺寸重新解码（readThumbnail 的缓存按
// 路径+尺寸作键，拖回旧高度时秒回，不重复解码）
void FilmStrip::applyMetrics()
{
    const int h = qBound(44, height() - 34, 300);
    const QSize ts(qBound(56, h * 4 / 3, 400), h);
    if (ts == m_thumb)
        return;
    m_thumb = ts;
    setIconSize(ts);
    setGridSize(QSize(ts.width() + 12, ts.height() + 26));
    for (int i = 0; i < count(); ++i)
        item(i)->setSizeHint(QSize(ts.width() + 12, ts.height() + 26));
    m_loaded.clear();
    m_requested.clear();
    bumpGeneration();
    scheduleThumbs();
}

void FilmStrip::resizeEvent(QResizeEvent *event)
{
    QListWidget::resizeEvent(event);
    applyMetrics();
    scheduleThumbs();
}

void FilmStrip::showEvent(QShowEvent *event)
{
    QListWidget::showEvent(event);
    scheduleThumbs();
}
