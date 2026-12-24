#include "ui/widgets/urlpanel.h"

#include "core/clipboard.h"
#include "core/imaging.h"
#include "core/urlshare/config.h"
#include "core/urlshare/remoteloader.h"
#include "core/urlshare/util.h"
#include "ui/dialogs/framelessdialog.h"
#include "ui/icons.h"
#include "ui/theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QStyle>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

using namespace urlshare;

namespace
{

constexpr int kGenDelayMs = 140;

QString fmtExpiry(qint64 ms)
{
    return QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("MM-dd HH:mm"));
}

void repolish(QWidget *w)
{
    if (!w)
        return;
    w->style()->unpolish(w);
    w->style()->polish(w);
    w->update();
}

QString statusToneName(int tone)
{
    switch (tone)
    {
    case 1:
        return QStringLiteral("ok");
    case 2:
        return QStringLiteral("warn");
    case 3:
        return QStringLiteral("danger");
    case 4:
        return QStringLiteral("accent");
    default:
        return QString();
    }
}

// 列表行里的倒计时用短写（「23 时 59 分」），给窄面板多留一点单行空间
QString remainingShort(qint64 ms)
{
    QString s = urlshare::remainingText(ms);
    if (s.endsWith(QStringLiteral("分钟")))
        s.chop(1);
    s.replace(QStringLiteral(" 小时"), QStringLiteral(" 时"));
    return s;
}

QPixmap roundedThumb(const QImage &img, int logical)
{
    const qreal dpr = 2.0;
    QPixmap pm(int(logical * dpr), int(logical * dpr));
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const QRectF r(0, 0, logical, logical);
    QPainterPath clip;
    clip.addRoundedRect(r, 6, 6);
    p.setClipPath(clip);
    p.fillRect(r, theme::panelAlt());
    if (!img.isNull())
    {
        const QImage scaled = img.scaled(int(logical * dpr), int(logical * dpr),
                                         Qt::KeepAspectRatio, Qt::SmoothTransformation);
        const QSizeF sz(scaled.width() / dpr, scaled.height() / dpr);
        p.drawImage(QRectF((logical - sz.width()) / 2.0, (logical - sz.height()) / 2.0, sz.width(),
                           sz.height()),
                    scaled);
    }
    else
    {
        const QPixmap ic = icons::pixmap(QStringLiteral("imageurl"), 22, theme::textFaint());
        p.drawPixmap(int((logical - 22) / 2.0), int((logical - 22) / 2.0), ic);
    }
    p.end();
    return pm;
}

// 名称标签：宽度不够时用省略号收尾，而不是把右边的「当前 / 历史」徽标挤出列表
class ElidedLabel : public QLabel
{
public:
    explicit ElidedLabel(QWidget *parent = nullptr) : QLabel(parent)
    {
    }

    void setFullText(const QString &text)
    {
        m_full = text;
        updateElide();
    }

protected:
    bool event(QEvent *e) override
    {
        const bool r = QLabel::event(e);
        if (e->type() == QEvent::FontChange || e->type() == QEvent::StyleChange)
            updateElide();
        return r;
    }
    void resizeEvent(QResizeEvent *e) override
    {
        QLabel::resizeEvent(e);
        updateElide();
    }

private:
    void updateElide()
    {
        if (m_full.isEmpty())
        {
            QLabel::setText(QString());
            return;
        }
        const int avail = qMax(0, width());
        QLabel::setText(avail > 0 ? fontMetrics().elidedText(m_full, Qt::ElideMiddle, avail)
                                  : m_full);
    }
    QString m_full;
};

// 列表滚动区：高度跟着行数走，不被拉成一大片带边框的空白；超出上限（或窗口变矮）才滚动
// 列表滚动区：占据列表头与底部详情卡之间的全部剩余空间；
// 内容超出可视高度时才滚动，行不会被压缩
class UrlListScroll : public QScrollArea
{
public:
    explicit UrlListScroll(QWidget *parent = nullptr) : QScrollArea(parent)
    {
        setFrameShape(QFrame::NoFrame);
        setWidgetResizable(true);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        // 垂直方向可伸展：由布局拉伸填满面板，而不是只占内容高度
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setMinimumHeight(64);
    }
    QSize sizeHint() const override
    {
        int h = 0;
        if (QWidget *w = widget())
        {
            QLayout *lay = w->layout();
            if (lay && lay->hasHeightForWidth())
            {
                // 换行标签的高度取决于宽度：按列表区实际宽度算真实内容高度，
                // 布局空间不足时以它为参考下限，避免出现不该有的滚动条
                const int ww = qMax(80, width() - 2);
                h = lay->heightForWidth(ww);
            }
            if (h <= 0)
                h = w->sizeHint().height();
            h += 2; // urlList 上下边框
        }
        return QSize(200, qMax(minimumHeight(), h));
    }
    QSize minimumSizeHint() const override
    {
        return QSize(120, minimumHeight());
    }

protected:
    void resizeEvent(QResizeEvent *e) override
    {
        QScrollArea::resizeEvent(e);
        // 宽度变化会改变换行标签的行数，进而改变内容高度；
        // 不通知父布局的话会沿用旧宽度的 sizeHint，出现不该有的滚动条或下方空白
        if (e->oldSize().width() != e->size().width())
            updateGeometry();
    }
};

} // namespace

// ---------------------------------------------------------------------------
// 行控件：固定子控件，apply() 只改文字 / 可见性 / 动态属性，不重建控件
// （否则进度刷新时按钮会被销毁，点击与确认条勾选都会被打断）
// ---------------------------------------------------------------------------

class UrlRowWidget : public QFrame
{
public:
    UrlRowWidget(const QString &key, UrlPanel *panel, bool last, QWidget *parent = nullptr)
        : QFrame(parent), m_key(key), m_panel(panel)
    {
        setObjectName(QStringLiteral("urlRow"));
        setProperty("selected", false);
        setProperty("last", last);
        setContextMenuPolicy(Qt::CustomContextMenu);

        auto *root = new QVBoxLayout(this);
        root->setContentsMargins(12, 14, 12, 14);
        root->setSpacing(8);

        // 行高随宽度/内容变化（状态文案换行），交给列表布局用 heightForWidth 计算
        QSizePolicy sp = sizePolicy();
        sp.setHeightForWidth(true);
        setSizePolicy(sp);

        auto *top = new QHBoxLayout();
        top->setSpacing(10);

        m_thumb = new QLabel(this);
        m_thumb->setObjectName(QStringLiteral("urlThumb"));
        m_thumb->setFixedSize(52, 52);
        m_thumb->setAlignment(Qt::AlignCenter);
        m_thumb->installEventFilter(this);
        top->addWidget(m_thumb, 0, Qt::AlignTop);

        auto *col = new QVBoxLayout();
        col->setSpacing(4);
        auto *line1 = new QHBoxLayout();
        line1->setSpacing(6);
        m_name = new ElidedLabel(this);
        m_name->setObjectName(QStringLiteral("urlRowName"));
        m_name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        m_name->setMinimumWidth(0);
        m_name->installEventFilter(this);
        m_badge = new QLabel(this);
        m_badge->setObjectName(QStringLiteral("urlBadge"));
        m_badge->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        m_badge->setAlignment(Qt::AlignCenter);
        line1->addWidget(m_name, 1);
        line1->addWidget(m_badge, 0);
        col->addLayout(line1);

        m_meta = new QLabel(this);
        m_meta->setObjectName(QStringLiteral("urlMeta"));
        m_meta->setWordWrap(true);
        m_meta->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        col->addWidget(m_meta);

        auto *line3 = new QHBoxLayout();
        line3->setSpacing(6);
        m_line = new QLabel(this);
        m_line->setObjectName(QStringLiteral("urlRowLine"));
        m_line->setWordWrap(true);
        m_line->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        m_aux = new QPushButton(this);
        m_aux->setObjectName(QStringLiteral("urlAuxBtn"));
        m_aux->setCursor(Qt::PointingHandCursor);
        m_aux->setFocusPolicy(Qt::NoFocus);
        line3->addWidget(m_line, 1);
        line3->addWidget(m_aux, 0, Qt::AlignTop);
        col->addLayout(line3);
        top->addLayout(col, 1);

        m_primary = new QPushButton(this);
        m_primary->setObjectName(QStringLiteral("urlRowPrimary"));
        m_primary->setFocusPolicy(Qt::NoFocus);
        m_primary->setCursor(Qt::PointingHandCursor);
        m_primary->setFixedHeight(34);
        m_primary->setMinimumWidth(64);
        m_primary->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        top->addWidget(m_primary, 0, Qt::AlignVCenter);
        root->addLayout(top);

        m_bar = new QProgressBar(this);
        m_bar->setObjectName(QStringLiteral("urlProgress"));
        m_bar->setTextVisible(false);
        m_bar->setFixedHeight(4);
        m_bar->setRange(0, 100);
        m_bar->setValue(0);
        root->addWidget(m_bar);

        m_confirm = new QFrame(this);
        m_confirm->setObjectName(QStringLiteral("urlConfirm"));
        auto *cv = new QVBoxLayout(m_confirm);
        cv->setContentsMargins(12, 10, 12, 10);
        cv->setSpacing(8);
        m_confirmText = new QLabel(m_confirm);
        m_confirmText->setObjectName(QStringLiteral("urlConfirmText"));
        m_confirmText->setWordWrap(true);
        cv->addWidget(m_confirmText);
        auto *cRow = new QHBoxLayout();
        cRow->setSpacing(6);
        m_noRemind = new QCheckBox(QStringLiteral("不再提示"), m_confirm);
        m_noRemind->setObjectName(QStringLiteral("urlConfirmNoRemind"));
        cRow->addWidget(m_noRemind);
        cRow->addStretch(1);
        m_cC = new QPushButton(m_confirm);
        m_cC->setObjectName(QStringLiteral("urlConfirmC"));
        m_cC->setProperty("compact", true);
        m_cC->setFocusPolicy(Qt::NoFocus);
        m_cB = new QPushButton(m_confirm);
        m_cB->setObjectName(QStringLiteral("urlConfirmB"));
        m_cB->setProperty("compact", true);
        m_cB->setFocusPolicy(Qt::NoFocus);
        m_cA = new QPushButton(m_confirm);
        m_cA->setObjectName(QStringLiteral("urlConfirmA"));
        m_cA->setProperty("compact", true);
        m_cA->setProperty("accent", true);
        m_cA->setFocusPolicy(Qt::NoFocus);
        // 取消在左、主操作在右
        cRow->addWidget(m_cC);
        cRow->addWidget(m_cB);
        cRow->addWidget(m_cA);
        cv->addLayout(cRow);
        root->addWidget(m_confirm);

        connect(m_primary, &QPushButton::clicked, this, [this]() { m_panel->onPrimary(m_key); });
        connect(m_aux, &QPushButton::clicked, this, [this]() { m_panel->onAux(m_key); });
        connect(m_cA, &QPushButton::clicked, this, [this]() { m_panel->onConfirm(m_key, 0); });
        connect(m_cB, &QPushButton::clicked, this, [this]() { m_panel->onConfirm(m_key, 1); });
        connect(m_cC, &QPushButton::clicked, this, [this]() { m_panel->onConfirm(m_key, 2); });
        connect(m_noRemind, &QCheckBox::toggled, this,
                [this](bool on) { m_panel->setNoRemind(m_key, on); });
        connect(this, &QWidget::customContextMenuRequested, this,
                [this](const QPoint &pos) { m_panel->onMore(m_key, mapToGlobal(pos)); });
    }

    bool noRemindChecked() const
    {
        return m_noRemind->isChecked();
    }

    void apply(const UrlPanel::RowInfo &info)
    {
        if (property("selected").toBool() != info.selected)
        {
            setProperty("selected", info.selected);
            repolish(this);
        }

        m_thumb->setPixmap(roundedThumb(info.thumb, 52));

        m_name->setFullText(info.name);
        m_name->setToolTip(info.name);
        m_name->setCursor(info.mouseOpen ? Qt::PointingHandCursor : Qt::ArrowCursor);
        m_thumb->setCursor(info.mouseOpen ? Qt::PointingHandCursor : Qt::ArrowCursor);

        m_badge->setVisible(!info.badge.isEmpty());
        m_badge->setText(info.badge);
        if (m_badge->property("accent").toBool() != info.badgeAccent)
        {
            m_badge->setProperty("accent", info.badgeAccent);
            repolish(m_badge);
        }

        m_meta->setVisible(!info.meta.isEmpty());
        m_meta->setText(info.meta);

        m_line->setVisible(!info.status.isEmpty());
        m_line->setText(info.status);
        m_line->setProperty("tone", statusToneName(info.statusTone));
        repolish(m_line);
        m_line->setToolTip(info.statusTip.isEmpty() ? info.status : info.statusTip);

        m_aux->setVisible(!info.aux.isEmpty());
        m_aux->setText(info.aux);

        m_bar->setVisible(info.progressVisible);
        if (info.progressVisible)
        {
            if (info.progressIndeterminate)
            {
                m_bar->setRange(0, 0);
            }
            else
            {
                m_bar->setRange(0, 100);
                m_bar->setValue(qBound(0, info.progress, 100));
            }
        }

        m_primary->setVisible(!info.primary.isEmpty());
        m_primary->setText(info.primary);
        m_primary->setEnabled(info.primaryEnabled);
        if (m_primary->property("accent").toBool() != info.primaryAccent)
        {
            m_primary->setProperty("accent", info.primaryAccent);
            repolish(m_primary);
        }
        m_primary->setToolTip(info.primaryTip);

        m_confirm->setVisible(info.showConfirm);
        if (info.showConfirm)
        {
            m_confirmText->setText(info.confirmText);
            m_cA->setVisible(!info.confirmA.isEmpty());
            m_cA->setText(info.confirmA);
            m_cB->setVisible(!info.confirmB.isEmpty());
            m_cB->setText(info.confirmB);
            m_cC->setVisible(!info.confirmC.isEmpty());
            m_cC->setText(info.confirmC);
            m_noRemind->setVisible(info.showNoRemind);
            const QSignalBlocker b(m_noRemind);
            m_noRemind->setChecked(info.noRemindChecked);
        }
        m_mouseOpen = info.mouseOpen;
        updateGeometry();
    }

protected:
    bool hasHeightForWidth() const override
    {
        return true;
    }
    int heightForWidth(int w) const override
    {
        const int avail = qMax(120, w);
        if (QLayout *lay = layout())
        {
            const int h = lay->heightForWidth(avail);
            if (h > 0)
                return h;
            return lay->sizeHint().height();
        }
        return QFrame::heightForWidth(avail);
    }
    QSize sizeHint() const override
    {
        const int w = width() > 0 ? width() : 300;
        return QSize(QFrame::sizeHint().width(), heightForWidth(w));
    }
    QSize minimumSizeHint() const override
    {
        const int w = width() > 0 ? width() : 300;
        return QSize(0, heightForWidth(w));
    }

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (m_mouseOpen && event->type() == QEvent::MouseButtonRelease)
        {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton)
            {
                m_panel->onOpenRow(m_key);
                return true;
            }
        }
        return QFrame::eventFilter(watched, event);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton)
            m_panel->onSelect(m_key);
        QFrame::mousePressEvent(event);
    }

private:
    const QString m_key;
    UrlPanel *m_panel = nullptr;
    bool m_mouseOpen = false;
    QLabel *m_thumb = nullptr;
    ElidedLabel *m_name = nullptr;
    QLabel *m_badge = nullptr;
    QLabel *m_meta = nullptr;
    QLabel *m_line = nullptr;
    QPushButton *m_aux = nullptr;
    QPushButton *m_primary = nullptr;
    QProgressBar *m_bar = nullptr;
    QFrame *m_confirm = nullptr;
    QLabel *m_confirmText = nullptr;
    QCheckBox *m_noRemind = nullptr;
    QPushButton *m_cA = nullptr;
    QPushButton *m_cB = nullptr;
    QPushButton *m_cC = nullptr;
};

// ---------------------------------------------------------------------------
// UrlPanel
// ---------------------------------------------------------------------------

UrlPanel::UrlPanel(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("urlPanel"));
    // QWidget 子类默认不绘制样式表背景，不设这个属性 QWidget#urlPanel 的 background 不生效，
    // 会露出 QDockWidget 的灰底，压低文字对比度；启用后由 QSS 统一控制底色
    setAttribute(Qt::WA_StyledBackground, true);
    buildUi();

    auto &svc = ShareService::instance();
    connect(&svc, &ShareService::recordsChanged, this, &UrlPanel::onRecordsChanged);
    connect(&svc, &ShareService::serverStateChanged, this,
            [this]()
            {
                updateServiceStatus();
                rebuildRows();
                updateDetail();
                updateFolderCard();
            });
    if (theme::Notifier *n = theme::notifier())
    {
        connect(n, &theme::Notifier::changed, this,
                [this]()
                {
                    updateServiceStatus();
                    updateDetail();
                    for (const QString &k : m_rowOrder)
                        applyRowInfo(k);
                });
    }
    updateServiceStatus();
    rebuildRows();
    updateDetail();
}

UrlPanel::~UrlPanel()
{
    // 本面板不拥有服务里的记录；只清理自己的临时对象
    for (RemoteItem *r : m_remotes)
    {
        if (r->loader)
        {
            r->loader->disconnect(this);
            r->loader->cancel();
            r->loader->deleteLater();
        }
        delete r;
    }
    m_remotes.clear();
    for (Job *j : m_jobs)
    {
        if (j->timer)
        {
            j->timer->stop();
            j->timer->deleteLater();
        }
        delete j;
    }
    m_jobs.clear();
    qDeleteAll(m_failures);
    m_failures.clear();
    qDeleteAll(m_confirms);
    m_confirms.clear();
}

void UrlPanel::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 14, 12);
    root->setSpacing(0);

    // ① 服务状态：状态点 + 文案 + 设置；地址与隐私说明收进悬停提示
    auto *top = new QHBoxLayout();
    top->setSpacing(8);
    m_serviceStatus = new QLabel(this);
    m_serviceStatus->setObjectName(QStringLiteral("urlServiceStatus"));
    m_serviceStatus->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    top->addWidget(m_serviceStatus, 1);
    // 「设置」与「加载」两个按钮统一尺寸并共用右对齐列，视觉上成一对
    const QSize actionBtnSize(66, 30);
    m_settingsBtn = new QPushButton(QStringLiteral("设置"), this);
    m_settingsBtn->setObjectName(QStringLiteral("urlSettingsBtn"));
    m_settingsBtn->setFocusPolicy(Qt::NoFocus);
    m_settingsBtn->setCursor(Qt::PointingHandCursor);
    m_settingsBtn->setFixedSize(actionBtnSize);
    top->addWidget(m_settingsBtn);
    root->addLayout(top);
    root->addSpacing(12);

    // ② 输入区：不要小标题；提示只在需要时出现
    auto *inputRow = new QHBoxLayout();
    inputRow->setSpacing(8);
    m_input = new QLineEdit(this);
    m_input->setObjectName(QStringLiteral("urlInput"));
    m_input->setPlaceholderText(QStringLiteral("粘贴图片 URL（https://…）"));
    m_input->setClearButtonEnabled(true);
    m_input->setAcceptDrops(false);
    m_input->setFixedHeight(30);
    inputRow->addWidget(m_input, 1);
    m_loadBtn = new QPushButton(QStringLiteral("加载"), this);
    m_loadBtn->setObjectName(QStringLiteral("urlLoadBtn"));
    m_loadBtn->setToolTip(QStringLiteral("加载这个地址的图片（回车）"));
    m_loadBtn->setFocusPolicy(Qt::NoFocus);
    m_loadBtn->setCursor(Qt::PointingHandCursor);
    m_loadBtn->setFixedSize(actionBtnSize);
    m_loadBtn->setEnabled(false);
    inputRow->addWidget(m_loadBtn);
    root->addLayout(inputRow);

    m_inputHint = new QLabel(this);
    m_inputHint->setObjectName(QStringLiteral("urlInputHint"));
    m_inputHint->setWordWrap(true);
    m_inputHint->setVisible(false);
    root->addWidget(m_inputHint);
    root->addSpacing(14);

    // ②-b 整个文件夹分享卡片：一个根链接，按相对路径访问文件夹内任意图片
    m_folderCard = new QFrame(this);
    m_folderCard->setObjectName(QStringLiteral("urlFolderCard"));
    auto *fv = new QVBoxLayout(m_folderCard);
    fv->setContentsMargins(12, 10, 12, 10);
    fv->setSpacing(8);

    auto *fhead = new QHBoxLayout();
    fhead->setSpacing(4);
    m_folderTitle = new QLabel(m_folderCard);
    m_folderTitle->setObjectName(QStringLiteral("urlFolderTitle"));
    m_folderTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_folderTitle->setWordWrap(true);
    fhead->addWidget(m_folderTitle, 1);
    m_folderIndexBtn = new QPushButton(QStringLiteral("目录页"), m_folderCard);
    m_folderIndexBtn->setObjectName(QStringLiteral("urlFolderIndexBtn"));
    m_folderIndexBtn->setFocusPolicy(Qt::NoFocus);
    m_folderIndexBtn->setCursor(Qt::PointingHandCursor);
    fhead->addWidget(m_folderIndexBtn);
    m_folderGenBtn = new QPushButton(QStringLiteral("生成链接"), m_folderCard);
    m_folderGenBtn->setObjectName(QStringLiteral("urlFolderGenBtn"));
    m_folderGenBtn->setFocusPolicy(Qt::NoFocus);
    m_folderGenBtn->setCursor(Qt::PointingHandCursor);
    fhead->addWidget(m_folderGenBtn);
    m_folderRevokeBtn = new QPushButton(QStringLiteral("撤销"), m_folderCard);
    m_folderRevokeBtn->setObjectName(QStringLiteral("urlFolderRevokeBtn"));
    m_folderRevokeBtn->setFocusPolicy(Qt::NoFocus);
    m_folderRevokeBtn->setCursor(Qt::PointingHandCursor);
    fhead->addWidget(m_folderRevokeBtn);
    fv->addLayout(fhead);

    m_folderMeta = new QLabel(m_folderCard);
    m_folderMeta->setObjectName(QStringLiteral("urlFolderMeta"));
    m_folderMeta->setWordWrap(true);
    fv->addWidget(m_folderMeta);

    auto *fLinkBox = new QFrame(m_folderCard);
    fLinkBox->setObjectName(QStringLiteral("urlFolderLinkBox"));
    auto *fboxRow = new QHBoxLayout(fLinkBox);
    fboxRow->setContentsMargins(4, 3, 4, 3);
    fboxRow->setSpacing(4);
    m_folderUrl = new QLineEdit(fLinkBox);
    m_folderUrl->setObjectName(QStringLiteral("urlFolderEdit"));
    m_folderUrl->setReadOnly(true);
    m_folderUrl->setFrame(false);
    m_folderUrl->setFixedHeight(28);
    fboxRow->addWidget(m_folderUrl, 1);
    m_folderCopyBtn = new QPushButton(fLinkBox);
    m_folderCopyBtn->setObjectName(QStringLiteral("urlFolderCopy"));
    m_folderCopyBtn->setFixedSize(34, 28);
    m_folderCopyBtn->setIconSize(QSize(14, 14));
    m_folderCopyBtn->setToolTip(QStringLiteral("复制当前图片的链接"));
    m_folderCopyBtn->setCursor(Qt::PointingHandCursor);
    m_folderCopyBtn->setFocusPolicy(Qt::NoFocus);
    fboxRow->addWidget(m_folderCopyBtn);
    fv->addWidget(fLinkBox);

    m_folderHint = new QLabel(m_folderCard);
    m_folderHint->setObjectName(QStringLiteral("urlDetailMeta"));
    m_folderHint->setWordWrap(true);
    fv->addWidget(m_folderHint);
    root->addWidget(m_folderCard);
    root->addSpacing(10);

    // ③ 列表标题
    auto *listHead = new QHBoxLayout();
    listHead->setSpacing(6);
    m_listTitle = new QLabel(QStringLiteral("图片"), this);
    m_listTitle->setObjectName(QStringLiteral("urlListTitle"));
    listHead->addWidget(m_listTitle);
    listHead->addStretch(1);
    m_listCount = new QLabel(this);
    m_listCount->setObjectName(QStringLiteral("urlListCount"));
    listHead->addWidget(m_listCount);
    root->addLayout(listHead);
    root->addSpacing(8);

    m_scroll = new UrlListScroll(this);
    m_scroll->setObjectName(QStringLiteral("urlScroll"));
    m_listHost = new QFrame(m_scroll);
    m_listHost->setObjectName(QStringLiteral("urlList"));
    m_listLayout = new QVBoxLayout(m_listHost);
    m_listLayout->setContentsMargins(0, 0, 0, 0);
    m_listLayout->setSpacing(0);
    m_scroll->setWidget(m_listHost);
    // 拉伸系数 1：列表占据列表头与底部详情卡之间的全部剩余空间，
    // 内容少时卡片内部下方留白，而不是面板中间空一大块
    root->addWidget(m_scroll, 1);

    m_emptyState = new QFrame(this);
    m_emptyState->setObjectName(QStringLiteral("urlEmpty"));
    auto *ev = new QVBoxLayout(m_emptyState);
    ev->setContentsMargins(8, 36, 8, 28);
    ev->setSpacing(8);
    ev->addStretch(1);
    auto *emptyIcon = new QLabel(m_emptyState);
    emptyIcon->setAlignment(Qt::AlignCenter);
    emptyIcon->setPixmap(icons::pixmap(QStringLiteral("imageurl"), 30, theme::textFaint()));
    ev->addWidget(emptyIcon);
    auto *emptyTitle = new QLabel(QStringLiteral("还没有可分享的图片"), m_emptyState);
    emptyTitle->setObjectName(QStringLiteral("urlEmptyTitle"));
    emptyTitle->setAlignment(Qt::AlignCenter);
    ev->addWidget(emptyTitle);
    auto *emptyHint =
        new QLabel(QStringLiteral("在软件中打开一张图片，或在上方粘贴图片 URL 加载"), m_emptyState);
    emptyHint->setProperty("role", QStringLiteral("hint"));
    emptyHint->setAlignment(Qt::AlignCenter);
    emptyHint->setWordWrap(true);
    ev->addWidget(emptyHint);
    m_emptyOpenBtn = new QPushButton(QStringLiteral("打开图片…"), m_emptyState);
    m_emptyOpenBtn->setProperty("compact", true);
    m_emptyOpenBtn->setFocusPolicy(Qt::NoFocus);
    m_emptyOpenBtn->setCursor(Qt::PointingHandCursor);
    auto *btnWrap = new QHBoxLayout();
    btnWrap->addStretch(1);
    btnWrap->addWidget(m_emptyOpenBtn);
    btnWrap->addStretch(1);
    ev->addLayout(btnWrap);
    ev->addStretch(1);
    root->addWidget(m_emptyState, 1);

    // 列表 / 空状态与详情卡之间的最小间距；详情卡固定在面板底部
    root->addSpacing(10);

    // ④ 链接详情：无小标题；复制图标收进地址框；重新生成 / 撤销降为文字按钮
    m_detail = new QFrame(this);
    m_detail->setObjectName(QStringLiteral("urlDetail"));
    m_detail->setContextMenuPolicy(Qt::CustomContextMenu);
    auto *dv = new QVBoxLayout(m_detail);
    dv->setContentsMargins(12, 10, 12, 10);
    dv->setSpacing(8);

    auto *linkBox = new QFrame(m_detail);
    linkBox->setObjectName(QStringLiteral("urlLinkBox"));
    auto *boxRow = new QHBoxLayout(linkBox);
    boxRow->setContentsMargins(4, 3, 4, 3);
    boxRow->setSpacing(4);
    m_detailUrl = new QLineEdit(linkBox);
    m_detailUrl->setObjectName(QStringLiteral("urlLinkEdit"));
    m_detailUrl->setReadOnly(true);
    m_detailUrl->setFrame(false);
    m_detailUrl->setFixedHeight(28);
    boxRow->addWidget(m_detailUrl, 1);
    m_detailCopy = new QPushButton(linkBox);
    m_detailCopy->setObjectName(QStringLiteral("urlDetailCopy"));
    m_detailCopy->setFixedSize(34, 28);
    m_detailCopy->setIconSize(QSize(14, 14));
    m_detailCopy->setToolTip(QStringLiteral("复制链接"));
    m_detailCopy->setCursor(Qt::PointingHandCursor);
    m_detailCopy->setFocusPolicy(Qt::NoFocus);
    boxRow->addWidget(m_detailCopy);
    dv->addWidget(linkBox);

    m_detailMeta = new QLabel(m_detail);
    m_detailMeta->setObjectName(QStringLiteral("urlDetailMeta"));
    m_detailMeta->setWordWrap(true);
    dv->addWidget(m_detailMeta);

    auto *dbtns = new QHBoxLayout();
    dbtns->setSpacing(4);
    dbtns->addStretch(1);
    m_detailRegen = new QPushButton(QStringLiteral("重新生成…"), m_detail);
    m_detailRegen->setObjectName(QStringLiteral("urlDetailRegen"));
    m_detailRegen->setFocusPolicy(Qt::NoFocus);
    m_detailRegen->setCursor(Qt::PointingHandCursor);
    dbtns->addWidget(m_detailRegen);
    m_detailRevoke = new QPushButton(QStringLiteral("撤销"), m_detail);
    m_detailRevoke->setObjectName(QStringLiteral("urlDetailRevoke"));
    m_detailRevoke->setToolTip(QStringLiteral("让这条链接立即失效，无法恢复"));
    m_detailRevoke->setFocusPolicy(Qt::NoFocus);
    m_detailRevoke->setCursor(Qt::PointingHandCursor);
    dbtns->addWidget(m_detailRevoke);
    dv->addLayout(dbtns);
    root->addWidget(m_detail);

    // —— 接线 ——
    connect(m_settingsBtn, &QPushButton::clicked, this, &UrlPanel::settingsRequested);
    connect(m_emptyOpenBtn, &QPushButton::clicked, this, &UrlPanel::openImageFileRequested);
    connect(m_input, &QLineEdit::textChanged, this, &UrlPanel::onInputChanged);
    connect(m_input, &QLineEdit::returnPressed, this, &UrlPanel::onLoadClicked);
    connect(m_loadBtn, &QPushButton::clicked, this, &UrlPanel::onLoadClicked);
    connect(m_detailCopy, &QPushButton::clicked, this, &UrlPanel::onDetailCopy);
    connect(m_detailRevoke, &QPushButton::clicked, this, &UrlPanel::onDetailRevoke);
    connect(m_detailRegen, &QPushButton::clicked, this, &UrlPanel::onDetailRegen);
    connect(m_folderGenBtn, &QPushButton::clicked, this, &UrlPanel::onFolderGenerate);
    connect(m_folderCopyBtn, &QPushButton::clicked, this, &UrlPanel::onFolderCopy);
    connect(m_folderRevokeBtn, &QPushButton::clicked, this, &UrlPanel::onFolderRevoke);
    connect(m_folderIndexBtn, &QPushButton::clicked, this, &UrlPanel::onFolderIndex);
    connect(m_detail, &QWidget::customContextMenuRequested, this,
            [this](const QPoint &pos)
            {
                if (!m_selectedKey.isEmpty())
                    onMore(m_selectedKey, m_detail->mapToGlobal(pos));
            });
}

void UrlPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    // 面板真正显示出来才启动本机分享服务，避免一开软件就监听端口 / 弹防火墙
    if (!m_activated)
    {
        m_activated = true;
        activate(false);
    }
}

void UrlPanel::activate(bool focusInput)
{
    auto &svc = ShareService::instance();
    svc.reloadConfig();
    // 设置页总开关关掉后，激活面板不再自动拉起服务；生成链接时会自动重新打开
    if (svc.serviceEnabled())
        svc.ensureServerStarted();
    updateServiceStatus();
    rebuildRows();
    updateDetail();
    updateFolderCard();
    if (focusInput)
    {
        m_input->setFocus(Qt::OtherFocusReason);
        m_input->selectAll();
    }
}

void UrlPanel::deactivate()
{
    auto &svc = ShareService::instance();
    if (!svc.serverRunning())
        return;
    // 还有有效链接就保持服务，避免把已发出去的链接弄失效
    if (svc.hasActiveRecords())
        return;
    svc.stopServer();
    updateServiceStatus();
}

void UrlPanel::refreshFromSettings()
{
    updateServiceStatus();
    rebuildRows();
    updateDetail();
    updateFolderCard();
}

// ---------------------------------------------------------------------------
// 模型辅助
// ---------------------------------------------------------------------------

QString UrlPanel::canonicalPath(const QString &path) const
{
    const QFileInfo fi(path);
    const QString c = fi.canonicalFilePath();
    return c.isEmpty() ? fi.absoluteFilePath() : c;
}

QString UrlPanel::remoteKey(const RemoteItem *r) const
{
    return QStringLiteral("url:") + r->normalized;
}

QString UrlPanel::currentKey() const
{
    if (m_currentPath.isEmpty())
        return QString();
    for (RemoteItem *r : m_remotes)
    {
        if (r->load == 1 && r->tempPath == m_currentPath)
            return remoteKey(r);
    }
    return QStringLiteral("local:") + canonicalPath(m_currentPath);
}

UrlPanel::RemoteItem *UrlPanel::remoteByKey(const QString &key) const
{
    for (RemoteItem *r : m_remotes)
    {
        if (remoteKey(r) == key)
            return r;
    }
    return nullptr;
}

UrlPanel::RemoteItem *UrlPanel::remoteByTempPath(const QString &path) const
{
    for (RemoteItem *r : m_remotes)
    {
        if (r->load == 1 && r->tempPath == path)
            return r;
    }
    return nullptr;
}

UrlPanel::RemoteItem *UrlPanel::remoteByUrl(const QString &normalized) const
{
    for (RemoteItem *r : m_remotes)
    {
        if (r->normalized == normalized)
            return r;
    }
    return nullptr;
}

UrlPanel::RemoteItem *UrlPanel::remoteByToken(quint64 token) const
{
    for (RemoteItem *r : m_remotes)
    {
        if (r->token == token)
            return r;
    }
    return nullptr;
}

ShareRecord *UrlPanel::primaryRecord(const QString &key, qint64 now) const
{
    const QVector<ShareRecord *> recs = ShareService::instance().recordsForSource(key);
    for (ShareRecord *r : recs)
    {
        if (ShareService::isActive(r, now))
            return r;
    }
    return recs.isEmpty() ? nullptr : recs.first();
}

bool UrlPanel::hasActiveRecord(const QString &key, qint64 now) const
{
    ShareRecord *r = primaryRecord(key, now);
    return r && ShareService::isActive(r, now);
}

void UrlPanel::pruneOrphans()
{
    auto &svc = ShareService::instance();
    const QString ck = currentKey();
    const QStringList fkeys = m_failures.keys();
    for (const QString &k : fkeys)
    {
        const bool exists =
            (k == ck) || remoteByKey(k) || !svc.recordsForSource(k).isEmpty() || m_jobs.contains(k);
        if (!exists)
        {
            delete m_failures.take(k);
            m_gpsDecision.remove(k);
        }
    }
    const QStringList ckeys = m_confirms.keys();
    for (const QString &k : ckeys)
    {
        const bool exists = (k == ck) || remoteByKey(k) || !svc.recordsForSource(k).isEmpty() ||
                            m_jobs.contains(k) || m_failures.contains(k);
        if (!exists)
            clearConfirm(k);
    }
}

void UrlPanel::validateRemotes()
{
    for (RemoteItem *r : m_remotes)
    {
        if (r->load == 1 && (r->tempPath.isEmpty() || !QFileInfo::exists(r->tempPath)))
        {
            r->load = 2;
            r->error = QStringLiteral("临时图片已被移除，请重新加载");
            r->errorCategory = QStringLiteral("decode");
            r->tempPath.clear();
            r->thumb = QImage();
        }
    }
}

QStringList UrlPanel::computeRowKeys()
{
    pruneOrphans();
    validateRemotes();
    QStringList keys;
    const QString ck = currentKey();
    if (!ck.isEmpty())
        keys << ck;
    for (RemoteItem *r : m_remotes)
    {
        const QString k = remoteKey(r);
        if (!keys.contains(k))
            keys << k;
    }
    auto &svc = ShareService::instance();
    for (ShareRecord *rec : svc.records())
    {
        if (!keys.contains(rec->sourceKey))
            keys << rec->sourceKey;
    }
    for (auto it = m_jobs.constBegin(); it != m_jobs.constEnd(); ++it)
        if (!keys.contains(it.key()))
            keys << it.key();
    for (auto it = m_failures.constBegin(); it != m_failures.constEnd(); ++it)
        if (!keys.contains(it.key()))
            keys << it.key();
    for (auto it = m_confirms.constBegin(); it != m_confirms.constEnd(); ++it)
        if (!keys.contains(it.key()))
            keys << it.key();
    return keys;
}

QStringList UrlPanel::rowKeys() const
{
    // 供测试/外部查询：与列表当前展示顺序一致
    QStringList keys;
    const QString ck = currentKey();
    if (!ck.isEmpty())
        keys << ck;
    for (RemoteItem *r : m_remotes)
    {
        const QString k = remoteKey(r);
        if (!keys.contains(k))
            keys << k;
    }
    for (ShareRecord *rec : ShareService::instance().records())
    {
        if (!keys.contains(rec->sourceKey))
            keys << rec->sourceKey;
    }
    for (auto it = m_jobs.constBegin(); it != m_jobs.constEnd(); ++it)
        if (!keys.contains(it.key()))
            keys << it.key();
    return keys;
}

QString UrlPanel::sessionLabel(const RemoteItem *r) const
{
    return QStringLiteral("链接图片 · %1")
        .arg(r->name.isEmpty() ? QStringLiteral("图片") : r->name);
}

bool UrlPanel::resolveSource(const QString &key, QByteArray *bytes, QString *name, QImage *thumb,
                             int *width, int *height, QString *sourcePath, QString *sourceUrl,
                             QString *error) const
{
    auto readFile = [&](const QString &path, QString *why) -> bool
    {
        if (path.isEmpty() || !QFileInfo::exists(path))
        {
            *why = QStringLiteral("找不到原图文件，无法生成");
            return false;
        }
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
        {
            *why = QStringLiteral("无法读取原图文件，请检查文件权限");
            return false;
        }
        *bytes = f.readAll();
        if (bytes->isEmpty())
        {
            *why = QStringLiteral("原图文件是空的，无法生成");
            return false;
        }
        return true;
    };

    if (RemoteItem *rm = remoteByKey(key))
    {
        if (rm->load != 1)
        {
            *error = QStringLiteral("图片还未加载完成，请稍候再试");
            return false;
        }
        QString why;
        if (!readFile(rm->tempPath, &why))
        {
            *error = QStringLiteral("原图已不在本地，请重新加载该链接");
            return false;
        }
        *name = rm->name;
        *thumb = rm->thumb;
        *width = rm->width;
        *height = rm->height;
        *sourcePath = rm->tempPath;
        *sourceUrl = rm->url;
        return true;
    }
    if (key == currentKey() && !m_currentPath.isEmpty())
    {
        QString why;
        if (!readFile(m_currentPath, &why))
        {
            *error = why;
            return false;
        }
        *name = m_currentName.isEmpty() ? QFileInfo(m_currentPath).fileName() : m_currentName;
        *thumb = m_currentThumb;
        *width = m_currentW;
        *height = m_currentH;
        *sourcePath = m_currentPath;
        sourceUrl->clear();
        return true;
    }
    // 历史 / 非当前记录：优先用最近一条还带原图路径的记录
    ShareRecord *src = nullptr;
    for (ShareRecord *r : ShareService::instance().recordsForSource(key))
    {
        if (!r->sourcePath.isEmpty() && QFileInfo::exists(r->sourcePath))
        {
            src = r;
            break;
        }
    }
    if (!src)
    {
        *error = QStringLiteral("找不到原图，请重新打开图片后再生成");
        return false;
    }
    QString why;
    if (!readFile(src->sourcePath, &why))
    {
        *error = why;
        return false;
    }
    *name = src->name;
    *thumb = src->thumb;
    *width = src->width;
    *height = src->height;
    *sourcePath = src->sourcePath;
    *sourceUrl = src->sourceUrl;
    return true;
}

void UrlPanel::expireSelectionIfNeeded()
{
    if (m_selectedKey.isEmpty())
        return;
    const QStringList keys = computeRowKeys();
    if (!keys.contains(m_selectedKey))
        m_selectedKey = currentKey();
}

// ---------------------------------------------------------------------------
// 行渲染
// ---------------------------------------------------------------------------

UrlPanel::RowInfo UrlPanel::makeRowInfo(const QString &key) const
{
    RowInfo info;
    info.key = key;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const Settings st = loadSettings();
    auto &svc = ShareService::instance();
    const QString ck = currentKey();
    const bool isCurrent = (key == ck);
    info.selected = (key == m_selectedKey);

    RemoteItem *rm = remoteByKey(key);
    const QVector<ShareRecord *> recs = svc.recordsForSource(key);
    ShareRecord *rec = nullptr;
    for (ShareRecord *r : recs)
    {
        if (ShareService::isActive(r, now))
        {
            rec = r;
            break;
        }
    }
    if (!rec && !recs.isEmpty())
        rec = recs.first();
    const bool recActive = rec && ShareService::isActive(rec, now);
    const Job *job = m_jobs.value(key, nullptr);
    const Failure *fail = m_failures.value(key, nullptr);

    // —— 名称 / 缩略图 / 第二行 meta / 徽标 ——
    QString baseMeta;
    qint64 knownBytes = 0;
    if (rm)
    {
        info.name = rm->name.isEmpty() ? QStringLiteral("链接图片") : rm->name;
        info.thumb = rm->thumb;
        const QString host = QUrl(rm->url).host();
        if (rm->load == 1)
        {
            if (isCurrent)
                baseMeta = QStringLiteral("%1×%2 · %3")
                               .arg(rm->width)
                               .arg(rm->height)
                               .arg(urlshare::humanBytes(rm->bytes));
            else
                baseMeta = QStringLiteral("来自链接 · %1×%2").arg(rm->width).arg(rm->height);
            knownBytes = rm->bytes;
            info.mouseOpen = !isCurrent;
        }
        else
        {
            baseMeta =
                QStringLiteral("来自 %1").arg(host.isEmpty() ? QStringLiteral("链接") : host);
        }
        if (isCurrent)
        {
            info.badge = QStringLiteral("当前");
            info.badgeAccent = true;
        }
    }
    else if (isCurrent)
    {
        info.name = m_currentName.isEmpty() ? QFileInfo(m_currentPath).fileName() : m_currentName;
        info.thumb = m_currentThumb;
        info.badge = QStringLiteral("当前");
        info.badgeAccent = true;
        if (m_currentW > 0)
        {
            baseMeta = QStringLiteral("%1×%2 · %3")
                           .arg(m_currentW)
                           .arg(m_currentH)
                           .arg(urlshare::humanBytes(m_currentBytes));
        }
        knownBytes = m_currentBytes;
    }
    else if (rec)
    {
        info.name = rec->name;
        info.thumb = rec->thumb;
        info.badge = QStringLiteral("历史");
        baseMeta = QStringLiteral("%1×%2 · %3")
                       .arg(rec->width)
                       .arg(rec->height)
                       .arg(urlshare::humanBytes(rec->sizeBytes));
        knownBytes = rec->sizeBytes;
    }
    else
    {
        info.name = QStringLiteral("图片");
    }
    info.meta = baseMeta;

    auto attachConfirm = [&](RowInfo &i)
    {
        const Confirm *cf = m_confirms.value(key, nullptr);
        if (!cf)
            return;
        i.showConfirm = true;
        i.confirmType = cf->type;
        i.confirmText = cf->text;
        i.confirmA = cf->a;
        i.confirmB = cf->b;
        i.confirmC = cf->c;
        i.showNoRemind = cf->showNoRemind;
        i.noRemindChecked = cf->noRemindChecked;
        if (UrlRowWidget *w = m_rows.value(key, nullptr))
            i.noRemindChecked = w->noRemindChecked();
    };
    auto finish = [&](RowInfo &i)
    {
        attachConfirm(i);
        return i;
    };

    // —— 远程加载状态优先 ——
    if (rm && rm->load == 0)
    {
        info.statusTone = 4;
        info.progressVisible = true;
        info.progressIndeterminate = rm->progress < 0;
        info.progress = qMax(0, rm->progress);
        if (rm->total > 0)
            info.status = QStringLiteral("已下载 %1 / %2")
                              .arg(urlshare::humanBytes(rm->got), urlshare::humanBytes(rm->total));
        else if (rm->got > 0)
            info.status = QStringLiteral("已下载 %1").arg(urlshare::humanBytes(rm->got));
        else
            info.status = QStringLiteral("正在连接…");
        info.primary = QStringLiteral("取消");
        return finish(info);
    }
    if (rm && rm->load == 2)
    {
        info.status = rm->error;
        info.statusTone = 3;
        if (!rm->errorCategory.isEmpty() && rm->errorCategory != QStringLiteral("decode") &&
            rm->errorCategory != QStringLiteral("toolarge"))
        {
            info.aux = QStringLiteral("在浏览器中打开");
            info.auxAction = 2;
        }
        info.primary = QStringLiteral("重试");
        return finish(info);
    }

    const bool serverBad = !svc.serverRunning() && !svc.serverError().isEmpty();
    const bool overLimit = knownBytes > qint64(st.maxSizeMb) * 1024 * 1024;
    auto copyLabel = [&]()
    {
        return (m_copiedKey == key && now < m_copiedUntil) ? QStringLiteral("已复制")
                                                           : QStringLiteral("复制");
    };

    if (job)
    {
        info.statusTone = 4;
        info.progressVisible = true;
        info.progressIndeterminate = true;
        info.primary = QStringLiteral("取消");
        if (job->wasRegen && recActive)
            info.status = QStringLiteral("正在重新生成…（旧链接仍有效）");
        else if (job->stripMeta)
            info.status = QStringLiteral("正在移除位置信息…");
        else
            info.status = QStringLiteral("正在生成链接…");
        return finish(info);
    }

    if (fail && !recActive)
    {
        info.status = fail->message;
        info.statusTone = 3;
        if (fail->needsSettings)
        {
            info.aux = QStringLiteral("去设置");
            info.auxAction = 1;
        }
        info.primary = QStringLiteral("重试");
        return finish(info);
    }

    if (rec)
    {
        if (rec->revoked)
        {
            info.status = QStringLiteral("已撤销 · 链接已失效");
            info.statusTone = 0;
            info.primary = QStringLiteral("重新生成");
        }
        else if (now >= rec->expiresAt)
        {
            info.status = QStringLiteral("已过期 · %1 失效").arg(fmtExpiry(rec->expiresAt));
            info.statusTone = 0;
            info.primary = QStringLiteral("重新生成");
        }
        else
        {
            const qint64 remain = rec->expiresAt - now;
            const bool soon = remain < 5 * 60 * 1000;
            if (svc.serverRunning())
            {
                info.status = QStringLiteral("● 有效 · 剩 %1").arg(remainingShort(remain));
                info.statusTone = soon ? 2 : 1;
            }
            else
            {
                // 记录还在有效期内，但本机服务已停 / 未启动，链接实际打不开，别误导成「有效」
                info.status = QStringLiteral("○ 链接已暂停 · 服务未开启");
                info.statusTone = 2;
                info.statusTip =
                    QStringLiteral("记录尚在有效期内，开启本机分享服务后链接即可恢复访问");
            }
            info.primary = copyLabel();
            info.primaryAccent = true;
            if (fail)
            {
                info.status = QStringLiteral("重新生成失败：%1（旧链接仍有效）").arg(fail->message);
                info.statusTone = 3;
                if (fail->needsSettings)
                {
                    info.aux = QStringLiteral("去设置");
                    info.auxAction = 1;
                }
            }
        }
    }
    else
    {
        info.primary = QStringLiteral("生成链接");
    }

    if (!job && info.primary != QStringLiteral("复制") && info.primary != QStringLiteral("已复制"))
    {
        if (overLimit)
        {
            info.primaryEnabled = false;
            info.status = QStringLiteral("超出 %1 MB 上限，无法生成").arg(st.maxSizeMb);
            info.statusTone = 2;
            info.aux = QStringLiteral("去设置");
            info.auxAction = 1;
            info.primaryTip = QStringLiteral("可在 设置 → 图片 URL 中调整单张大小上限");
        }
        else if (serverBad)
        {
            info.primaryEnabled = false;
            info.status = QStringLiteral("分享服务不可用，请先在设置中处理");
            info.statusTone = 3;
            info.aux = QStringLiteral("去设置");
            info.auxAction = 1;
            info.primaryTip = svc.serverError();
        }
    }
    return finish(info);
}

void UrlPanel::applyRowInfo(const QString &key)
{
    if (UrlRowWidget *w = m_rows.value(key, nullptr))
    {
        w->apply(makeRowInfo(key));
        updateListGeometry();
    }
}

void UrlPanel::updateListGeometry()
{
    if (m_listHost)
        m_listHost->updateGeometry();
    if (m_scroll)
        m_scroll->updateGeometry();
}

void UrlPanel::rebuildRows()
{
    const QStringList keys = computeRowKeys();
    if (keys != m_rowOrder)
    {
        const auto old = m_rows;
        m_rows.clear();
        m_rowOrder.clear();
        // 先移除布局项，再延迟销毁旧行控件
        while (QLayoutItem *it = m_listLayout->takeAt(0))
        {
            if (QWidget *w = it->widget())
            {
                w->hide();
                w->deleteLater();
            }
            delete it;
        }
        Q_UNUSED(old)
        for (int i = 0; i < keys.size(); ++i)
        {
            const QString &k = keys.at(i);
            auto *w = new UrlRowWidget(k, this, i == keys.size() - 1, m_listHost);
            w->setProperty("first", i == 0);
            m_rows.insert(k, w);
            m_rowOrder << k;
            m_listLayout->addWidget(w);
        }
        m_listLayout->addStretch(1);
    }
    // 选中项失效时回到当前行
    if (!m_selectedKey.isEmpty() && !keys.contains(m_selectedKey))
        m_selectedKey = currentKey();
    for (const QString &k : keys)
        applyRowInfo(k);

    const bool empty = keys.isEmpty();
    m_listTitle->setVisible(!empty);
    m_listCount->setVisible(!empty);
    m_listCount->setText(QStringLiteral("%1 张").arg(keys.size()));
    m_scroll->setVisible(!empty);
    m_emptyState->setVisible(empty);
    updateListGeometry();
}

void UrlPanel::selectRow(const QString &key)
{
    if (key.isEmpty())
        return;
    if (m_selectedKey == key)
    {
        updateDetail();
        return;
    }
    const QString old = m_selectedKey;
    m_selectedKey = key;
    if (!old.isEmpty() && m_rows.contains(old))
        applyRowInfo(old);
    if (m_rows.contains(key))
        applyRowInfo(key);
    updateDetail();
}

void UrlPanel::onSelect(const QString &key)
{
    selectRow(key);
}

// ---------------------------------------------------------------------------
// 链接详情
// ---------------------------------------------------------------------------

void UrlPanel::updateDetail()
{
    auto &svc = ShareService::instance();
    const qint64 now = svc.nowMs();
    const QString key = m_selectedKey;
    ShareRecord *rec = nullptr;
    for (ShareRecord *r : svc.recordsForSource(key))
    {
        if (ShareService::isActive(r, now))
        {
            rec = r;
            break;
        }
    }
    if (!rec)
    {
        const QVector<ShareRecord *> recs = svc.recordsForSource(key);
        if (!recs.isEmpty())
            rec = recs.first();
    }
    const bool show = !key.isEmpty() && rec != nullptr;
    m_detail->setVisible(show);
    if (!show)
        return;

    const bool active = ShareService::isActive(rec, now);
    const bool copied = (m_copiedKey == key && now < m_copiedUntil);
    m_detailUrl->setEnabled(active);
    m_detailCopy->setVisible(active);
    m_detailRevoke->setVisible(active);
    m_detailRegen->setVisible(true);
    if (active)
    {
        m_detailUrl->setText(loadSettings().linkStyle == LinkRaw ? rec->url + QStringLiteral("/raw")
                                                                 : rec->url);
        m_detailUrl->setCursorPosition(0);
        m_detailCopy->setIcon(
            icons::pixmap(copied ? QStringLiteral("check") : QStringLiteral("copy"), 14,
                          copied ? theme::success() : theme::accent()));
        m_detailCopy->setToolTip(copied ? QStringLiteral("已复制") : QStringLiteral("复制链接"));
        QString meta =
            QStringLiteral("有效期至 %1 · 剩 %2")
                .arg(fmtExpiry(rec->expiresAt), urlshare::remainingText(rec->expiresAt - now));
        if (!svc.serverRunning())
            meta += QStringLiteral(" · 服务未开启，链接暂不可访问");
        int extra = 0;
        for (ShareRecord *r : svc.recordsForSource(key))
            if (r != rec && ShareService::isActive(r, now))
                ++extra;
        if (extra > 0)
            meta += QStringLiteral(" · 另有 %1 条旧链接有效").arg(extra);
        if (m_jobs.contains(key))
            meta += QStringLiteral(" · 新链接生成成功前，旧链接仍然有效");
        else if (m_failures.contains(key))
            meta += QStringLiteral(" · 重新生成失败：%1").arg(m_failures.value(key)->message);
        m_detailMeta->setText(meta);
        m_detailRegen->setText(QStringLiteral("重新生成…"));
        m_detailRegen->setToolTip(QStringLiteral("重新上传原图，按设置处理旧链接"));
    }
    else
    {
        m_detailCopy->setVisible(false);
        m_detailRevoke->setVisible(false);
        if (rec->revoked)
        {
            m_detailUrl->setText(QStringLiteral("链接已撤销，无法恢复"));
            m_detailMeta->setText(
                QStringLiteral("已撤销的链接永久作废，拿到旧链接的人会看到「链接已失效」。"));
        }
        else
        {
            m_detailUrl->setText(QStringLiteral("链接已于 %1 过期").arg(fmtExpiry(rec->expiresAt)));
            m_detailMeta->setText(
                QStringLiteral("过期链接永久作废，拿到旧链接的人会看到「链接已过期」。"));
        }
        m_detailRegen->setText(QStringLiteral("重新生成"));
        m_detailRegen->setToolTip(QStringLiteral("重新上传原图，生成一条全新的链接"));
    }
    m_detailRegen->setEnabled(!m_jobs.contains(key));
}

void UrlPanel::updateFolderCard()
{
    if (!m_folderCard)
        return;
    const Settings st = loadSettings();
    m_folderCard->setVisible(st.shareMode == ShareFolder);
    if (st.shareMode != ShareFolder)
        return;

    auto &svc = ShareService::instance();
    const qint64 now = svc.nowMs();
    const QString rootCanon = QDir(m_folderRoot).canonicalPath();
    FolderShare *fs = nullptr;
    if (st.linkStyle == LinkRaw)
    {
        // 无令牌直链只对应「最近一次生成的文件夹」，避免面板显示指向别处的链接
        FolderShare *direct = svc.directFolderShare();
        if (direct && direct->rootPath == rootCanon)
            fs = direct;
    }
    else
    {
        for (FolderShare *cand : svc.folderShares())
        {
            if (ShareService::isActiveFolder(cand, now) && cand->rootPath == rootCanon)
            {
                fs = cand;
                break;
            }
        }
    }

    const QString dirName = QFileInfo(m_folderRoot).fileName();
    const bool isRaw = st.linkStyle == LinkRaw;
    m_folderTitle->setText(
        QStringLiteral("文件夹分享 · %1").arg(dirName.isEmpty() ? m_folderRoot : dirName));
    m_folderTitle->setToolTip(m_folderRoot);
    m_folderMeta->setText(
        fs ? QStringLiteral("%1 张 · 剩 %2")
                 .arg(QString::number(m_folderRelPaths.size()), remainingText(fs->expiresAt - now))
           : QStringLiteral("%1 张").arg(QString::number(m_folderRelPaths.size())));

    const bool copied = (m_copiedKey == QStringLiteral("__folder__") && now < m_copiedUntil);
    m_folderCopyBtn->setVisible(fs != nullptr);
    m_folderRevokeBtn->setVisible(fs != nullptr);
    m_folderIndexBtn->setVisible(fs != nullptr);
    m_folderCopyBtn->setIcon(
        icons::pixmap(copied ? QStringLiteral("check") : QStringLiteral("copy"), 14,
                      copied ? theme::success() : theme::accent()));
    m_folderCopyBtn->setToolTip(copied ? QStringLiteral("已复制")
                                       : QStringLiteral("复制当前图片的链接"));
    m_folderGenBtn->setEnabled(!m_folderRelPaths.isEmpty() && !rootCanon.isEmpty());
    m_folderGenBtn->setText(fs ? QStringLiteral("重新生成") : QStringLiteral("生成链接"));

    m_folderHint->setText(isRaw ? QStringLiteral("直链模式 · 无令牌")
                                : QStringLiteral("查看模式 · 带令牌"));
    QString tip =
        isRaw
            ? QStringLiteral("直链模式：链接形如 http://192.168.x.x:49300/a.jpg，不含访问令牌；"
                             "把末尾相对路径换成同文件夹其他图片即可直接下载原图，目录页为 %1。"
                             "仅指向最近一次生成的文件夹分享，撤销或到期后立即失效。")
                  .arg(svc.folderDirectIndexUrl())
            : QStringLiteral("查看模式：链接带访问令牌，打开为带有效期提示的 HTML 查看页；"
                             "把末尾相对路径换成同文件夹其他图片即可访问，目录页可查看全部路径。");
    if (!svc.serverRunning())
        tip += QStringLiteral("\n服务未开启，链接暂不可访问");
    m_folderHint->setToolTip(tip);

    if (!fs)
    {
        m_folderUrl->setText(QStringLiteral("尚未生成文件夹链接"));
        m_folderUrl->setCursorPosition(0);
        return;
    }

    QString rel = QDir(m_folderRoot)
                      .relativeFilePath(m_currentPath)
                      .replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (rel.startsWith(QLatin1Char('/')))
        rel.remove(0, 1);
    if (rel.startsWith(QLatin1String("..")) || !fs->relPaths.contains(rel))
        rel = fs->relPaths.value(0, QString());
    if (rel.isEmpty())
    {
        m_folderUrl->setText(QStringLiteral("尚未生成文件夹链接"));
        return;
    }
    const QString url = st.linkStyle == LinkRaw ? ShareService::folderDirectUrlFor(fs, rel)
                                                : ShareService::folderViewUrlFor(fs, rel);
    m_folderUrl->setText(url);
    m_folderUrl->setCursorPosition(0);
    QString example = rel;
    for (const QString &p : fs->relPaths)
    {
        if (p != rel)
        {
            example = p;
            break;
        }
    }
    tip += QStringLiteral("\n例如另一张图片：%1")
               .arg(isRaw ? ShareService::folderDirectUrlFor(fs, example)
                          : ShareService::folderViewUrlFor(fs, example));
    m_folderHint->setToolTip(tip);
}

void UrlPanel::setFolderContext(const QString &rootPath, const QStringList &relPaths)
{
    m_folderRoot = rootPath;
    m_folderRelPaths = relPaths;
    updateFolderCard();
}

void UrlPanel::onFolderGenerate()
{
    auto &svc = ShareService::instance();
    const QString rootCanon = QDir(m_folderRoot).canonicalPath();
    const qint64 now = svc.nowMs();
    for (FolderShare *fs : svc.folderShares())
        if (ShareService::isActiveFolder(fs, now) && fs->rootPath == rootCanon)
            svc.revokeFolderShare(fs->token);
    QString err;
    FolderShare *fs = svc.createFolderShare(m_folderRoot, m_folderRelPaths, &err);
    if (!fs)
    {
        emit statusMessage(err);
        return;
    }
    updateFolderCard();
    emit statusMessage(
        QStringLiteral("文件夹链接已生成 · 有效期至 %1").arg(fmtExpiry(fs->expiresAt)));
}

void UrlPanel::onFolderCopy()
{
    auto &svc = ShareService::instance();
    const QString url = m_folderUrl->text();
    if (url.isEmpty() || url.startsWith(QStringLiteral("尚未")))
        return;
    QString text = url;
    if (loadSettings().markdownCopy)
    {
        const QString alt = QFileInfo(m_currentPath).completeBaseName();
        text = QStringLiteral("![%1](%2)").arg(alt, url);
    }
    QApplication::clipboard()->setText(text);
    m_copiedKey = QStringLiteral("__folder__");
    m_copiedUntil = svc.nowMs() + 1500;
    updateFolderCard();
    const QString rootCanon = QDir(m_folderRoot).canonicalPath();
    for (FolderShare *fs : svc.folderShares())
        if (ShareService::isActiveFolder(fs, svc.nowMs()) && fs->rootPath == rootCanon)
        {
            emit statusMessage(
                QStringLiteral("链接已复制 · 有效期至 %1").arg(fmtExpiry(fs->expiresAt)));
            break;
        }
    QTimer::singleShot(1550, this, [this]() { updateFolderCard(); });
}

void UrlPanel::onFolderRevoke()
{
    auto &svc = ShareService::instance();
    const QString rootCanon = QDir(m_folderRoot).canonicalPath();
    const qint64 now = svc.nowMs();
    if (loadSettings().linkStyle == LinkRaw)
    {
        FolderShare *direct = svc.directFolderShare();
        if (direct && direct->rootPath == rootCanon && svc.revokeFolderShare(direct->token))
        {
            updateFolderCard();
            emit statusMessage(QStringLiteral("文件夹链接已撤销"));
        }
        return;
    }
    for (FolderShare *fs : svc.folderShares())
        if (ShareService::isActiveFolder(fs, now) && fs->rootPath == rootCanon &&
            svc.revokeFolderShare(fs->token))
        {
            updateFolderCard();
            emit statusMessage(QStringLiteral("文件夹链接已撤销"));
            return;
        }
}

QString UrlPanel::folderIndexUrl() const
{
    auto &svc = ShareService::instance();
    if (loadSettings().linkStyle == LinkRaw)
        return svc.folderDirectIndexUrl();
    const QString rootCanon = QDir(m_folderRoot).canonicalPath();
    const qint64 now = svc.nowMs();
    for (FolderShare *fs : svc.folderShares())
        if (ShareService::isActiveFolder(fs, now) && fs->rootPath == rootCanon)
            return svc.folderIndexUrlFor(fs->token);
    return QString();
}

void UrlPanel::onFolderIndex()
{
    const QString url = folderIndexUrl();
    if (!url.isEmpty())
        QDesktopServices::openUrl(QUrl(url));
}

void UrlPanel::updateServiceStatus()
{
    auto &svc = ShareService::instance();
    if (svc.serverRunning())
    {
        m_serviceStatus->setText(QStringLiteral("● 分享服务运行中"));
        m_serviceStatus->setToolTip(
            QStringLiteral("本机分享地址：%1\n"
                           "拿到链接的人无需登录即可查看；到期或撤销后立即失效。\n"
                           "仅在 ImgLooking 运行期间有效，对方需要能访问这台电脑"
                           "（同一局域网，或已做端口映射）。")
                .arg(svc.baseUrl()));
        m_serviceStatus->setProperty("tone", QStringLiteral("ok"));
        m_settingsBtn->setText(QStringLiteral("设置"));
        m_settingsBtn->setProperty("tone", QString());
        m_settingsBtn->setToolTip(QStringLiteral("打开设置 → 图片 URL"));
    }
    else if (!svc.serverError().isEmpty())
    {
        m_serviceStatus->setText(QStringLiteral("● 分享服务不可用"));
        m_serviceStatus->setToolTip(svc.serverError());
        m_serviceStatus->setProperty("tone", QStringLiteral("bad"));
        m_settingsBtn->setText(QStringLiteral("去处理"));
        m_settingsBtn->setProperty("tone", QStringLiteral("danger"));
        m_settingsBtn->setToolTip(QStringLiteral("打开设置 → 图片 URL 处理分享服务"));
    }
    else if (!svc.serviceEnabled())
    {
        m_serviceStatus->setText(QStringLiteral("○ 服务已关闭 · 在设置中开启"));
        m_serviceStatus->setToolTip(
            QStringLiteral("分享服务已在设置中关闭；生成链接时会自动重新开启"));
        m_serviceStatus->setProperty("tone", QStringLiteral("idle"));
        m_settingsBtn->setText(QStringLiteral("设置"));
        m_settingsBtn->setProperty("tone", QString());
        m_settingsBtn->setToolTip(QStringLiteral("打开设置 → 图片 URL 开启服务"));
    }
    else
    {
        m_serviceStatus->setText(QStringLiteral("○ 服务未启动 · 生成链接时自动开启"));
        m_serviceStatus->setToolTip(QStringLiteral("打开本面板或生成链接时会自动启动本机分享服务"));
        m_serviceStatus->setProperty("tone", QStringLiteral("idle"));
        m_settingsBtn->setText(QStringLiteral("设置"));
        m_settingsBtn->setProperty("tone", QString());
        m_settingsBtn->setToolTip(QStringLiteral("打开设置 → 图片 URL"));
    }
    repolish(m_serviceStatus);
    repolish(m_settingsBtn);
}

void UrlPanel::setInputHint(const QString &text, int tone)
{
    const bool show = !text.isEmpty();
    m_inputHint->setVisible(show);
    if (!show)
    {
        m_inputHint->clear();
        return;
    }
    m_inputHint->setText(text);
    m_inputHint->setProperty("tone", tone == 3   ? QStringLiteral("error")
                                     : tone == 1 ? QStringLiteral("ok")
                                                 : QString());
    repolish(m_inputHint);
}

// ---------------------------------------------------------------------------
// 输入与加载
// ---------------------------------------------------------------------------

void UrlPanel::onInputChanged(const QString &text)
{
    const urlshare::UrlCheckResult r = urlshare::checkUrlInput(text);
    auto setInvalid = [&](bool invalid)
    {
        if (m_input->property("invalid").toBool() == invalid)
            return;
        m_input->setProperty("invalid", invalid);
        repolish(m_input);
    };
    if (text.trimmed().isEmpty())
    {
        m_loadBtn->setEnabled(false);
        setInvalid(false);
        setInputHint(QString(), 0);
        return;
    }
    if (!r.ok)
    {
        m_loadBtn->setEnabled(false);
        setInvalid(true);
        setInputHint(r.error, 3);
        return;
    }
    setInvalid(false);
    if (r.extracted)
    {
        {
            const QSignalBlocker b(m_input);
            m_input->setText(r.normalized);
            m_input->setCursorPosition(0);
        }
        setInputHint(QStringLiteral("已提取链接"), 1);
    }
    else
    {
        setInputHint(QString(), 0);
    }
    m_loadBtn->setEnabled(true);
}

void UrlPanel::onLoadClicked()
{
    const urlshare::UrlCheckResult r = urlshare::checkUrlInput(m_input->text());
    if (!r.ok)
    {
        setInputHint(r.error, 3);
        m_loadBtn->setEnabled(false);
        return;
    }
    RemoteItem *rm = remoteByUrl(r.normalized);
    if (rm)
    {
        const QString key = remoteKey(rm);
        if (rm->load == 0)
        {
            selectRow(key);
            setInputHint(QStringLiteral("该链接正在加载中，已为你选中"), 0);
            return;
        }
        if (rm->load == 1)
        {
            selectRow(key);
            setInputHint(QStringLiteral("该链接已在列表中，已为你选中"), 0);
            statusMessage(QStringLiteral("该链接已在列表中"));
            return;
        }
        // 上次失败：原地重试
        rm->startedFromPath = m_currentPath;
        selectRow(key);
        setInputHint(QString(), 0);
        rebuildRows();
        startLoad(rm);
        return;
    }

    auto *item = new RemoteItem;
    item->url = r.normalized;
    item->normalized = r.normalized;
    item->name = urlshare::fileNameFromResponse(r.normalized, QString());
    item->startedFromPath = m_currentPath;
    item->load = 0;
    m_remotes.prepend(item);
    selectRow(remoteKey(item));
    setInputHint(QString(), 0);
    rebuildRows();
    startLoad(item);
}

void UrlPanel::startLoad(RemoteItem *rm)
{
    if (rm->loader)
    {
        rm->loader->disconnect(this);
        rm->loader->cancel();
        rm->loader->deleteLater();
        rm->loader = nullptr;
    }
    rm->token = ++m_seq;
    rm->load = 0;
    rm->progress = -1;
    rm->got = 0;
    rm->total = 0;
    rm->error.clear();
    rm->errorCategory.clear();
    rm->httpStatus = 0;
    const quint64 token = rm->token;

    auto *ld = new RemoteLoader(this);
    rm->loader = ld;
    connect(ld, &RemoteLoader::progress, this,
            [this, token](qint64 got, qint64 total) { onRemoteProgress(token, got, total); });
    connect(ld, &RemoteLoader::finished, this,
            [this, token](const QByteArray &b, const QString &m, const QString &u, const QString &n)
            { onRemoteFinished(token, b, m, u, n); });
    connect(ld, &RemoteLoader::failed, this,
            [this, token](const QString &msg, const QString &cat, int st)
            { onRemoteFailed(token, msg, cat, st); });
    ld->start(rm->url);
}

void UrlPanel::cancelLoad(RemoteItem *rm)
{
    const QString key = remoteKey(rm);
    const QString url = rm->url;
    if (rm->loader)
    {
        rm->loader->disconnect(this);
        rm->loader->cancel();
        rm->loader->deleteLater();
        rm->loader = nullptr;
    }
    m_remotes.removeAll(rm);
    delete rm;
    if (m_selectedKey == key)
        m_selectedKey = currentKey();
    rebuildRows();
    Q_UNUSED(url)
    statusMessage(QStringLiteral("已取消加载"));
}

void UrlPanel::onRemoteProgress(quint64 token, qint64 got, qint64 total)
{
    RemoteItem *rm = remoteByToken(token);
    if (!rm || rm->load != 0)
        return;
    rm->got = got;
    rm->total = total;
    rm->progress = total > 0 ? int(qMin<qint64>(100, got * 100 / total)) : -1;
    applyRowInfo(remoteKey(rm));
    Q_UNUSED(got)
    Q_UNUSED(total)
}

void UrlPanel::onRemoteFinished(quint64 token, const QByteArray &bytes, const QString &mime,
                                const QString &finalUrl, const QString &name)
{
    RemoteItem *rm = remoteByToken(token);
    if (!rm || rm->load != 0)
        return;
    if (QObject *s = sender())
    {
        s->disconnect(this);
        s->deleteLater();
    }
    rm->loader = nullptr;

    auto failHere = [&](const QString &msg, const QString &cat)
    {
        rm->load = 2;
        rm->error = msg;
        rm->errorCategory = cat;
        selectRow(remoteKey(rm));
        rebuildRows();
        statusMessage(QStringLiteral("加载失败：%1").arg(msg));
    };

    const QString ext = urlshare::extensionForMime(mime);
    if (ext == QLatin1String("img"))
    {
        failHere(QStringLiteral("无法识别这张图片（格式不支持或文件已损坏）"),
                 QStringLiteral("decode"));
        return;
    }
    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(bytes, QCryptographicHash::Sha1).toHex().left(12));
    const QString fileName = QStringLiteral("url-%1.%2").arg(hash, ext);
    QString path;
    QString err;
    if (!clipboard::writeTemp(bytes, fileName, &path, &err))
    {
        failHere(QStringLiteral("无法保存临时图片：%1").arg(err), QStringLiteral("decode"));
        return;
    }
    const LoadedImage li = loadImage(path, nullptr, false);
    if (!li.ok)
    {
        failHere(QStringLiteral("无法识别这张图片（格式不支持或文件已损坏）"),
                 QStringLiteral("decode"));
        return;
    }
    rm->load = 1;
    rm->tempPath = path;
    rm->mime = mime;
    rm->bytes = bytes.size();
    rm->width = li.width;
    rm->height = li.height;
    rm->thumb = li.thumbnail.isNull() ? li.image : li.thumbnail;
    rm->progress = 100;
    rm->error.clear();
    QString dispName = name.trimmed();
    if (dispName.isEmpty())
        dispName =
            urlshare::fileNameFromResponse(finalUrl.isEmpty() ? rm->url : finalUrl, QString());
    if (QFileInfo(dispName).suffix().isEmpty() && !ext.isEmpty())
        dispName += QLatin1Char('.') + ext;
    rm->name = dispName;

    const QString key = remoteKey(rm);
    const urlshare::UrlCheckResult cur = urlshare::checkUrlInput(m_input->text());
    if (cur.ok && cur.normalized == rm->normalized)
    {
        const QSignalBlocker b(m_input);
        m_input->clear();
        setInputHint(QString(), 0);
    }
    m_selectedKey = key;
    rebuildRows();
    updateDetail();

    if (m_currentPath == rm->startedFromPath)
    {
        emit viewTempImageRequested(rm->tempPath, sessionLabel(rm));
        statusMessage(
            QStringLiteral("已加载 %1 · %2×%3").arg(rm->name).arg(rm->width).arg(rm->height));
    }
    else
    {
        statusMessage(QStringLiteral("图片已加载到列表，点击缩略图查看"));
    }
}

void UrlPanel::onRemoteFailed(quint64 token, const QString &message, const QString &category,
                              int httpStatus)
{
    RemoteItem *rm = remoteByToken(token);
    if (!rm || rm->load != 0)
        return;
    if (QObject *s = sender())
    {
        s->disconnect(this);
        s->deleteLater();
    }
    rm->loader = nullptr;
    if (category == QStringLiteral("cancel"))
        return;
    rm->load = 2;
    rm->error = message;
    rm->errorCategory = category;
    rm->httpStatus = httpStatus;
    const QString key = remoteKey(rm);
    rebuildRows();
    selectRow(key);
    statusMessage(QStringLiteral("加载失败：%1").arg(message));
}

void UrlPanel::onOpenRow(const QString &key)
{
    if (key == currentKey())
        return;
    if (RemoteItem *rm = remoteByKey(key))
    {
        if (rm->load == 1 && QFileInfo::exists(rm->tempPath))
        {
            emit viewTempImageRequested(rm->tempPath, sessionLabel(rm));
            return;
        }
        statusMessage(QStringLiteral("图片尚未加载完成或已被移除"));
        return;
    }
    ShareRecord *rec = nullptr;
    for (ShareRecord *r : ShareService::instance().recordsForSource(key))
    {
        if (!r->sourcePath.isEmpty() && QFileInfo::exists(r->sourcePath))
        {
            rec = r;
            break;
        }
    }
    if (!rec)
    {
        statusMessage(QStringLiteral("原图已不在本地，无法查看"));
        return;
    }
    if (clipboard::isTempPath(rec->sourcePath))
        emit viewTempImageRequested(rec->sourcePath,
                                    QStringLiteral("链接图片 · %1").arg(rec->name));
    else
        emit openLocalImageRequested(rec->sourcePath);
}

// ---------------------------------------------------------------------------
// 行操作
// ---------------------------------------------------------------------------

void UrlPanel::onPrimary(const QString &key)
{
    if (RemoteItem *rm = remoteByKey(key))
    {
        if (rm->load == 0)
        {
            cancelLoad(rm);
            return;
        }
        if (rm->load == 2)
        {
            rm->startedFromPath = m_currentPath;
            startLoad(rm);
            applyRowInfo(key);
            return;
        }
    }
    if (m_jobs.contains(key))
    {
        cancelGenerate(key);
        return;
    }
    if (m_failures.contains(key))
    {
        // 失败后重试：若之前是重新生成（旧链接仍有效时主按钮是复制，不会走到这里）
        startGenerate(key, false);
        return;
    }
    ShareRecord *rec = primaryRecord(key, ShareService::instance().nowMs());
    if (rec && ShareService::isActive(rec, ShareService::instance().nowMs()))
    {
        copyLink(key);
        return;
    }
    startGenerate(key, false);
}

void UrlPanel::onAux(const QString &key)
{
    // 仅"去设置"与"在浏览器中打开"两种辅助动作，由当前状态决定
    if (RemoteItem *rm = remoteByKey(key))
    {
        if (rm->load == 2 && !rm->errorCategory.isEmpty() &&
            rm->errorCategory != QStringLiteral("decode") &&
            rm->errorCategory != QStringLiteral("toolarge") &&
            rm->errorCategory != QStringLiteral("notimage"))
        {
            QDesktopServices::openUrl(QUrl(rm->url));
            return;
        }
    }
    if (m_failures.contains(key) || m_confirms.contains(key))
    {
        const RowInfo info = makeRowInfo(key);
        if (info.auxAction == 2)
        {
            if (RemoteItem *rm = remoteByKey(key))
                QDesktopServices::openUrl(QUrl(rm->url));
            return;
        }
    }
    emit settingsRequested();
}

void UrlPanel::onMore(const QString &key, const QPoint &globalPos)
{
    QMenu menu(this);
    auto &svc = ShareService::instance();
    const qint64 now = svc.nowMs();
    RemoteItem *rm = remoteByKey(key);
    // 「从列表移除」固定在第一项，历史行右键就能看到；当前图仍保留在列表中
    if (key != currentKey())
    {
        QAction *rem = menu.addAction(QStringLiteral("从列表移除"));
        connect(rem, &QAction::triggered, this, [this, key]() { requestRemove(key); });
        menu.addSeparator();
    }
    if (rm)
    {
        QAction *open = menu.addAction(QStringLiteral("在浏览器中打开"));
        connect(open, &QAction::triggered, this,
                [url = rm->url]() { QDesktopServices::openUrl(QUrl(url)); });
    }
    ShareRecord *rec = primaryRecord(key, now);
    const bool active = rec && ShareService::isActive(rec, now);
    if (active)
    {
        QAction *regen = menu.addAction(QStringLiteral("重新生成…"));
        connect(regen, &QAction::triggered, this, [this, key]() { startGenerate(key, false); });
        QAction *revoke = menu.addAction(QStringLiteral("撤销链接"));
        connect(revoke, &QAction::triggered, this, [this, key]() { requestRevoke(key); });
    }
    if (menu.isEmpty())
        return;
    menu.exec(globalPos);
}

void UrlPanel::askConfirm(const QString &key, int type, const QString &text, const QString &a,
                          const QString &b, const QString &c, bool showNoRemind)
{
    clearConfirm(key);
    auto *cf = new Confirm;
    cf->type = type;
    cf->text = text;
    cf->a = a;
    cf->b = b;
    cf->c = c;
    cf->showNoRemind = showNoRemind;
    m_confirms.insert(key, cf);
    rebuildRows();
}

void UrlPanel::clearConfirm(const QString &key)
{
    if (Confirm *cf = m_confirms.take(key))
        delete cf;
}

void UrlPanel::setNoRemind(const QString &key, bool on)
{
    if (Confirm *cf = m_confirms.value(key, nullptr))
        cf->noRemindChecked = on;
}

void UrlPanel::onConfirm(const QString &key, int which)
{
    Confirm *cf = m_confirms.value(key, nullptr);
    if (!cf)
        return;
    const int type = cf->type;
    auto &svc = ShareService::instance();

    if (type == 1)
    { // 首次公开提示
        if (which == 0)
        {
            bool noRemind = false;
            if (UrlRowWidget *w = m_rows.value(key, nullptr))
                noRemind = w->noRemindChecked();
            if (noRemind)
            {
                Settings st = loadSettings();
                st.firstConfirmDone = true;
                saveSettings(st);
            }
            // 先清掉确认条并重建行，再带着「公开提示已确认」继续：
            // 下一步可能是「重新生成」或「定位信息」确认，也可能立刻进入「生成中」，
            // 无论哪种都不会再回到这条首次确认。
            clearConfirm(key);
            rebuildRows();
            startGenerate(key, false, true);
        }
        else
        {
            clearConfirm(key);
            rebuildRows();
            statusMessage(QStringLiteral("已取消生成"));
        }
        return;
    }
    if (type == 2)
    { // 定位信息警告
        if (which == 0 || which == 1)
        {
            m_gpsDecision.insert(key, which == 0 ? 1 : 2);
            clearConfirm(key);
            rebuildRows();
            startGenerate(key, true, true);
        }
        else
        {
            clearConfirm(key);
            rebuildRows();
            statusMessage(QStringLiteral("已取消生成"));
        }
        return;
    }
    if (type == 3)
    { // 重新生成确认
        clearConfirm(key);
        rebuildRows();
        if (which == 0)
            startGenerate(key, true, true);
        else
            statusMessage(QStringLiteral("已取消重新生成"));
        return;
    }
    if (type == 4)
    { // 撤销链接
        if (which == 0)
        {
            ShareRecord *rec = primaryRecord(key, svc.nowMs());
            const bool ok = rec && ShareService::isActive(rec, svc.nowMs()) && svc.revoke(rec->id);
            clearConfirm(key);
            rebuildRows();
            updateDetail();
            statusMessage(ok ? QStringLiteral("链接已撤销") : QStringLiteral("撤销失败，请重试"));
        }
        else
        {
            clearConfirm(key);
            rebuildRows();
        }
        return;
    }
    if (type == 5)
    { // 移除
        if (which == 0)
        {
            clearConfirm(key);
            removeRow(key, true);
        }
        else
        {
            clearConfirm(key);
            rebuildRows();
        }
        return;
    }
}

// ---------------------------------------------------------------------------
// 生成链接
// ---------------------------------------------------------------------------

void UrlPanel::applyServiceError(const QString &key, const QString &message, bool needsSettings,
                                 bool wasRegen)
{
    if (Failure *old = m_failures.take(key))
        delete old;
    auto *f = new Failure;
    f->message = message;
    f->needsSettings = needsSettings;
    f->wasRegen = wasRegen;
    m_failures.insert(key, f);
    rebuildRows();
    updateDetail();
    statusMessage(QStringLiteral("生成失败：%1").arg(message));
}

void UrlPanel::startGenerate(const QString &key, bool regenConfirmed, bool publicConfirmed)
{
    if (m_jobs.contains(key))
    {
        statusMessage(QStringLiteral("正在生成中，请稍候…"));
        return;
    }
    auto &svc = ShareService::instance();
    const qint64 now = svc.nowMs();
    const Settings st = loadSettings();

    QByteArray bytes;
    QString name;
    QImage thumb;
    int w = 0, h = 0;
    QString sourcePath, sourceUrl, err;
    const bool haveOld = hasActiveRecord(key, now);
    if (!resolveSource(key, &bytes, &name, &thumb, &w, &h, &sourcePath, &sourceUrl, &err))
    {
        applyServiceError(key, err, false, haveOld);
        return;
    }
    const qint64 maxBytes = qint64(st.maxSizeMb) * 1024 * 1024;
    if (bytes.size() > maxBytes)
    {
        applyServiceError(key,
                          QStringLiteral("图片超过分享服务允许的大小（%1 MB）").arg(st.maxSizeMb),
                          true, haveOld);
        return;
    }
    if (urlshare::sniffMime(bytes).isEmpty())
    {
        applyServiceError(key, QStringLiteral("无法识别这张图片的格式，无法生成"), false, haveOld);
        return;
    }
    QString serverErr;
    if (!svc.ensureServerStarted(&serverErr))
    {
        applyServiceError(key, QStringLiteral("分享服务启动失败：%1").arg(serverErr), true,
                          haveOld);
        updateServiceStatus();
        return;
    }
    svc.setServiceEnabled(true); // 生成链接属于「要用」，自动恢复总开关

    // 首次生成：一次性公开提示（勾「不再提示」后写入设置）。
    // 只看 publicConfirmed（本次流程里用户已经点过确认），不能再靠 m_confirms 判断，
    // 否则确认条刚被清掉又会被重新弹出来，表现成「点了确认没反应」。
    if (!st.firstConfirmDone && !publicConfirmed)
    {
        askConfirm(
            key, 1,
            QStringLiteral(
                "将在本机分享服务上生成公开链接。任何拿到链接的人都能查看这张图片，无需登录。"),
            QStringLiteral("确认生成"), QStringLiteral("取消"), QString(), true);
        return;
    }
    // 重复生成：确认（旧链接在新链接成功前保持有效）
    if (haveOld && !regenConfirmed)
    {
        const ShareRecord *old = primaryRecord(key, now);
        QString text;
        if (st.keepOldOnRegen)
            text =
                QStringLiteral(
                    "将重新上传这张图片，生成一条新链接。旧链接仍可使用到 %1（每张图最多保留 3 条）。")
                    .arg(fmtExpiry(old ? old->expiresAt : now));
        else
            text = QStringLiteral(
                "将重新上传这张图片。新链接生成成功后，当前链接立即失效，已分享出去的人将无法再打开。");
        askConfirm(key, 3, text, QStringLiteral("重新生成"), QStringLiteral("取消"));
        return;
    }
    // 定位信息提示（仅当设置里关掉了自动移除）
    const bool hasGps = urlshare::hasGps(bytes);
    if (!st.stripExif && hasGps && !m_gpsDecision.contains(key))
    {
        askConfirm(key, 2, QStringLiteral("这张图片包含拍摄位置信息，生成链接后会一并公开。"),
                   QStringLiteral("移除位置信息并生成（推荐）"), QStringLiteral("仍然生成"),
                   QStringLiteral("取消"));
        return;
    }

    clearConfirm(key);
    if (Failure *old = m_failures.take(key))
        delete old;
    auto *job = new Job;
    job->seq = ++m_seq;
    job->wasRegen = haveOld;
    job->stripMeta = (st.stripExif || m_gpsDecision.value(key, 0) == 1) &&
                     (urlshare::hasMetadata(bytes) || hasGps);
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    job->timer = timer;
    m_jobs.insert(key, job);
    const quint64 seq = job->seq;
    connect(timer, &QTimer::timeout, this,
            [this, key, seq]()
            {
                const Job *j = m_jobs.value(key, nullptr);
                if (j && j->seq == seq)
                    doGenerateNow(key);
            });
    m_selectedKey = key;
    rebuildRows();
    updateDetail();
    timer->start(kGenDelayMs);
}

void UrlPanel::doGenerateNow(const QString &key)
{
    Job *job = m_jobs.value(key, nullptr);
    if (!job)
        return;
    auto &svc = ShareService::instance();
    const Settings st = loadSettings();

    QByteArray bytes;
    QString name;
    QImage thumb;
    int w = 0, h = 0;
    QString sourcePath, sourceUrl, err;
    if (!resolveSource(key, &bytes, &name, &thumb, &w, &h, &sourcePath, &sourceUrl, &err))
    {
        finishGenerateFailure(key, err, false, job->wasRegen);
        return;
    }
    const bool hasMeta = urlshare::hasMetadata(bytes) || urlshare::hasGps(bytes);
    const bool strip = st.stripExif || m_gpsDecision.value(key, 0) == 1;
    if (strip && hasMeta)
        bytes = urlshare::stripMetadata(bytes);

    QImage small;
    if (!thumb.isNull())
        small = thumb.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QString createErr;
    ShareRecord *rec =
        svc.createLink(bytes, key, name, small, w, h, sourcePath, sourceUrl, &createErr);
    if (!rec)
    {
        const bool needsSettings = createErr.contains(QStringLiteral("上限")) ||
                                   createErr.contains(QStringLiteral("端口")) ||
                                   createErr.contains(QStringLiteral("启动"));
        finishGenerateFailure(key, createErr, needsSettings, job->wasRegen);
        return;
    }
    if (Job *j = m_jobs.take(key))
    {
        if (j->timer)
        {
            j->timer->stop();
            j->timer->deleteLater();
        }
        delete j;
    }
    m_gpsDecision.remove(key);
    clearConfirm(key);
    if (Failure *f = m_failures.take(key))
        delete f;
    m_copiedKey.clear();
    m_selectedKey = key;
    rebuildRows();
    updateDetail();
    statusMessage(QStringLiteral("链接已生成，有效期至 %1").arg(fmtExpiry(rec->expiresAt)));
}

void UrlPanel::finishGenerateFailure(const QString &key, const QString &message, bool needsSettings,
                                     bool wasRegen)
{
    if (Job *j = m_jobs.take(key))
    {
        if (j->timer)
        {
            j->timer->stop();
            j->timer->deleteLater();
        }
        delete j;
    }
    m_gpsDecision.remove(key);
    if (Failure *old = m_failures.take(key))
        delete old;
    auto *f = new Failure;
    f->message = message;
    f->needsSettings = needsSettings;
    f->wasRegen = wasRegen && hasActiveRecord(key, ShareService::instance().nowMs());
    m_failures.insert(key, f);
    rebuildRows();
    updateDetail();
    statusMessage(QStringLiteral("生成失败：%1").arg(message));
}

void UrlPanel::cancelGenerate(const QString &key)
{
    Job *job = m_jobs.take(key);
    if (!job)
        return;
    if (job->timer)
    {
        job->timer->stop();
        job->timer->deleteLater();
    }
    delete job;
    m_gpsDecision.remove(key);
    rebuildRows();
    updateDetail();
    statusMessage(QStringLiteral("已取消生成，未创建链接"));
}

void UrlPanel::copyLink(const QString &key)
{
    auto &svc = ShareService::instance();
    const qint64 now = svc.nowMs();
    ShareRecord *rec = primaryRecord(key, now);
    if (!rec || !ShareService::isActive(rec, now))
        return;
    const Settings st = loadSettings();
    QString text = st.linkStyle == LinkRaw ? rec->url + QStringLiteral("/raw") : rec->url;
    if (st.markdownCopy)
    {
        QString alt = rec->name;
        const int dot = alt.lastIndexOf(QLatin1Char('.'));
        if (dot > 0)
            alt = alt.left(dot);
        alt.replace(QLatin1Char(']'), QLatin1Char(')'));
        text = QStringLiteral("![%1](%2)").arg(alt, text);
    }
    QApplication::clipboard()->setText(text);
    m_copiedKey = key;
    m_copiedUntil = now + 1500;
    applyRowInfo(key);
    updateDetail();
    statusMessage(
        st.markdownCopy
            ? QStringLiteral("已复制 Markdown 链接 · 有效期至 %1").arg(fmtExpiry(rec->expiresAt))
            : QStringLiteral("链接已复制 · 有效期至 %1").arg(fmtExpiry(rec->expiresAt)));
    QTimer::singleShot(1550, this,
                       [this, key]()
                       {
                           if (m_copiedKey == key &&
                               QDateTime::currentMSecsSinceEpoch() >= m_copiedUntil)
                           {
                               m_copiedKey.clear();
                               applyRowInfo(key);
                               updateDetail();
                           }
                       });
}

void UrlPanel::requestRevoke(const QString &key)
{
    auto &svc = ShareService::instance();
    ShareRecord *rec = primaryRecord(key, svc.nowMs());
    if (!rec || !ShareService::isActive(rec, svc.nowMs()))
        return;
    askConfirm(
        key, 4,
        QStringLiteral(
            "撤销后链接立即失效且无法恢复，拿到链接的人会看到「链接已失效」。已发到聊天工具里的预览图可能已被缓存，无法收回。"),
        QStringLiteral("撤销链接"), QStringLiteral("取消"));
}

void UrlPanel::requestRemove(const QString &key)
{
    removeRow(key, false);
}

void UrlPanel::removeRow(const QString &key, bool confirmed)
{
    if (key == currentKey())
        return;
    auto &svc = ShareService::instance();
    const qint64 now = svc.nowMs();
    int active = 0;
    for (ShareRecord *r : svc.recordsForSource(key))
        if (ShareService::isActive(r, now))
            ++active;
    if (active > 0 && !confirmed)
    {
        askConfirm(
            key, 5,
            QStringLiteral("移除后将同时撤销 %1 条有效链接。本地图片文件不受影响。").arg(active),
            QStringLiteral("移除并撤销"), QStringLiteral("取消"));
        return;
    }
    // 清掉本行的临时状态
    if (Job *j = m_jobs.take(key))
    {
        if (j->timer)
        {
            j->timer->stop();
            j->timer->deleteLater();
        }
        delete j;
    }
    if (Failure *f = m_failures.take(key))
        delete f;
    m_gpsDecision.remove(key);
    clearConfirm(key);

    if (RemoteItem *rm = remoteByKey(key))
    {
        if (rm->loader)
        {
            rm->loader->disconnect(this);
            rm->loader->cancel();
            rm->loader->deleteLater();
            rm->loader = nullptr;
        }
        const QString tp = rm->tempPath;
        m_remotes.removeAll(rm);
        delete rm;
        if (!tp.isEmpty())
            emit forgetTempImageRequested(tp);
    }
    svc.dropRecordsForSource(key, true);
    if (m_selectedKey == key)
        m_selectedKey = currentKey();
    rebuildRows();
    updateDetail();
    statusMessage(active > 0 ? QStringLiteral("已移除并撤销 %1 条链接").arg(active)
                             : QStringLiteral("已从列表移除"));
}

void UrlPanel::onRecordsChanged()
{
    updateServiceStatus();
    rebuildRows();
    updateDetail();
    updateFolderCard();
}

// ---------------------------------------------------------------------------
// 详情按钮
// ---------------------------------------------------------------------------

void UrlPanel::onDetailCopy()
{
    if (!m_selectedKey.isEmpty())
        copyLink(m_selectedKey);
}

void UrlPanel::onDetailRevoke()
{
    if (!m_selectedKey.isEmpty())
        requestRevoke(m_selectedKey);
}

void UrlPanel::onDetailRegen()
{
    if (!m_selectedKey.isEmpty())
        startGenerate(m_selectedKey, false);
}

// ---------------------------------------------------------------------------
// 主窗口同步
// ---------------------------------------------------------------------------

void UrlPanel::setCurrentImage(const QString &path, const QString &displayName, const QImage &thumb,
                               int width, int height, qint64 bytes)
{
    const bool pathChanged = (path != m_currentPath);
    m_currentPath = path;
    m_currentName = displayName;
    m_currentThumb = thumb;
    m_currentW = width;
    m_currentH = height;
    m_currentBytes = bytes;
    if (pathChanged)
    {
        // 新当前图若是列表里已有的一行，自动选中它；否则选中当前行
        const QString ck = currentKey();
        if (!ck.isEmpty())
            m_selectedKey = ck;
        else
        {
            const QStringList keys = computeRowKeys();
            m_selectedKey = keys.isEmpty() ? QString() : keys.first();
        }
    }
    else if (m_selectedKey.isEmpty())
    {
        m_selectedKey = currentKey();
    }
    rebuildRows();
    updateDetail();
    updateFolderCard();
}
