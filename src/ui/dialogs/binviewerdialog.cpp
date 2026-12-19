#include "ui/dialogs/binviewerdialog.h"

#include "core/yuv.h"
#include "ui/style/stylesheet.h"
#include "ui/style/tokens.h"
#include "ui/theme.h"
#include "ui/widgets/hexview.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QTabWidget>
#include <QThread>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

// ---------------------------------------------------------------- 解析线程

class ParseThread : public QThread
{
public:
    QString path;
    QString formatId;
    binview::Params params;
    binview::Result result;

    void run() override
    {
        result = binview::parse(path, formatId, params);
    }
};

// ---------------------------------------------------------------- 概览条

class OverviewBar : public QWidget
{
    Q_OBJECT

public:
    struct Range
    {
        qint64 start = 0;
        qint64 len = 0;
        int cls = 0;
    };

    explicit OverviewBar(QWidget *parent = nullptr) : QWidget(parent)
    {
        setObjectName(QStringLiteral("hexOverview")); // 供自测定位
        setFixedHeight(24);
        setMouseTracking(true);
        connect(theme::notifier(), &theme::Notifier::changed, this, [this]() { update(); });
    }
    void setFile(qint64 size)
    {
        m_size = size;
        update();
    }
    void setRanges(const QVector<Range> &r)
    {
        m_ranges = r;
        update();
    }
    // 与 hex 视图同一套过滤掩码：bit0=结构 bit1=载荷 bit2=异常
    void setClassFilter(int mask)
    {
        m_filter = mask;
        update();
    }
    void setMarks(const QVector<qint64> &m)
    {
        m_marks = m;
        update();
    }
    void setCursorPos(qint64 off)
    {
        m_cursor = off;
        update();
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const style::Tokens &t = theme::tokens();

        // 两端的「0 / 总字节数」是刻度标签，不属于条本身：
        // 灰底只铺在中间的色条上，文字落在对话框底色里。
        // 以前灰底铺满整个控件，两端的数字被压在里面，看着像被阴影吞掉
        const QRect bar = barRect();
        p.setPen(Qt::NoPen);
        p.setBrush(t.surfaceAlt);
        p.drawRoundedRect(QRectF(bar).adjusted(0, 0, -0.5, -0.5), 3, 3);

        const QFontMetrics fm = fontMetrics();
        p.setPen(t.textFaint);
        const int textY = bar.center().y() + (fm.ascent() - fm.descent()) / 2;
        p.drawText(0, textY, QStringLiteral("0"));
        p.drawText(width() - rightLabelW() + 8, textY, endText());

        if (m_size <= 0)
            return;

        const int innerW = qMax(1, bar.width() - 2);
        auto xOf = [&](qint64 off)
        { return bar.left() + 1 + int((double)off / double(m_size) * double(innerW)); };

        p.save();
        QPainterPath clip;
        clip.addRoundedRect(QRectF(bar), 3, 3);
        p.setClipPath(clip);

        for (const Range &r : m_ranges)
        {
            if ((r.cls == 0 && !(m_filter & 1)) || (r.cls == 1 && !(m_filter & 2)) ||
                (r.cls == 2 && !(m_filter & 4)))
                continue;
            const int x1 = xOf(r.start);
            const int x2 = xOf(r.start + r.len);
            QColor c =
                r.cls == 0 ? QColor(t.accent) : (r.cls == 1 ? QColor(t.primary) : QColor(t.danger));
            c.setAlpha(r.cls == 2 ? 210 : 150);
            p.fillRect(QRectF(x1, bar.top() + 1, qMax(2, x2 - x1), bar.height() - 2), c);
        }
        // 异常位置红线加亮（只画在色条区内）
        p.setPen(QPen(QColor(t.danger), 2));
        for (qint64 m : m_marks)
        {
            const int x = xOf(m);
            p.drawLine(x, bar.top(), x, bar.bottom());
        }
        // 光标位置（同样不越过色条区）
        p.setPen(QPen(QColor(t.text), 1));
        const int cx = xOf(m_cursor);
        p.drawLine(cx, bar.top(), cx, bar.bottom());
        p.restore();
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        emit jumpRequested(offsetAt(e->pos().x()));
        m_dragging = true;
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (m_dragging)
            emit jumpRequested(offsetAt(e->pos().x()));
    }
    void mouseReleaseEvent(QMouseEvent *) override
    {
        m_dragging = false;
    }

signals:
    void jumpRequested(qint64 offset);

private:
    int leftLabelW() const
    {
        return fontMetrics().horizontalAdvance(QStringLiteral("0")) + 8;
    }
    QString endText() const
    {
        return QStringLiteral("0x%1").arg(m_size, 8, 16, QLatin1Char('0'));
    }
    int rightLabelW() const
    {
        return fontMetrics().horizontalAdvance(endText()) + 8;
    }
    // 灰色底只覆盖这一块；两端留给刻度文字
    QRect barRect() const
    {
        const int lw = leftLabelW();
        const int rw = rightLabelW();
        return QRect(lw, 3, qMax(12, width() - lw - rw - 4), height() - 6);
    }

    qint64 offsetAt(int x) const
    {
        if (m_size <= 0)
            return 0;
        const QRect bar = barRect();
        const int innerW = qMax(1, bar.width() - 2);
        const int clamped = qBound(bar.left() + 1, x, bar.right() - 1);
        const double ratio = double(clamped - bar.left() - 1) / double(innerW);
        return qBound<qint64>(0, qint64(ratio * double(m_size)), m_size - 1);
    }

    qint64 m_size = 0;
    int m_filter = 7;
    qint64 m_cursor = 0;
    bool m_dragging = false;
    QVector<Range> m_ranges;
    QVector<qint64> m_marks;
};

// ---------------------------------------------------------------- 对话框

BinViewerDialog::BinViewerDialog(const QString &path, QWidget *parent)
    : FramelessDialog(parent), m_path(path)
{
    setTitleText(QStringLiteral("二进制查看 · %1").arg(QFileInfo(path).fileName()));
    resize(1200, 780);
    // 顶部两行（搜索 + 高亮组 + 主按钮）与左右两栏都要有落脚处：
    // 760 宽时勾选框文字会被压成单字、结构树列互相挤没
    setMinimumSize(900, 600);
    buildUi();
    startParse(QStringLiteral("auto"));
}

BinViewerDialog::~BinViewerDialog()
{
    if (m_parseThread && m_parseThread->isRunning())
    {
        m_parseThread->wait(500);
        if (m_parseThread->isRunning())
            m_parseThread->terminate();
    }
}

void BinViewerDialog::buildUi()
{
    QVBoxLayout *body = bodyLayout();
    body->setSpacing(8);

    // ---- 第一行：格式 + 匹配说明 + 偏移跳转
    // 三组内容之间用弹性空白隔开，右端固定「跳转」；说明文字可被压缩，
    // 不会把右侧控件顶出容器
    auto *row1 = new QHBoxLayout();
    row1->setSpacing(8);
    m_fmtLabel = new QLabel(this);
    m_fmtLabel->setProperty("role", QStringLiteral("chip"));
    row1->addWidget(m_fmtLabel);
    m_fmtCombo = new QComboBox(this);
    m_fmtCombo->addItem(QStringLiteral("自动检测"), QStringLiteral("auto"));
    for (const binview::FormatInfo &f : binview::formats())
        m_fmtCombo->addItem(f.name, f.id);
    m_fmtCombo->setMinimumWidth(112);
    connect(m_fmtCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &BinViewerDialog::onFormatChanged);
    row1->addWidget(m_fmtCombo);
    m_fmtNote = new QLabel(this);
    m_fmtNote->setProperty("role", QStringLiteral("hint"));
    m_fmtNote->setWordWrap(false);
    // 长说明（「JPEG 801 匹配（FF D8 FF）」之类）不该撑宽整行：允许被压缩，
    // 压缩时由 tooltip 补全完整内容
    m_fmtNote->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    row1->addWidget(m_fmtNote, 1);

    m_gotoEdit = new QLineEdit(this);
    m_gotoEdit->setPlaceholderText(QStringLiteral("偏移 hex / 十进制"));
    m_gotoEdit->setMinimumWidth(170);
    m_gotoEdit->setMaximumWidth(230);
    connect(m_gotoEdit, &QLineEdit::returnPressed, this, &BinViewerDialog::onGoto);
    auto *gotoBtn = new QPushButton(QStringLiteral("跳转"), this);
    connect(gotoBtn, &QPushButton::clicked, this, &BinViewerDialog::onGoto);
    row1->addWidget(m_gotoEdit);
    row1->addWidget(gotoBtn);
    body->addLayout(row1);

    // ---- 第二行：裸流参数（默认隐藏）。单独占一行，出现时不与搜索行抢宽度
    m_paramRow = new QWidget(this);
    auto *pr = new QHBoxLayout(m_paramRow);
    pr->setContentsMargins(0, 0, 0, 0);
    pr->setSpacing(4);
    auto addSpin = [&](QSpinBox **sp, const QString &label, int max)
    {
        pr->addWidget(new QLabel(label, m_paramRow));
        *sp = new QSpinBox(m_paramRow);
        (*sp)->setRange(1, max);
        pr->addWidget(*sp);
    };
    addSpin(&m_spWidth, QStringLiteral("宽"), 65536);
    addSpin(&m_spHeight, QStringLiteral("高"), 65536);
    addSpin(&m_spFrames, QStringLiteral("帧"), 1000000);
    addSpin(&m_spStride, QStringLiteral("stride"), 65536);
    m_spWidth->setValue(1920);
    m_spHeight->setValue(1080);
    m_spFrames->setRange(0, 1000000);
    m_spFrames->setValue(0);
    m_spStride->setValue(0);
    connect(m_spWidth, QOverload<int>::of(&QSpinBox::valueChanged), this,
            &BinViewerDialog::onParamChanged);
    connect(m_spHeight, QOverload<int>::of(&QSpinBox::valueChanged), this,
            &BinViewerDialog::onParamChanged);
    connect(m_spFrames, QOverload<int>::of(&QSpinBox::valueChanged), this,
            &BinViewerDialog::onParamChanged);
    connect(m_spStride, QOverload<int>::of(&QSpinBox::valueChanged), this,
            &BinViewerDialog::onParamChanged);
    m_paramHint = new QLabel(m_paramRow);
    m_paramHint->setProperty("role", QStringLiteral("hint"));
    pr->addWidget(m_paramHint);
    pr->addStretch(1);
    m_paramRow->setVisible(false);
    body->addWidget(m_paramRow);

    // ---- 第三行：搜索 + 高亮过滤 + 一键诊断
    // 搜索框吃掉中间余量（有下限也有上限），「高亮」组与主按钮靠右对齐
    auto *row3 = new QHBoxLayout();
    row3->setSpacing(6);
    m_searchMode = new QComboBox(this);
    m_searchMode->addItem(QStringLiteral("Hex"), QStringLiteral("hex"));
    m_searchMode->addItem(QStringLiteral("ASCII"), QStringLiteral("ascii"));
    m_searchMode->setMaximumWidth(90);
    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setPlaceholderText(QStringLiteral("搜索（如 89 50 或 PNG）"));
    m_searchEdit->setMinimumWidth(120);
    m_searchEdit->setMaximumWidth(280);
    m_searchEdit->setToolTip(QStringLiteral("回车 = 下一个，Shift+回车 = 上一个"));
    connect(m_searchEdit, &QLineEdit::returnPressed, this,
            [this]()
            {
                // Shift+回车 = 上一个，回车 = 下一个
                if (QApplication::keyboardModifiers() & Qt::ShiftModifier)
                    onFindPrev();
                else
                    onFind();
            });
    auto *prevBtn = new QPushButton(QStringLiteral("上一个"), this);
    prevBtn->setToolTip(QStringLiteral("定位当前光标之前最近的一处匹配（到文件头后回卷到尾部）"));
    connect(prevBtn, &QPushButton::clicked, this, &BinViewerDialog::onFindPrev);
    auto *findBtn = new QPushButton(QStringLiteral("下一个"), this);
    findBtn->setToolTip(QStringLiteral("定位当前光标之后最近的一处匹配（到文件尾后回卷到开头）"));
    connect(findBtn, &QPushButton::clicked, this, &BinViewerDialog::onFind);
    row3->addWidget(m_searchMode);
    row3->addWidget(m_searchEdit, 1);
    row3->addWidget(prevBtn);
    row3->addWidget(findBtn);
    row3->addStretch(1);

    // 高亮过滤：「高亮」是这组勾选的标题，放进同一个圆角容器、与勾选框同字号，
    // 既不会被读成「高亮结构」一个开关，也不会因为字号偏小显得层级错乱
    auto *hlGroup = new QFrame(this);
    hlGroup->setObjectName(QStringLiteral("hexFilterGroup"));
    hlGroup->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    auto *hlRow = new QHBoxLayout(hlGroup);
    hlRow->setContentsMargins(10, 2, 10, 2);
    hlRow->setSpacing(10);
    auto *hlTitle = new QLabel(QStringLiteral("高亮"), hlGroup);
    hlTitle->setObjectName(QStringLiteral("hexFilterTitle"));
    hlRow->addWidget(hlTitle);
    hlRow->addSpacing(2);
    auto makeChk = [&](QCheckBox **chk, const QString &text, const QString &tip)
    {
        *chk = new QCheckBox(text, hlGroup);
        (*chk)->setChecked(true);
        (*chk)->setToolTip(tip);
        connect(*chk, &QCheckBox::toggled, this, &BinViewerDialog::onFilterChanged);
        hlRow->addWidget(*chk);
    };
    makeChk(&m_chkA, QStringLiteral("结构"),
            QStringLiteral("只高亮非图像数据：文件头、标记段、块头、长度与偏移字段"));
    makeChk(&m_chkB, QStringLiteral("载荷"),
            QStringLiteral(
                "只高亮图像数据：JPEG 从 FFDA 起（扫描头 + 熵编码）、PNG 的 IDAT、BMP 像素区"));
    makeChk(&m_chkC, QStringLiteral("异常"),
            QStringLiteral("只高亮结构异常：长度越界、CRC 错误、截断、EOI 后残留"));
    row3->addWidget(hlGroup);

    auto *diagBtn = new QPushButton(QStringLiteral("一键诊断"), this);
    diagBtn->setProperty("accent", true);
    connect(diagBtn, &QPushButton::clicked, this, &BinViewerDialog::onDiagnose);
    row3->addWidget(diagBtn);
    body->addLayout(row3);

    // ---- 中部：左字段树/诊断 + 右 HexView
    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->setChildrenCollapsible(false);

    m_tabs = new QTabWidget(m_splitter);
    m_tabs->setMinimumWidth(430); // 结构树四列的下限，再窄「值」列只能看到几个字符
    m_tree = new QTreeWidget(m_tabs);
    m_tree->setHeaderLabels({QStringLiteral("字段"), QStringLiteral("偏移"), QStringLiteral("长度"),
                             QStringLiteral("值")});
    // 四列给固定起点，「值」吃剩下的宽度：
    // 两列同时 Stretch 会互相拉扯（字段名被压成 "AP..."，值列仍被省略）；
    // 偏移 / 长度按内容取宽又会把偏移列撑到 14 位长，挤掉字段名
    m_tree->header()->setMinimumSectionSize(48);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::Interactive);
    m_tree->header()->setSectionResizeMode(2, QHeaderView::Interactive);
    m_tree->header()->setSectionResizeMode(3, QHeaderView::Stretch);
    m_tree->setColumnWidth(0, 120);
    m_tree->setColumnWidth(1, 112);
    m_tree->setColumnWidth(2, 56);
    m_tree->setAlternatingRowColors(false);
    // 列宽总和由「值」列拉伸填满，出现竖向滚动条时视口变窄会再挤出一条
    // 横向滚动条，视觉上很吵；值列本来就允许省略，直接关掉横向滚动
    m_tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(m_tree, &QTreeWidget::currentItemChanged, this, &BinViewerDialog::onTreeCurrentChanged);
    m_tabs->addTab(m_tree, QStringLiteral("结构"));

    auto *diagPane = new QWidget(m_tabs);
    auto *dv = new QVBoxLayout(diagPane);
    dv->setContentsMargins(6, 6, 6, 6);
    dv->setSpacing(6);
    m_diagSummary = new QLabel(diagPane);
    m_diagSummary->setProperty("role", QStringLiteral("secondary"));
    m_diagSummary->setWordWrap(true);
    dv->addWidget(m_diagSummary);
    m_diagTree = new QTreeWidget(diagPane);
    m_diagTree->setHeaderLabels({QStringLiteral("偏移"), QStringLiteral("期望"),
                                 QStringLiteral("实际"), QStringLiteral("可能原因")});
    m_diagTree->header()->setSectionResizeMode(3, QHeaderView::Stretch);
    m_diagTree->setRootIsDecorated(false);
    connect(m_diagTree, &QTreeWidget::currentItemChanged, this,
            &BinViewerDialog::onDiagCurrentChanged);
    dv->addWidget(m_diagTree, 1);
    m_tabs->addTab(diagPane, QStringLiteral("诊断"));

    m_hex = new HexView(m_splitter);
    connect(m_hex, &HexView::cursorMoved, this, &BinViewerDialog::onCursorMoved);
    connect(m_hex, &HexView::selectionChanged, this, &BinViewerDialog::onSelectionChanged);
    m_splitter->addWidget(m_tabs);
    m_splitter->addWidget(m_hex);
    // 拉伸窗口时两栏都要变宽：原来左栏拉伸因子是 0，增量全被右栏吃掉，
    // 结构树永远停在 380px（值列一直被挤成省略号）。按初始比例 1:2 分配
    m_splitter->setStretchFactor(0, 1);
    m_splitter->setStretchFactor(1, 2);
    m_splitter->setSizes({432, 710});
    body->addWidget(m_splitter, 1);

    // ---- 底部：概览条 + 状态行
    m_overview = new OverviewBar(this);
    connect(m_overview, &OverviewBar::jumpRequested, this, &BinViewerDialog::onOverviewJump);
    body->addWidget(m_overview);
    m_status = new QLabel(this);
    m_status->setProperty("role", QStringLiteral("hint"));
    body->addWidget(m_status);
}

void BinViewerDialog::onFormatChanged(int)
{
    const QString id = m_fmtCombo->currentData().toString();
    bool needParams = false;
    for (const binview::FormatInfo &f : binview::formats())
        if (f.id == id)
            needParams = f.needParams;
    showParamRow(needParams);
    if (needParams && !m_paramTouched)
        prefillYuvParams(id);
    startParse(id);
}

void BinViewerDialog::showParamRow(bool visible)
{
    m_paramRow->setVisible(visible);
}

void BinViewerDialog::prefillYuvParams(const QString &formatId)
{
    if (formatId != QLatin1String("nv12") && formatId != QLatin1String("yuv420p"))
        return;
    // 用 yuv::guessSizes 按文件大小反推可能的宽高帧组合
    const qint64 fsize = QFileInfo(m_path).size();
    const QString key =
        formatId == QLatin1String("nv12") ? QStringLiteral("NV12") : QStringLiteral("I420");
    const yuv::Format &fmt = yuv::format(key);
    const auto candidates = yuv::guessSizes(fsize, fmt, 8);
    if (!candidates.isEmpty())
    {
        const auto &best = candidates.first();
        m_spWidth->setValue(best.first.first);
        m_spHeight->setValue(best.first.second);
        m_spFrames->setValue(best.second);
        m_spStride->setValue(best.first.first);
    }
    else
    {
        m_spStride->setValue(m_spWidth->value());
    }
}

void BinViewerDialog::onParamChanged()
{
    m_paramTouched = true;
    updateParamHint();
    startParse(m_fmtCombo->currentData().toString());
}

void BinViewerDialog::updateParamHint()
{
    m_params.width = m_spWidth->value();
    m_params.height = m_spHeight->value();
    m_params.frames = m_spFrames->value();
    m_params.stride = m_spStride->value();
    const bool isNv12 = m_fmtCombo->currentData().toString() == QLatin1String("nv12");
    const int stride = m_params.stride > 0 ? m_params.stride : m_params.width;
    const qint64 ySize = qint64(stride) * m_params.height;
    const qint64 uvSize = isNv12 ? qint64(stride) * ((m_params.height + 1) / 2)
                                 : (qint64(stride + 1) / 2) * ((m_params.height + 1) / 2);
    const qint64 frameSize = ySize + uvSize * (isNv12 ? 1 : 2);
    const qint64 fsize = QFileInfo(m_path).size();
    m_paramHint->setText(frameSize > 0 ? QStringLiteral("每帧 %1 B · 文件 %2 B ≈ %3 帧")
                                             .arg(frameSize)
                                             .arg(fsize)
                                             .arg(fsize / frameSize)
                                       : QString());
}

void BinViewerDialog::startParse(const QString &formatId)
{
    if (m_parseThread && m_parseThread->isRunning())
    {
        m_parseThread->wait(300);
        if (m_parseThread->isRunning())
        {
            m_parseThread->terminate();
            m_parseThread->wait();
        }
    }
    if (m_paramRow->isVisible())
        updateParamHint();
    else
    {
        m_params.width = m_spWidth->value();
        m_params.height = m_spHeight->value();
        m_params.frames = m_spFrames->value();
        m_params.stride = m_spStride->value();
    }

    m_tree->clear();
    m_diagTree->clear();
    m_flat.clear();
    m_status->setText(QStringLiteral("解析中… %1").arg(QFileInfo(m_path).fileName()));
    m_fmtLabel->setText(QStringLiteral("解析中…"));

    const quint64 gen = ++m_parseGen;
    auto *th = new ParseThread();
    th->path = m_path;
    th->formatId = formatId == QLatin1String("auto") ? QString() : formatId;
    th->params = m_params;
    m_parseThread = th;
    connect(th, &QThread::finished, this,
            [this, th, gen]()
            {
                if (gen != m_parseGen)
                    return; // 已被更新的解析取代：结果作废
                if (m_parseThread == th)
                    m_parseThread = nullptr;
                m_result = th->result;
                th->deleteLater();
                populate(m_result);
            });
    th->start(QThread::NormalPriority);
}

static QString fmtOffset(qint64 off)
{
    return QStringLiteral("0x%1").arg(quint64(off), 8, 16, QLatin1Char('0'));
}

void BinViewerDialog::populate(const binview::Result &r)
{
    m_syncing = true;

    // 格式徽标
    m_fmtLabel->setText(QStringLiteral("%1 · %2").arg(r.formatName, r.confidence));
    if (!r.confirmed && r.formatId == QLatin1String("unknown"))
        m_fmtLabel->setText(QStringLiteral("未知格式"));
    m_fmtLabel->setToolTip(r.note);
    m_fmtNote->setText(r.note);
    m_fmtNote->setToolTip(r.note);

    // 字段树（递归建树，深度不限——parser 已限流）
    QTreeWidgetItem *rootItem = new QTreeWidgetItem(m_tree, QStringList() << r.root.name);
    QFont bold = rootItem->font(0);
    bold.setBold(true);
    rootItem->setFont(0, bold);
    rootItem->setData(0, Qt::UserRole, r.root.offset);
    rootItem->setData(0, Qt::UserRole + 1, r.root.size);
    rootItem->setData(0, Qt::UserRole + 2, int(binview::Class::Struct));
    std::function<void(const binview::Field &, QTreeWidgetItem *, int)> build =
        [&](const binview::Field &f, QTreeWidgetItem *parent, int depth)
    {
        auto *it = new QTreeWidgetItem(parent);
        it->setText(0, f.name);
        it->setText(1, fmtOffset(f.offset));
        it->setText(2, f.size >= 0 ? QString::number(f.size) : QStringLiteral("-"));
        it->setText(3, f.value);
        it->setData(0, Qt::UserRole, f.offset);
        it->setData(0, Qt::UserRole + 1, f.size);
        it->setData(0, Qt::UserRole + 2, int(f.cls));
        if (f.cls == binview::Class::Anomaly)
        {
            const QColor d = theme::tokens().danger;
            it->setBackground(0, QColor(d.red(), d.green(), d.blue(), 70));
        }
        m_flat.append({it, f.offset, f.size, depth});
        for (const binview::Field &c : f.children)
            build(c, it, depth + 1);
    };
    for (const binview::Field &c : r.root.children)
        build(c, rootItem, 1);
    m_tree->expandAll();
    m_tree->setColumnWidth(1, 110);
    m_tree->setColumnWidth(2, 80);

    // 诊断列表
    m_diagSummary->setText(r.diagnostics.isEmpty()
                               ? QStringLiteral("未发现异常")
                               : QStringLiteral("发现 %1 项异常 / 建议（点击跳转对应字节）")
                                     .arg(r.diagnostics.size()));
    for (const binview::Diagnostic &d : r.diagnostics)
    {
        auto *it = new QTreeWidgetItem(m_diagTree);
        it->setText(0, d.offset >= 0 ? fmtOffset(d.offset) : QStringLiteral("-"));
        it->setText(1, d.expect);
        it->setText(2, d.actual);
        it->setText(3, d.reason);
        it->setData(0, Qt::UserRole, d.offset);
        if (d.fatal)
            for (int c = 0; c < 4; ++c)
                it->setBackground(c, QColor(theme::tokens().danger));
    }
    if (!r.diagnostics.isEmpty())
        m_tabs->setTabText(1, QStringLiteral("诊断（%1）").arg(r.diagnostics.size()));
    else
        m_tabs->setTabText(1, QStringLiteral("诊断"));

    // HexView / 概览条
    const qint64 savedCursor = m_hex->cursor();
    m_hex->setFile(m_path);
    m_overview->setFile(m_hex->fileSize());
    QVector<HexView::Range> ranges;
    QVector<OverviewBar::Range> ovr;
    const int cap = 6000;
    int used = 0;
    for (const FlatField &ff : m_flat)
    {
        if (ff.size <= 0 || ff.item->childCount() != 0)
            continue; // 只取叶子
        if (used >= cap)
            break;
        HexView::Range hr;
        hr.start = ff.offset;
        hr.len = ff.size;
        hr.cls = ff.item->data(0, Qt::UserRole + 2).toInt();
        ranges.append(hr);
        OverviewBar::Range orr;
        orr.start = ff.offset;
        orr.len = ff.size;
        orr.cls = hr.cls;
        ovr.append(orr);
        ++used;
    }
    m_hex->setHighlights(ranges);
    if (m_hex->fileSize() > 0)
        m_hex->gotoOffset(qMin<qint64>(savedCursor, m_hex->fileSize() - 1));
    m_overview->setRanges(ovr);
    QVector<qint64> marks;
    for (const binview::Diagnostic &d : r.diagnostics)
        if (d.offset >= 0)
            marks.append(d.offset);
    m_overview->setMarks(marks);
    onFilterChanged();

    m_status->setText(
        QStringLiteral("%1 · %2 B · %3")
            .arg(QFileInfo(m_path).fileName())
            .arg(m_hex->fileSize())
            .arg(QFileInfo(m_path).lastModified().toString(QStringLiteral("yyyy-MM-dd hh:mm"))));
    m_syncing = false;
}

void BinViewerDialog::onFilterChanged()
{
    const int mask = (m_chkA->isChecked() ? 1 : 0) | (m_chkB->isChecked() ? 2 : 0) |
                     (m_chkC->isChecked() ? 4 : 0);
    m_hex->setClassFilter(mask);
    m_overview->setClassFilter(mask); // 概览条同规则，避免上下不一致
}

void BinViewerDialog::onTreeCurrentChanged(QTreeWidgetItem *cur, QTreeWidgetItem *)
{
    if (!cur || m_syncing)
        return;
    const qint64 off = cur->data(0, Qt::UserRole).toLongLong();
    const qint64 len = cur->data(0, Qt::UserRole + 1).toLongLong();
    m_hex->gotoOffset(off);
    if (len > 0)
        m_hex->setSelection(off, len);
}

void BinViewerDialog::onDiagCurrentChanged(QTreeWidgetItem *cur, QTreeWidgetItem *)
{
    if (!cur || m_syncing)
        return;
    const qint64 off = cur->data(0, Qt::UserRole).toLongLong();
    if (off >= 0)
        m_hex->gotoOffset(off);
}

void BinViewerDialog::onCursorMoved(qint64 offset)
{
    m_overview->setCursorPos(offset);
    updateStatusLine();
    // 反查所属字段（最深命中）
    if (m_syncing)
        return;
    const FlatField *best = nullptr;
    for (const FlatField &ff : m_flat)
    {
        if (ff.size > 0 && offset >= ff.offset && offset < ff.offset + ff.size)
        {
            if (!best || ff.depth > best->depth)
                best = &ff;
        }
    }
    m_syncing = true;
    if (best)
        m_tree->setCurrentItem(best->item);
    else
        m_tree->setCurrentItem(nullptr);
    m_syncing = false;
}

void BinViewerDialog::onSelectionChanged(qint64, qint64)
{
    updateStatusLine();
}

void BinViewerDialog::onOverviewJump(qint64 offset)
{
    m_hex->gotoOffset(offset);
}

void BinViewerDialog::onGoto()
{
    const QString s = m_gotoEdit->text().trimmed();
    if (s.isEmpty())
        return;
    bool ok = false;
    qint64 off = 0;
    if (s.startsWith(QLatin1String("0x"), Qt::CaseInsensitive))
        off = s.mid(2).toLongLong(&ok, 16);
    else
        off = s.toLongLong(&ok, 16); // 默认按 hex（二进制查看习惯）
    if (!ok)
        off = s.toLongLong(&ok, 10);
    if (ok)
        m_hex->gotoOffset(off);
}

QByteArray BinViewerDialog::searchPattern() const
{
    const QString text = m_searchEdit->text().trimmed();
    if (text.isEmpty())
        return QByteArray();
    if (m_searchMode->currentData().toString() == QLatin1String("ascii"))
        return text.toLatin1();
    // "89 50 4E 47" / "89504E47" → 字节
    QString hex = text;
    hex.remove(QLatin1Char(' '));
    if (hex.size() % 2 == 1)
        hex.prepend(QLatin1Char('0'));
    QByteArray pattern;
    for (int i = 0; i + 1 < hex.size(); i += 2)
    {
        bool ok = false;
        const int v = hex.mid(i, 2).toInt(&ok, 16);
        if (!ok)
            return QByteArray();
        pattern.append(char(v));
    }
    return pattern;
}

void BinViewerDialog::onFind()
{
    const QByteArray pattern = searchPattern();
    if (!pattern.isEmpty())
        m_hex->findNext(pattern);
}

void BinViewerDialog::onFindPrev()
{
    const QByteArray pattern = searchPattern();
    if (!pattern.isEmpty())
        m_hex->findPrev(pattern);
}

void BinViewerDialog::onDiagnose()
{
    m_tabs->setCurrentIndex(1);
}

void BinViewerDialog::updateStatusLine()
{
    const QString sel =
        m_hex->selectionLen() > 0
            ? QStringLiteral("选中 %1 B（%2 … %3）")
                  .arg(m_hex->selectionLen())
                  .arg(fmtOffset(m_hex->selectionStart()),
                       fmtOffset(m_hex->selectionStart() + m_hex->selectionLen() - 1))
            : QStringLiteral("未选中");
    m_status->setText(QStringLiteral("%1 · %2 B · %3 · 光标 %4")
                          .arg(QFileInfo(m_path).fileName())
                          .arg(m_hex->fileSize())
                          .arg(sel, fmtOffset(m_hex->cursor())));
}

// 本文件内的局部 Q_OBJECT 类（OverviewBar / ParseThread 的 moc 产物）
#include "dialogs/binviewerdialog.moc"
