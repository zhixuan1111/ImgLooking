#include "panels.h"

#include "theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileInfo>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QTabWidget>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cmath>

namespace
{

QString humanSize(qint64 bytes)
{
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    if (bytes < qint64(1024) * 1024 * 1024)
        return QStringLiteral("%1 MB").arg(bytes / 1024.0 / 1024.0, 0, 'f', 2);
    return QStringLiteral("%1 GB").arg(bytes / 1024.0 / 1024.0 / 1024.0, 0, 'f', 2);
}

QString matrixLabel(const QString &key)
{
    const QString k = key.toLower();
    if (k == QLatin1String("bt601"))
        return QStringLiteral("BT.601");
    if (k == QLatin1String("bt709"))
        return QStringLiteral("BT.709");
    if (k == QLatin1String("bt2020"))
        return QStringLiteral("BT.2020");
    return QStringLiteral("自动");
}

} // namespace

// ---------------------------------------------------------------------------
// 直方图绘制
// ---------------------------------------------------------------------------

class HistogramPlot : public QWidget
{
public:
    explicit HistogramPlot(QWidget *parent = nullptr) : QWidget(parent)
    {
        setMinimumHeight(120);
        setAutoFillBackground(false);
    }

    void setData(const QVector<int> &hist)
    {
        m_hist = hist;
        update();
    }
    void setMode(int mode)
    {
        m_mode = mode;
        update();
    }
    void setLog(bool on)
    {
        m_log = on;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), theme::plotBg());
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRectF area = rect().adjusted(6, 6, -6, -14);
        if (m_hist.size() < 1024 || area.width() < 10)
        {
            p.setPen(theme::textDim());
            p.drawText(rect(), Qt::AlignCenter, QStringLiteral("无直方图"));
            return;
        }

        // 网格
        p.setPen(QPen(theme::border(), 1, Qt::DotLine));
        for (int i = 1; i < 4; ++i)
        {
            const double y = area.top() + area.height() * i / 4.0;
            p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        }

        const int *chans[4] = {m_hist.constData(), m_hist.constData() + 256,
                               m_hist.constData() + 512, m_hist.constData() + 768};
        const QColor colors[4] = {QColor(0xff, 0x5c, 0x5c), QColor(0x4c, 0xd9, 0x64),
                                  QColor(0x5c, 0x9c, 0xff), theme::text()};

        QVector<int> active;
        if (m_mode == 0)
            active = {0, 1, 2};
        else
            active = {m_mode - 1};

        int peak = 1;
        for (int idx : active)
        {
            const int *c = chans[idx];
            for (int i = 0; i < 256; ++i)
                peak = qMax(peak, c[i]);
        }

        auto valueAt = [&](int idx, int bin)
        {
            const int v = chans[idx][bin];
            if (!m_log)
                return double(v) / peak;
            return std::log1p(double(v)) / std::log1p(double(peak));
        };

        for (int idx : active)
        {
            QPainterPath path;
            path.moveTo(area.left(), area.bottom());
            for (int i = 0; i < 256; ++i)
            {
                const double x = area.left() + area.width() * i / 255.0;
                const double y = area.bottom() - area.height() * valueAt(idx, i);
                path.lineTo(x, y);
            }
            path.lineTo(area.right(), area.bottom());
            path.closeSubpath();

            QColor c = colors[idx];
            c.setAlpha(m_mode == 0 ? 90 : 150);
            p.fillPath(path, c);
            QColor line = colors[idx];
            line.setAlpha(230);
            p.setPen(QPen(line, 1.1));
            p.drawPath(path);
        }

        p.setPen(theme::textDim());
        // 刻度走统一字号阶梯的 L5，不再按基准字体乘系数（否则改字号时与其余界面脱节）
        QFont f = font();
        f.setPixelSize(qMax(8, theme::tokens().fontSmall));
        p.setFont(f);
        const QFontMetrics fm(f);
        const int th = fm.height();
        p.drawText(QPointF(area.left(), height() - 3), QStringLiteral("0"));
        p.drawText(QRectF(area.center().x() - 20, height() - th - 1, 40, th), Qt::AlignCenter,
                   QStringLiteral("128"));
        p.drawText(QRectF(area.right() - 24, height() - th - 1, 24, th), Qt::AlignRight,
                   QStringLiteral("255"));
    }

private:
    QVector<int> m_hist;
    int m_mode = 0;
    bool m_log = false;
};

// ---------------------------------------------------------------------------
// InfoPanel
// ---------------------------------------------------------------------------

InfoPanel::InfoPanel(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("infoPanel"));
    // QWidget 子类默认不绘制样式表背景，不开这个属性面板底色会漏出 QDockWidget 灰底
    setAttribute(Qt::WA_StyledBackground, true);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *tabs = new QTabWidget(this);
    tabs->setDocumentMode(true);

    m_table = new QTableWidget(0, 2, this);
    m_table->setHorizontalHeaderLabels({QStringLiteral("属性"), QStringLiteral("值")});
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->horizontalHeader()->resizeSection(0, 78);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setShowGrid(false);
    m_table->setAlternatingRowColors(true);
    m_table->setWordWrap(false);

    m_exif = new QTreeWidget(this);
    m_exif->setHeaderLabels({QStringLiteral("项目"), QStringLiteral("值")});
    m_exif->setRootIsDecorated(true);
    m_exif->setAlternatingRowColors(true);
    m_exif->setColumnWidth(0, 118);
    m_exif->header()->setStretchLastSection(true);
    m_exif->setEditTriggers(QAbstractItemView::NoEditTriggers);

    tabs->addTab(m_table, QStringLiteral("属性"));
    tabs->addTab(m_exif, QStringLiteral("EXIF"));
    layout->addWidget(tabs);

    connect(theme::notifier(), &theme::Notifier::changed, this,
            [this]()
            {
                setLoaded(m_loaded); // 重新着色（表格项的前景色是逐项设置的）
            });
}

void InfoPanel::clear()
{
    m_table->setRowCount(0);
    m_exif->clear();
}

void InfoPanel::setLoaded(const LoadedImage &loaded)
{
    m_loaded = loaded;
    clear();
    if (!loaded.ok)
        return;

    QVector<QPair<QString, QString>> rows;
    rows << qMakePair(QStringLiteral("文件名"), QFileInfo(loaded.path).fileName());
    rows << qMakePair(QStringLiteral("路径"), QFileInfo(loaded.path).absolutePath());
    rows << qMakePair(QStringLiteral("尺寸"),
                      QStringLiteral("%1 × %2").arg(loaded.width).arg(loaded.height));
    rows << qMakePair(QStringLiteral("格式"), loaded.formatName);
    rows << qMakePair(QStringLiteral("文件大小"), humanSize(loaded.fileSize));
    rows << qMakePair(QStringLiteral("位深"), QStringLiteral("%1 位").arg(loaded.bitDepth));
    if (loaded.frameCount > 1)
        rows << qMakePair(QStringLiteral("帧数"), QString::number(loaded.frameCount));
    if (loaded.animated)
        rows << qMakePair(QStringLiteral("动图"), QStringLiteral("是"));
    if (!loaded.colorSpace.isEmpty())
        rows << qMakePair(QStringLiteral("色彩空间"), loaded.colorSpace);
    rows << qMakePair(QStringLiteral("透明通道"),
                      loaded.hasAlpha ? QStringLiteral("是") : QStringLiteral("否"));

    if (loaded.isYuv)
    {
        rows << qMakePair(QStringLiteral("YUV 格式"), loaded.spec.fmt);
        rows << qMakePair(QStringLiteral("色彩矩阵"), matrixLabel(loaded.spec.matrix));
        rows << qMakePair(QStringLiteral("量化范围"), loaded.spec.fullRange
                                                          ? QStringLiteral("Full 0-255")
                                                          : QStringLiteral("Limited 16-235"));
        if (loaded.frameCount > 1)
            rows << qMakePair(
                QStringLiteral("当前帧"),
                QStringLiteral("%1 / %2").arg(loaded.spec.frame + 1).arg(loaded.frameCount));
    }

    m_table->setRowCount(rows.size());
    for (int i = 0; i < rows.size(); ++i)
    {
        m_table->setItem(i, 0, new QTableWidgetItem(rows[i].first));
        m_table->setItem(i, 1, new QTableWidgetItem(rows[i].second));
        m_table->item(i, 0)->setForeground(theme::textDim());
    }

    if (loaded.exif.isEmpty())
    {
        auto *empty = new QTreeWidgetItem(m_exif, {QStringLiteral("无 EXIF 信息"), QString()});
        empty->setForeground(0, theme::textDim());
    }
    else
    {
        for (const ExifGroup &group : loaded.exif)
        {
            auto *root = new QTreeWidgetItem(m_exif, {group.name, QString()});
            root->setExpanded(true);
            for (const ExifEntry &e : group.entries)
                new QTreeWidgetItem(root, {e.name, e.value});
        }
    }
}

// ---------------------------------------------------------------------------
// HistogramPanel
// ---------------------------------------------------------------------------

HistogramPanel::HistogramPanel(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("histPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);

    auto *row = new QHBoxLayout();
    row->setSpacing(6);
    m_channel = new QComboBox(this);
    m_channel->addItems({QStringLiteral("RGB 叠加"), QStringLiteral("红"), QStringLiteral("绿"),
                         QStringLiteral("蓝"), QStringLiteral("亮度")});
    m_log = new QCheckBox(QStringLiteral("对数"), this);
    row->addWidget(m_channel, 1);
    row->addWidget(m_log);
    layout->addLayout(row);

    m_plot = new HistogramPlot(this);
    layout->addWidget(m_plot, 1);

    auto *hint = new QLabel(QStringLiteral("横轴 0–255，纵轴为像素数量"), this);
    // 字号与颜色由皮肤提供（style/stylesheet.cpp 的 [role="hint"]），不在这里写死
    hint->setProperty("role", QStringLiteral("hint"));
    layout->addWidget(hint);

    connect(m_channel, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int idx) { m_plot->setMode(idx); });
    connect(m_log, &QCheckBox::toggled, this, [this](bool on) { m_plot->setLog(on); });
    connect(theme::notifier(), &theme::Notifier::changed, m_plot, [this]() { m_plot->update(); });
}

void HistogramPanel::setHistogram(const QVector<int> &hist)
{
    m_hist = hist;
    m_plot->setData(hist);
}

// ---------------------------------------------------------------------------
// AI 识图 / 翻译工作台
//
// 只读 ai::Session，与画布浮层卡共用同一份状态：原文与译文分上下两栏，
// 翻译不再覆盖原文；「重试识别」永远基于原文而不是译文。
// ---------------------------------------------------------------------------

#include "core/ai_session.h"
#include "ui/icons.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QStyle>
#include <QTimer>

namespace
{

// 一块「标题 + 复制 + 文本」的分区（原文 / 译文各一）
QFrame *makeSection(QWidget *parent, const QString &title, QLabel **head, QPushButton **copy,
                    QPlainTextEdit **edit)
{
    auto *card = new QFrame(parent);
    card->setProperty("role", QStringLiteral("card"));
    auto *col = new QVBoxLayout(card);
    col->setContentsMargins(8, 6, 8, 8);
    col->setSpacing(4);

    auto *row = new QHBoxLayout();
    row->setSpacing(6);
    *head = new QLabel(title, card);
    (*head)->setObjectName(QStringLiteral("aiSectionTitle"));
    row->addWidget(*head);
    row->addStretch(1);
    *copy = new QPushButton(QStringLiteral("复制"), card);
    (*copy)->setProperty("compact", true);
    (*copy)->setFocusPolicy(Qt::NoFocus);
    (*copy)->setToolTip(QStringLiteral("复制这一栏的全文"));
    row->addWidget(*copy);
    col->addLayout(row);

    *edit = new QPlainTextEdit(card);
    (*edit)->setObjectName(QStringLiteral("aiText"));
    (*edit)->setReadOnly(true);
    (*edit)->setFrameShape(QFrame::NoFrame);
    (*edit)->setMinimumHeight(80);
    col->addWidget(*edit, 1);
    return card;
}

} // namespace

AiPanel::AiPanel(ai::Session *session, QWidget *parent) : QWidget(parent), m_session(session)
{
    setObjectName(QStringLiteral("aiPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(8);

    // —— 状态行：状态文字 + 取消 + 设置 + 浮出 ——
    auto *top = new QHBoxLayout();
    top->setSpacing(6);
    m_status = new QLabel(this);
    m_status->setProperty("aiState", QStringLiteral("normal"));
    m_status->setWordWrap(true); // 窄面板里宁可换行，也不要被截成半句
    top->addWidget(m_status, 1);

    m_cancelBtn = new QPushButton(QStringLiteral("取消"), this);
    m_cancelBtn->setProperty("compact", true);
    m_cancelBtn->setToolTip(QStringLiteral("中止这次请求，保留已有结果"));
    m_cancelBtn->setFocusPolicy(Qt::NoFocus);
    m_cancelBtn->hide();
    top->addWidget(m_cancelBtn);

    m_settingsBtn = new QPushButton(QStringLiteral("设置…"), this);
    m_settingsBtn->setProperty("compact", true);
    m_settingsBtn->setToolTip(QStringLiteral("配置大模型（URL / 模型 / Key）"));
    m_settingsBtn->setFocusPolicy(Qt::NoFocus);
    top->addWidget(m_settingsBtn);

    m_floatBtn = new QPushButton(QStringLiteral("浮出"), this);
    m_floatBtn->setProperty("compact", true);
    m_floatBtn->setToolTip(QStringLiteral("在独立窗口里查看（可再停靠回侧栏）"));
    m_floatBtn->setFocusPolicy(Qt::NoFocus);
    top->addWidget(m_floatBtn);
    layout->addLayout(top);

    // —— 原文 / 译文：上下两栏，可拖分隔 ——
    m_splitter = new QSplitter(Qt::Vertical, this);
    m_splitter->setChildrenCollapsible(false);
    QLabel *sourceHead = nullptr;
    m_splitter->addWidget(
        makeSection(m_splitter, QStringLiteral("原文"), &sourceHead, &m_copySourceBtn, &m_source));
    m_splitter->addWidget(
        makeSection(m_splitter, QStringLiteral("译文"), &m_transHead, &m_copyTransBtn, &m_trans));
    m_splitter->setSizes({170, 150});
    m_splitter->setStretchFactor(0, 1);
    m_splitter->setStretchFactor(1, 1);
    layout->addWidget(m_splitter, 1);

    m_source->setPlaceholderText(
        QStringLiteral("识别结果会显示在这里（可选中复制，或用下方「重试识别」修正）"));

    // —— 翻译行：目标语言 + 翻译 ——
    auto *langRow = new QHBoxLayout();
    langRow->setSpacing(6);
    m_lang = new QComboBox(this);
    m_lang->addItem(QStringLiteral("简体中文"), QStringLiteral("简体中文"));
    m_lang->addItem(QStringLiteral("English"), QStringLiteral("English"));
    m_lang->setToolTip(QStringLiteral("翻译目标语言"));
    langRow->addWidget(m_lang, 1);
    m_translateBtn = new QPushButton(QStringLiteral("翻译原文"), this);
    m_translateBtn->setToolTip(QStringLiteral("把原文翻译成目标语言（不覆盖原文）"));
    m_translateBtn->setFocusPolicy(Qt::NoFocus);
    langRow->addWidget(m_translateBtn);
    layout->addLayout(langRow);

    // —— 重试行：修正说明 + 重试 ——
    auto *retryRow = new QHBoxLayout();
    retryRow->setSpacing(6);
    m_correction = new QLineEdit(this);
    m_correction->setPlaceholderText(QStringLiteral("修正说明（可留空）"));
    m_correction->setClearButtonEnabled(true);
    retryRow->addWidget(m_correction, 1);
    m_retryBtn = new QPushButton(QStringLiteral("重试识别"), this);
    m_retryBtn->setToolTip(
        QStringLiteral("带上次原文与修正说明重新识别，让模型重点核对指出的问题"));
    m_retryBtn->setFocusPolicy(Qt::NoFocus);
    retryRow->addWidget(m_retryBtn);
    layout->addLayout(retryRow);

    // —— 接线 ——
    connect(m_settingsBtn, &QPushButton::clicked, this, &AiPanel::settingsRequested);
    connect(m_floatBtn, &QPushButton::clicked, this, &AiPanel::floatRequested);
    connect(m_cancelBtn, &QPushButton::clicked, this, [this]() { m_session->cancel(); });
    connect(m_translateBtn, &QPushButton::clicked, this, [this]() { m_session->runTranslate(); });
    connect(m_retryBtn, &QPushButton::clicked, this,
            [this]() { m_session->retryOcr(m_correction->text().trimmed()); });
    connect(m_lang, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { m_session->setTargetLang(m_lang->currentData().toString()); });
    connect(m_copySourceBtn, &QPushButton::clicked, this,
            [this]()
            {
                if (m_session->sourceText().isEmpty())
                    return;
                QApplication::clipboard()->setText(m_session->sourceText());
                setStatus(QStringLiteral("原文已复制到剪贴板"));
            });
    connect(m_copyTransBtn, &QPushButton::clicked, this,
            [this]()
            {
                if (m_session->translatedText().isEmpty())
                    return;
                QApplication::clipboard()->setText(m_session->translatedText());
                setStatus(QStringLiteral("译文已复制到剪贴板"));
            });
    connect(m_session, &ai::Session::changed, this, &AiPanel::refresh);

    m_tick = new QTimer(this);
    m_tick->setInterval(200);
    connect(m_tick, &QTimer::timeout, this, &AiPanel::updateStatusOnly);

    refresh();
}

void AiPanel::setFloating(bool floating)
{
    if (m_floatBtn)
        m_floatBtn->setVisible(!floating);
    // 浮出时窗口自带标题栏与投影，四周留白保持一致即可，不能贴边
    Q_UNUSED(floating)
}

void AiPanel::refresh()
{
    const bool busy = m_session->busy();
    const bool belongs = m_session->belongsToCurrent();
    const bool hasSource = m_session->hasSource();
    const bool hasTrans = m_session->hasTranslation();

    // —— 文本：内容没变就不重设，避免滚动位置被重置 ——
    if (m_sourceCache != m_session->sourceText())
    {
        m_sourceCache = m_session->sourceText();
        m_source->setPlainText(m_sourceCache);
    }
    if (m_transCache != m_session->translatedText())
    {
        m_transCache = m_session->translatedText();
        m_trans->setPlainText(m_transCache);
        m_trans->verticalScrollBar()->setValue(0);
    }
    m_transHead->setText(hasTrans ? QStringLiteral("译文 · %1").arg(m_session->translatedLang())
                                  : QStringLiteral("译文"));

    // —— 按钮可用性 ——
    m_copySourceBtn->setEnabled(hasSource);
    m_copyTransBtn->setEnabled(hasTrans);
    m_translateBtn->setEnabled(hasSource && belongs && !busy);
    m_retryBtn->setEnabled(belongs && !busy);
    m_correction->setEnabled(belongs && !busy);
    m_lang->setEnabled(!busy);
    m_cancelBtn->setVisible(busy);
    if (m_session->targetLang() != m_lang->currentData().toString())
    {
        const int idx = m_lang->findData(m_session->targetLang());
        if (idx >= 0)
        {
            QSignalBlocker blocker(m_lang);
            m_lang->setCurrentIndex(idx);
        }
    }

    updateStatusOnly();

    if (busy && !m_tick->isActive())
        m_tick->start();
    else if (!busy)
        m_tick->stop();
}

void AiPanel::updateStatusOnly()
{
    const qint64 ms = m_session->elapsedMs();
    QString text;
    bool error = false;

    if (m_session->busy())
    {
        text = QStringLiteral("%1中… %2s").arg(m_session->jobLabel()).arg(ms / 1000.0, 0, 'f', 1);
        if (!m_session->currentTitle().isEmpty())
            text += QStringLiteral(" · ") + m_session->currentTitle();
    }
    else if (m_session->state() == ai::Session::State::Failed)
    {
        text = QStringLiteral("失败：%1（上次结果已保留）").arg(m_session->error());
        error = true;
    }
    else if (m_session->hasSource())
    {
        text = QStringLiteral("最近一次 %1 · %2s · %3")
                   .arg(m_session->jobLabel())
                   .arg(ms / 1000.0, 0, 'f', 1)
                   .arg(m_session->resultTitle().isEmpty() ? m_session->currentTitle()
                                                           : m_session->resultTitle());
        if (!m_session->belongsToCurrent())
            text += QStringLiteral("（属于另一张图）");
    }
    else
    {
        // 无任务且无结果：不显示引导文案（面板本身已有 设置/浮出 与画布右键入口），
        // 隐藏状态文字避免占两行空白
        text = QString();
    }
    setStatus(text, error);
}

void AiPanel::setStatus(const QString &text, bool error)
{
    // 空文案时收起状态行，不留一段空白；非空时恢复
    m_status->setVisible(!text.isEmpty());
    m_status->setText(text);
    m_status->setToolTip(text);
    m_status->setProperty("aiState", error ? QStringLiteral("error") : QStringLiteral("normal"));
    m_status->style()->unpolish(m_status);
    m_status->style()->polish(m_status);
}
