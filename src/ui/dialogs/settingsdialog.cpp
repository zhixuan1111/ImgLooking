#include "ui/dialogs/settingsdialog.h"

#include "core/ai.h"
#include "core/urlshare/config.h"
#include "core/urlshare/shareservice.h"
#include "ui/dialogs/assocpanel.h"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets/airesultcard.h"

#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QPainter>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

UrlServiceSwitch::UrlServiceSwitch(QWidget *parent) : QAbstractButton(parent)
{
    setCheckable(true);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
    setToolTip(QStringLiteral("关闭后打开图片 URL 面板不会启动服务；生成链接时会自动开启"));
    connect(theme::notifier(), &theme::Notifier::changed, this, [this]() { update(); });
}

QSize UrlServiceSwitch::sizeHint() const
{
    return QSize(46, 26);
}

void UrlServiceSwitch::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF track(1.0, 1.0, width() - 2.0, height() - 2.0);
    const qreal radius = track.height() / 2.0;
    p.setPen(Qt::NoPen);
    p.setBrush(isChecked() ? theme::accent() : theme::border());
    p.drawRoundedRect(track, radius, radius);
    const qreal d = track.height() - 6.0;
    const qreal x = isChecked() ? track.right() - d - 3.0 : track.left() + 3.0;
    p.setBrush(isChecked() ? theme::text() : theme::textDim());
    p.drawEllipse(QRectF(x, track.top() + 3.0, d, d));
}

namespace
{

constexpr int kNavWidth = 148;

// 滚轮防误触：下拉框 / 滑杆 / 数值框在滚动页里会"顺手"改值 ——
// 用户想滚页面，结果主题被换掉、浮层宽高被改掉。这里统一把滚轮收走，
// 转发给所在页的滚动区，页面照常滚动，控件本身保持不动。
class WheelScrollGuard : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override
    {
        if (ev->type() != QEvent::Wheel)
            return QObject::eventFilter(obj, ev);
        auto *w = qobject_cast<QWidget *>(obj);
        if (!w)
            return false;
        for (QWidget *p = w->parentWidget(); p; p = p->parentWidget())
        {
            if (auto *sa = qobject_cast<QScrollArea *>(p))
            {
                QApplication::sendEvent(sa->viewport(), ev);
                break;
            }
        }
        ev->accept();
        return true; // 吃掉：控件自己不再处理滚轮
    }
};

// 一页的滚动外壳：内容多（工具栏按钮列表）时也不会把窗口顶大
QWidget *pageShell(QVBoxLayout **out)
{
    auto *scroll = new QScrollArea();
    scroll->setObjectName(QStringLiteral("settingsScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *content = new QWidget();
    content->setObjectName(QStringLiteral("settingsPage"));
    auto *v = new QVBoxLayout(content);
    v->setContentsMargins(22, 16, 22, 18);
    v->setSpacing(10);
    scroll->setWidget(content);
    *out = v;
    return scroll;
}

// 页头：大标题 + 一句说明，和主窗口的「标题 + 次要说明」层次一致
QWidget *pageHeader(const QString &title, const QString &subtitle)
{
    auto *w = new QWidget();
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 4);
    v->setSpacing(3);

    auto *t = new QLabel(title, w);
    t->setObjectName(QStringLiteral("settingsPageTitle"));
    v->addWidget(t);

    if (!subtitle.isEmpty())
    {
        auto *s = new QLabel(subtitle, w);
        s->setProperty("role", QStringLiteral("hint"));
        s->setWordWrap(true);
        v->addWidget(s);
    }
    return w;
}

QLabel *sectionLabel(const QString &text)
{
    auto *l = new QLabel(text);
    l->setObjectName(QStringLiteral("settingsSection"));
    return l;
}

// 分组卡片：浅一层的底色 + 圆角，把一群相关设置圈在一起
QFrame *card(QVBoxLayout **out)
{
    auto *f = new QFrame();
    f->setObjectName(QStringLiteral("settingsCard"));
    auto *v = new QVBoxLayout(f);
    v->setContentsMargins(14, 12, 14, 12);
    v->setSpacing(10);
    if (out)
        *out = v;
    return f;
}

QFormLayout *cardForm(QVBoxLayout *cardLayout)
{
    auto *form = new QFormLayout();
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(14);
    form->setVerticalSpacing(10);
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    cardLayout->addLayout(form);
    return form;
}

// 动态属性变了要重新 polish 才生效（QSS 不会自己跟踪属性变化）
void repolish(QWidget *w)
{
    if (!w)
        return;
    w->style()->unpolish(w);
    w->style()->polish(w);
    w->update();
}

QLabel *hintLabel(const QString &text)
{
    auto *l = new QLabel(text);
    l->setProperty("role", QStringLiteral("hint"));
    l->setWordWrap(true);
    return l;
}

} // namespace

SettingsDialog::SettingsDialog(QWidget *parent) : FramelessDialog(parent)
{
    setTitleText(QStringLiteral("设置"));
    resize(880, 640);
    setMinimumSize(780, 540);

    auto *body = bodyLayout();
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);

    auto *row = new QHBoxLayout();
    row->setSpacing(0);
    row->setContentsMargins(0, 0, 0, 0);

    m_nav = new QFrame(this);
    m_nav->setObjectName(QStringLiteral("settingsNav"));
    m_nav->setFixedWidth(kNavWidth);
    row->addWidget(m_nav);

    m_pages = new QStackedWidget(this);
    m_pages->setObjectName(QStringLiteral("settingsPages"));
    row->addWidget(m_pages, 1);

    auto *pageWrap = new QWidget(this);
    pageWrap->setLayout(row);
    body->addWidget(pageWrap, 1);

    buildNav();
    // 顺序即导航顺序（按基础重要性）：行为 → 外观与窗口 → 文件关联 → 大模型 → 图片 URL。
    // 图片 URL 属于进阶能力，放最后，不抢基础设置的位置。
    buildBehaviorPage();
    buildAppearancePage();
    buildAssocPage();
    buildModelPage();
    buildUrlSharePage();
    refreshNavIcons();
    if (!m_navBtns.isEmpty())
    {
        m_navBtns.first()->setChecked(true);
        m_pages->setCurrentIndex(0);
    }

    // 皮肤切换后按钮图标颜色要跟着换（文字颜色由样式表负责）
    connect(theme::notifier(), &theme::Notifier::changed, this, &SettingsDialog::refreshNavIcons);

    // 底部：保存提示 + 保存 / 关闭（只有大模型页是批量保存项）
    auto *footer = new QFrame(this);
    footer->setObjectName(QStringLiteral("settingsFooter"));
    auto *bottom = new QHBoxLayout(footer);
    bottom->setContentsMargins(18, 10, 18, 10);
    bottom->setSpacing(8);
    m_saveHint = new QLabel(footer);
    m_saveHint->setProperty("role", QStringLiteral("hint"));
    bottom->addWidget(m_saveHint);
    bottom->addStretch(1); // 独立伸缩项：保存按钮隐藏时「关闭」仍贴右
    m_saveBtn = new QPushButton(QStringLiteral("保存"), footer);
    m_saveBtn->setProperty("accent", true);
    m_saveBtn->setToolTip(QStringLiteral("保存大模型配置"));
    connect(m_saveBtn, &QPushButton::clicked, this, &SettingsDialog::saveAll);
    bottom->addWidget(m_saveBtn);
    auto *closeBtn = new QPushButton(QStringLiteral("关闭"), footer);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    bottom->addWidget(closeBtn);
    body->addWidget(footer);

    // 「保存」只服务于大模型页；其它页的改动本来就地生效，
    // 留着按钮会让人以为文件关联 / 外观需要再保存一次
    connect(m_pages, &QStackedWidget::currentChanged, this,
            [this](int index)
            {
                const bool modelPage = m_pages->widget(index) == m_modelPage;
                m_saveBtn->setVisible(modelPage);
                m_saveHint->setVisible(modelPage);
            });
    m_saveBtn->setVisible(false);
    m_saveHint->setVisible(false);

    // 页面里所有"会被滚轮改值"的控件统一装上守卫
    auto *guard = new WheelScrollGuard(this);
    for (QComboBox *c : findChildren<QComboBox *>())
        c->installEventFilter(guard);
    for (QAbstractSlider *sl : findChildren<QAbstractSlider *>())
    {
        // 滚动条本身要保留滚轮（它就是用来滚的）：转发到视口会被
        // 视口再转回滚动条，形成无限递归
        if (qobject_cast<QScrollBar *>(sl))
            continue;
        sl->installEventFilter(guard);
    }
    for (QAbstractSpinBox *sp : findChildren<QAbstractSpinBox *>())
        sp->installEventFilter(guard);
}

void SettingsDialog::buildNav()
{
    auto *col = new QVBoxLayout(m_nav);
    col->setContentsMargins(9, 10, 9, 10);
    col->setSpacing(2);
    col->addStretch(1);
}

void SettingsDialog::addPage(const QString &icon, const QString &text, QWidget *page)
{
    const int index = m_navBtns.size();

    auto *btn = new QToolButton(m_nav);
    btn->setObjectName(QStringLiteral("settingsNavBtn"));
    btn->setProperty("navIndex", index);
    btn->setProperty("iconName", icon);
    btn->setText(text);
    btn->setCheckable(true);
    btn->setAutoExclusive(true);
    // 紧凑横向条目：小图标在左、文字在右（与主窗口工具栏同一密度）
    btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    btn->setIconSize(QSize(16, 16));
    btn->setFocusPolicy(Qt::StrongFocus);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    btn->setMinimumHeight(32);
    btn->setArrowType(Qt::NoArrow);
    connect(btn, &QToolButton::clicked, this, [this, index]() { m_pages->setCurrentIndex(index); });

    auto *navLayout = qobject_cast<QVBoxLayout *>(m_nav->layout());
    navLayout->insertWidget(navLayout->count() - 1, btn); // 末尾是伸缩项
    m_navBtns.append(btn);

    // 滚动内容页统一在末尾补弹簧：内容少时（如「行为」）由底部吃掉剩余空间，
    // 不把空白均匀摊到页头和各个分组之间；内容多时弹簧高度为 0，不影响滚动
    if (auto *scroll = qobject_cast<QScrollArea *>(page))
        if (auto *content = scroll->widget())
            if (auto *lay = qobject_cast<QVBoxLayout *>(content->layout()))
                lay->addStretch(1);

    m_pages->addWidget(page);
}

void SettingsDialog::refreshNavIcons()
{
    for (QToolButton *btn : m_navBtns)
    {
        const QString name = btn->property("iconName").toString();
        QIcon icon;
        icon.addPixmap(icons::pixmap(name, 16, theme::textFaint()), QIcon::Normal, QIcon::Off);
        icon.addPixmap(icons::pixmap(name, 16, theme::accent()), QIcon::Normal, QIcon::On);
        btn->setIcon(icon);
    }
}

int SettingsDialog::pageCount() const
{
    return m_navBtns.size();
}

void SettingsDialog::setAppearanceState(bool toolbar, bool filmstrip, bool pin, bool closeToTray,
                                        bool recursive, int folderMaxImages)
{
    m_chkToolbar->setChecked(toolbar);
    m_chkFilmstrip->setChecked(filmstrip);
    m_chkPin->setChecked(pin);
    m_radioTray->setChecked(closeToTray);
    m_radioQuit->setChecked(!closeToTray);
    m_chkRecursive->setChecked(recursive);
    m_folderMaxImages->setValue(folderMaxImages);
}

void SettingsDialog::showPage(int index)
{
    if (index >= 0 && index < m_navBtns.size())
    {
        m_navBtns.at(index)->setChecked(true);
        m_pages->setCurrentIndex(index);
    }
}

// ---- 行为 -------------------------------------------------------------------

void SettingsDialog::buildBehaviorPage()
{
    QVBoxLayout *v = nullptr;
    auto *scroll = pageShell(&v);

    v->addWidget(pageHeader(QStringLiteral("行为"),
                            QStringLiteral("开机启动与关闭窗口的方式，改动立即生效。")));

    const QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));

    v->addWidget(sectionLabel(QStringLiteral("启动")));
    QVBoxLayout *startLayout = nullptr;
    auto *startCard = card(&startLayout);
    m_chkAutoStart = new QCheckBox(QStringLiteral("开机自启动"), startCard);
    m_chkAutoStart->setObjectName(QStringLiteral("settingsAutoStart"));
    m_chkAutoStart->setChecked(st.value(QStringLiteral("behavior/autoStart"), false).toBool());
    m_chkAutoStart->setToolTip(
        QStringLiteral("把 ImgLooking 加入当前用户的开机启动项；关闭后自动从启动项移除"));
    startLayout->addWidget(m_chkAutoStart);
    startLayout->addWidget(
        hintLabel(QStringLiteral("开启后登录 Windows 时自动启动并常驻托盘；默认不启动。")));
    v->addWidget(startCard);

    v->addWidget(sectionLabel(QStringLiteral("关闭按钮")));
    QVBoxLayout *closeLayout = nullptr;
    auto *closeCard = card(&closeLayout);
    auto *host = new QWidget(closeCard);
    auto *row = new QHBoxLayout(host);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(20);
    m_radioTray = new QRadioButton(QStringLiteral("收进托盘（默认）"), host);
    m_radioTray->setObjectName(QStringLiteral("settingsCloseToTray"));
    m_radioQuit = new QRadioButton(QStringLiteral("直接退出程序"), host);
    m_radioQuit->setObjectName(QStringLiteral("settingsCloseToQuit"));
    row->addWidget(m_radioTray);
    row->addWidget(m_radioQuit);
    row->addStretch(1);
    closeLayout->addWidget(host);
    closeLayout->addWidget(hintLabel(QStringLiteral(
        "点击窗口右上角的 × 时生效；收进托盘后右键系统托盘图标可「显示主窗口」或「彻底退出」。")));
    v->addWidget(closeCard);

    const bool tray = st.value(QStringLiteral("ui/closeToTray"), true).toBool();
    m_radioTray->setChecked(tray);
    m_radioQuit->setChecked(!tray);

    connect(m_chkAutoStart, &QCheckBox::toggled, this, &SettingsDialog::autoStartRequested);
    connect(m_radioTray, &QRadioButton::toggled, this, &SettingsDialog::closeToTrayRequested);

    addPage(QStringLiteral("settings"), QStringLiteral("行为"), scroll);
}

// ---- 图片 URL ---------------------------------------------------------------

void SettingsDialog::buildUrlSharePage()
{
    QVBoxLayout *v = nullptr;
    auto *scroll = pageShell(&v);

    v->addWidget(pageHeader(QStringLiteral("图片 URL"),
                            QStringLiteral("把图片生成为可分享链接，或粘贴图片 URL 加载。")));

    const urlshare::Settings st = urlshare::loadSettings();

    // —— 分享服务 ——
    v->addWidget(sectionLabel(QStringLiteral("分享服务")));
    QVBoxLayout *svcLayout = nullptr;
    auto *svcCard = card(&svcLayout);

    auto *switchRow = new QHBoxLayout();
    switchRow->setSpacing(10);
    m_urlServiceSwitch = new UrlServiceSwitch(svcCard);
    m_urlServiceSwitch->setObjectName(QStringLiteral("settingsUrlServiceSwitch"));
    m_urlServiceSwitch->setChecked(urlshare::loadSettings().serviceEnabled);
    auto *switchLabel = new QLabel(QStringLiteral("启用本机分享服务"), svcCard);
    switchLabel->setObjectName(QStringLiteral("settingsUrlServiceSwitchLabel"));
    switchRow->addWidget(m_urlServiceSwitch);
    switchRow->addWidget(switchLabel);
    switchRow->addStretch(1);
    svcLayout->addLayout(switchRow);

    m_urlStatus = new QLabel(svcCard);
    m_urlStatus->setObjectName(QStringLiteral("urlShareServerStatus"));
    m_urlStatus->setWordWrap(true);
    m_urlStatus->setTextInteractionFlags(Qt::TextSelectableByMouse);
    svcLayout->addWidget(m_urlStatus);

    QFormLayout *svcForm = cardForm(svcLayout);
    m_urlPort = new QSpinBox(svcCard);
    m_urlPort->setObjectName(QStringLiteral("settingsUrlPort"));
    m_urlPort->setRange(1024, 65535);
    m_urlPort->setValue(st.port);
    m_urlPort->setToolTip(
        QStringLiteral("本机 HTTP 监听端口；被占用时会自动顺延到下一个可用端口。"
                       "修改后服务立即按新端口重启，之前生成的链接仍指向旧端口，将无法访问"));
    svcForm->addRow(QStringLiteral("监听端口"), m_urlPort);

    m_urlPublicBase = new QLineEdit(svcCard);
    m_urlPublicBase->setObjectName(QStringLiteral("settingsUrlPublicBase"));
    m_urlPublicBase->setPlaceholderText(QStringLiteral("留空则自动使用本机局域网 IP 和端口"));
    m_urlPublicBase->setText(st.publicBase);
    m_urlPublicBase->setClearButtonEnabled(true);
    m_urlPublicBase->setToolTip(QStringLiteral(
        "生成的链接以它开头，例如 http://192.168.1.20:49300 或自己的域名 / 内网穿透地址"));
    svcForm->addRow(QStringLiteral("对外访问地址"), m_urlPublicBase);

    svcLayout->addWidget(hintLabel(
        QStringLiteral("使用内置本机分享服务，开箱即用。仅在 ImgLooking 运行期间有效；"
                       "拿到链接的人无需登录，但必须能访问这台电脑（同一局域网，或已做端口映射）。"
                       "改动端口或对外地址只影响之后生成的链接，已有链接仍指向生成时的地址。")));
    v->addWidget(svcCard);

    // —— 链接规则 ——
    v->addWidget(sectionLabel(QStringLiteral("链接规则")));
    QVBoxLayout *ruleLayout = nullptr;
    auto *ruleCard = card(&ruleLayout);
    QFormLayout *ruleForm = cardForm(ruleLayout);

    // 两组单选各自放进独立父控件：QRadioButton 的 autoExclusive 按同一父控件分组，
    // 否则同一张卡片里的「分享方式 / 链接形式 / 重新生成时」会互相取消勾选
    auto *modeHost = new QWidget(ruleCard);
    auto *modeRow = new QHBoxLayout(modeHost);
    modeRow->setContentsMargins(0, 0, 0, 0);
    modeRow->setSpacing(14);
    m_urlSharePerImage = new QRadioButton(QStringLiteral("逐图分享（随机 ID）"), modeHost);
    m_urlSharePerImage->setObjectName(QStringLiteral("settingsUrlSharePerImage"));
    m_urlShareFolder = new QRadioButton(QStringLiteral("整个文件夹（按相对路径）"), modeHost);
    m_urlShareFolder->setObjectName(QStringLiteral("settingsUrlShareFolder"));
    modeRow->addWidget(m_urlSharePerImage);
    modeRow->addWidget(m_urlShareFolder);
    modeRow->addStretch(1);
    ruleForm->addRow(QStringLiteral("分享方式"), modeHost);
    if (st.shareMode == urlshare::ShareFolder)
        m_urlShareFolder->setChecked(true);
    else
        m_urlSharePerImage->setChecked(true);

    auto *styleHost = new QWidget(ruleCard);
    auto *styleRow = new QHBoxLayout(styleHost);
    styleRow->setContentsMargins(0, 0, 0, 0);
    styleRow->setSpacing(14);
    m_urlLinkViewer = new QRadioButton(QStringLiteral("查看模式（HTML 查看页）"), styleHost);
    m_urlLinkViewer->setObjectName(QStringLiteral("settingsUrlLinkViewer"));
    m_urlLinkRaw = new QRadioButton(QStringLiteral("直链模式（原图直链）"), styleHost);
    m_urlLinkRaw->setObjectName(QStringLiteral("settingsUrlLinkRaw"));
    styleRow->addWidget(m_urlLinkViewer);
    styleRow->addWidget(m_urlLinkRaw);
    styleRow->addStretch(1);
    ruleForm->addRow(QStringLiteral("访问模式"), styleHost);
    if (st.linkStyle == urlshare::LinkRaw)
        m_urlLinkRaw->setChecked(true);
    else
        m_urlLinkViewer->setChecked(true);

    m_urlExpiry = new QComboBox(ruleCard);
    m_urlExpiry->setObjectName(QStringLiteral("settingsUrlExpiry"));
    m_urlExpiry->addItem(QStringLiteral("1 小时"), 1);
    m_urlExpiry->addItem(QStringLiteral("24 小时"), 24);
    m_urlExpiry->addItem(QStringLiteral("7 天"), 168);
    m_urlExpiry->setCurrentIndex(qMax(0, m_urlExpiry->findData(st.expiryHours)));
    m_urlExpiry->setMinimumWidth(140);
    ruleForm->addRow(QStringLiteral("默认有效期"), m_urlExpiry);

    m_urlMaxSize = new QComboBox(ruleCard);
    m_urlMaxSize->setObjectName(QStringLiteral("settingsUrlMaxSize"));
    for (int mb : {5, 10, 20, 50})
        m_urlMaxSize->addItem(QStringLiteral("%1 MB").arg(mb), mb);
    m_urlMaxSize->setCurrentIndex(qMax(0, m_urlMaxSize->findData(st.maxSizeMb)));
    m_urlMaxSize->setMinimumWidth(140);
    ruleForm->addRow(QStringLiteral("单张大小上限"), m_urlMaxSize);

    auto *regenRow = new QHBoxLayout();
    regenRow->setSpacing(14);
    m_urlRegenRevoke = new QRadioButton(QStringLiteral("旧链接立即失效（推荐）"), ruleCard);
    m_urlRegenRevoke->setObjectName(QStringLiteral("settingsUrlRegenRevoke"));
    m_urlRegenKeep = new QRadioButton(QStringLiteral("旧链接保留至过期"), ruleCard);
    m_urlRegenKeep->setObjectName(QStringLiteral("settingsUrlRegenKeep"));
    regenRow->addWidget(m_urlRegenRevoke);
    regenRow->addWidget(m_urlRegenKeep);
    regenRow->addStretch(1);
    ruleForm->addRow(QStringLiteral("重新生成时"), regenRow);
    if (st.keepOldOnRegen)
        m_urlRegenKeep->setChecked(true);
    else
        m_urlRegenRevoke->setChecked(true);

    ruleLayout->addWidget(hintLabel(QStringLiteral(
        "查看模式：链接像 http://192.168.x.x:49300/f/令牌/view/a.jpg 那样带访问令牌，打开为带有效期提示的查看页；"
        "直链模式：链接像 http://192.168.x.x:49300/a.jpg 这样直接是相对路径，不含令牌，打开即原图，"
        "改末尾路径即可访问同文件夹其他图片，目录页为 http://192.168.x.x:49300/。"
        "直链仅在分享有效期间开放，撤销或到期即失效；是否包含子文件夹由「外观与窗口 → 包含子文件夹」决定。")));
    v->addWidget(ruleCard);

    // —— 隐私与复制 ——
    v->addWidget(sectionLabel(QStringLiteral("隐私与复制")));
    QVBoxLayout *privLayout = nullptr;
    auto *privCard = card(&privLayout);

    m_urlStripExif = new QCheckBox(QStringLiteral("生成前移除 EXIF 与位置信息"), privCard);
    m_urlStripExif->setObjectName(QStringLiteral("settingsUrlStripExif"));
    m_urlStripExif->setToolTip(QStringLiteral(
        "移除照片里的拍摄设备、时间与 GPS 坐标等元数据；关闭后含定位的图会在生成前单独确认"));
    m_urlStripExif->setChecked(st.stripExif);
    privLayout->addWidget(m_urlStripExif);

    QFormLayout *privForm = cardForm(privLayout);
    auto *fmtRow = new QHBoxLayout();
    fmtRow->setSpacing(14);
    m_urlCopyPlain = new QRadioButton(QStringLiteral("纯链接"), privCard);
    m_urlCopyPlain->setObjectName(QStringLiteral("settingsUrlCopyPlain"));
    m_urlCopyMarkdown = new QRadioButton(QStringLiteral("Markdown 图片"), privCard);
    m_urlCopyMarkdown->setObjectName(QStringLiteral("settingsUrlCopyMarkdown"));
    fmtRow->addWidget(m_urlCopyPlain);
    fmtRow->addWidget(m_urlCopyMarkdown);
    fmtRow->addStretch(1);
    privForm->addRow(QStringLiteral("复制内容格式"), fmtRow);
    if (st.markdownCopy)
        m_urlCopyMarkdown->setChecked(true);
    else
        m_urlCopyPlain->setChecked(true);

    m_urlRemember = new QCheckBox(QStringLiteral("记住已生成的链接（最近 50 条）"), privCard);
    m_urlRemember->setObjectName(QStringLiteral("settingsUrlRemember"));
    m_urlRemember->setToolTip(
        QStringLiteral("开启后重启软件仍能看到历史链接并手动撤销；关闭后重启不再恢复历史"));
    m_urlRemember->setChecked(st.rememberRecords);
    privLayout->addWidget(m_urlRemember);

    m_urlRememberWarn = hintLabel(QStringLiteral(
        "关闭后，软件重启将无法看到此前生成的链接，也无法手动撤销，只能等它们到期。"));
    m_urlRememberWarn->setObjectName(QStringLiteral("urlShareWarn"));
    m_urlRememberWarn->setVisible(!st.rememberRecords);
    privLayout->addWidget(m_urlRememberWarn);

    auto *clearRow = new QHBoxLayout();
    clearRow->addStretch(1);
    m_urlClearBtn = new QPushButton(QStringLiteral("清除本机记录"), privCard);
    m_urlClearBtn->setObjectName(QStringLiteral("settingsUrlClear"));
    m_urlClearBtn->setToolTip(QStringLiteral("撤销全部有效链接，并删除本机保存的副本与记录"));
    // 破坏性操作：不参与回车默认按钮，避免在别的输入框里按回车误触清除
    m_urlClearBtn->setAutoDefault(false);
    m_urlClearBtn->setDefault(false);
    clearRow->addWidget(m_urlClearBtn);
    privLayout->addLayout(clearRow);
    v->addWidget(privCard);

    v->addWidget(hintLabel(
        QStringLiteral("改动立即生效，仅影响之后生成的链接；已生成的链接按生成时的设置执行。")));
    v->addStretch(1);

    // —— 接线：全部即改即生效 ——
    connect(m_urlPort, &QSpinBox::editingFinished, this, [this]() { saveUrlShareSettings(); });
    connect(m_urlPublicBase, &QLineEdit::editingFinished, this,
            [this]() { saveUrlShareSettings(); });
    connect(m_urlSharePerImage, &QRadioButton::toggled, this,
            [this](bool on)
            {
                if (on)
                    saveUrlShareSettings();
            });
    connect(m_urlShareFolder, &QRadioButton::toggled, this,
            [this](bool on)
            {
                if (on)
                    saveUrlShareSettings();
            });
    connect(m_urlLinkViewer, &QRadioButton::toggled, this,
            [this](bool on)
            {
                if (on)
                    saveUrlShareSettings();
            });
    connect(m_urlLinkRaw, &QRadioButton::toggled, this,
            [this](bool on)
            {
                if (on)
                    saveUrlShareSettings();
            });
    connect(m_urlExpiry, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { saveUrlShareSettings(); });
    connect(m_urlMaxSize, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { saveUrlShareSettings(); });
    connect(m_urlRegenRevoke, &QRadioButton::toggled, this,
            [this](bool on)
            {
                if (on)
                    saveUrlShareSettings();
            });
    connect(m_urlRegenKeep, &QRadioButton::toggled, this,
            [this](bool on)
            {
                if (on)
                    saveUrlShareSettings();
            });
    connect(m_urlStripExif, &QCheckBox::toggled, this, [this](bool) { saveUrlShareSettings(); });
    connect(m_urlCopyPlain, &QRadioButton::toggled, this,
            [this](bool on)
            {
                if (on)
                    saveUrlShareSettings();
            });
    connect(m_urlCopyMarkdown, &QRadioButton::toggled, this,
            [this](bool on)
            {
                if (on)
                    saveUrlShareSettings();
            });
    connect(m_urlRemember, &QCheckBox::toggled, this, [this](bool) { saveUrlShareSettings(); });

    connect(m_urlClearBtn, &QPushButton::clicked, this,
            [this]()
            {
                const bool yes = msgbox::confirm(
                    this, QStringLiteral("清除本机记录"),
                    QStringLiteral("将撤销全部有效链接，并删除本机保存的图片副本与记录。<br>"
                                   "已发出去的链接会立即失效，此操作不可恢复。"));
                if (!yes)
                    return;
                urlshare::ShareService::instance().clearAllData();
                updateUrlShareStatus();
            });

    connect(
        m_urlServiceSwitch, &QAbstractButton::toggled, this,
        [this](bool on)
        {
            auto &svc = urlshare::ShareService::instance();
            if (!on && svc.serverRunning() && svc.hasActiveRecords())
            {
                const bool yes = msgbox::confirm(
                    this, QStringLiteral("关闭分享服务"),
                    QStringLiteral("关闭后，已发出去的有效链接会立即失效，对方将无法再查看。<br>"
                                   "生成新链接时会自动重新开启。"));
                if (!yes)
                {
                    const QSignalBlocker blocker(m_urlServiceSwitch);
                    m_urlServiceSwitch->setChecked(true);
                    return;
                }
            }
            urlshare::Settings st = urlshare::loadSettings();
            st.serviceEnabled = on;
            urlshare::saveSettings(st);
            svc.reloadConfig();
            if (!on)
            {
                svc.stopServer();
            }
            else
            {
                QString err;
                if (!svc.ensureServerStarted(&err))
                {
                    m_urlStatus->setText(QStringLiteral("● 启动失败：%1").arg(err));
                    m_urlStatus->setProperty("tone", QStringLiteral("bad"));
                    repolish(m_urlStatus);
                }
            }
            updateUrlShareStatus();
        });

    updateUrlShareStatus();
    addPage(QStringLiteral("imageurl"), QStringLiteral("图片 URL"), scroll);
}

void SettingsDialog::updateUrlShareStatus()
{
    if (!m_urlStatus)
        return;
    auto &svc = urlshare::ShareService::instance();
    if (svc.serverRunning())
    {
        m_urlStatus->setText(QStringLiteral("● 正在运行：%1").arg(svc.baseUrl()));
        m_urlStatus->setProperty("tone", QStringLiteral("ok"));
    }
    else if (!svc.serverError().isEmpty())
    {
        m_urlStatus->setText(QStringLiteral("● 未启动：%1").arg(svc.serverError()));
        m_urlStatus->setProperty("tone", QStringLiteral("bad"));
    }
    else if (!svc.serviceEnabled())
    {
        m_urlStatus->setText(QStringLiteral("○ 已关闭：生成图片链接时会自动开启"));
        m_urlStatus->setProperty("tone", QStringLiteral("idle"));
    }
    else
    {
        m_urlStatus->setText(QStringLiteral("○ 尚未启动：打开右侧「图片 URL」面板时自动启动"));
        m_urlStatus->setProperty("tone", QStringLiteral("idle"));
    }
    if (m_urlServiceSwitch && m_urlServiceSwitch->isChecked() != svc.serviceEnabled())
    {
        const QSignalBlocker blocker(m_urlServiceSwitch);
        m_urlServiceSwitch->setChecked(svc.serviceEnabled());
    }
    repolish(m_urlStatus);
}

void SettingsDialog::saveUrlShareSettings()
{
    if (!m_urlPort || !m_urlExpiry || !m_urlMaxSize)
        return;
    urlshare::Settings st = urlshare::loadSettings(); // 保留未在本页暴露的字段（如首次确认）
    st.port = m_urlPort->value();
    st.publicBase = m_urlPublicBase->text().trimmed();
    while (st.publicBase.endsWith(QLatin1Char('/')))
        st.publicBase.chop(1);
    st.shareMode = m_urlShareFolder->isChecked() ? urlshare::ShareFolder : urlshare::SharePerImage;
    st.linkStyle = m_urlLinkRaw->isChecked() ? urlshare::LinkRaw : urlshare::LinkViewer;
    st.expiryHours = m_urlExpiry->currentData().toInt();
    st.maxSizeMb = m_urlMaxSize->currentData().toInt();
    st.keepOldOnRegen = m_urlRegenKeep->isChecked();
    st.stripExif = m_urlStripExif->isChecked();
    st.markdownCopy = m_urlCopyMarkdown->isChecked();
    st.rememberRecords = m_urlRemember->isChecked();
    urlshare::saveSettings(st);
    if (m_urlRememberWarn)
        m_urlRememberWarn->setVisible(!st.rememberRecords);
    urlshare::ShareService::instance().reloadConfig();
    updateUrlShareStatus();
}

// ---- 大模型 ----------------------------------------------------------------

void SettingsDialog::buildModelPage()
{
    QVBoxLayout *v = nullptr;
    auto *scroll = pageShell(&v);

    v->addWidget(pageHeader(QStringLiteral("大模型"),
                            QStringLiteral("识别与翻译都走这一套 OpenAI 兼容接口。")));

    v->addWidget(sectionLabel(QStringLiteral("接口")));
    QVBoxLayout *cardLayout = nullptr;
    auto *frame = card(&cardLayout);
    QFormLayout *form = cardForm(cardLayout);

    m_aiUrl = new QLineEdit(frame);
    m_aiUrl->setPlaceholderText(QStringLiteral("https://api.openai.com/v1"));
    m_aiUrl->setToolTip(QStringLiteral("填到版本号为止即可，自动补 /chat/completions"));
    form->addRow(QStringLiteral("接口地址"), m_aiUrl);

    m_aiModel = new QLineEdit(frame);
    m_aiModel->setPlaceholderText(QStringLiteral("gpt-4o / qwen-vl-max / glm-4v …"));
    form->addRow(QStringLiteral("模型 ID"), m_aiModel);

    m_aiKey = new QLineEdit(frame);
    m_aiKey->setPlaceholderText(QStringLiteral("sk-…"));
    m_aiKey->setEchoMode(QLineEdit::Password);
    form->addRow(QStringLiteral("API Key"), m_aiKey);

    auto *keyRow = new QHBoxLayout();
    auto *show = new QCheckBox(QStringLiteral("显示 Key"), frame);
    connect(show, &QCheckBox::toggled, m_aiKey, [this](bool on)
            { m_aiKey->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password); });
    keyRow->addWidget(show);
    keyRow->addStretch(1);
    form->addRow(QString(), keyRow);

    auto *testRow = new QHBoxLayout();
    auto *testBtn = new QPushButton(QStringLiteral("检测连接与多模态"), frame);
    testRow->addWidget(testBtn);
    testRow->addStretch(1);
    form->addRow(QString(), testRow);

    m_aiHint = hintLabel(QString());
    m_aiHint->setParent(frame);
    form->addRow(QString(), m_aiHint);
    v->addWidget(frame);

    // —— 网络与证书：企业网关 / 代理 / OpenSSL 运行库自检 ——
    v->addWidget(sectionLabel(QStringLiteral("网络与证书")));
    QVBoxLayout *netLayout = nullptr;
    auto *netCard = card(&netLayout);

    m_aiSystemProxy = new QCheckBox(QStringLiteral("遵循系统代理（Clash / V2Ray 等）"), netCard);
    m_aiSystemProxy->setToolTip(
        QStringLiteral("Qt 默认不读 Windows 代理设置。开着代理却直连，表现就是一直超时。"));
    netLayout->addWidget(m_aiSystemProxy);

    m_aiTrustCert = new QCheckBox(QStringLiteral("信任自签名证书（公司内网网关）"), netCard);
    m_aiTrustCert->setToolTip(QStringLiteral(
        "跳过证书链校验，只对自签 / 内部 CA 的网关有意义。开启后该接口的传输不再防中间人。"));
    netLayout->addWidget(m_aiTrustCert);

    m_tlsStatus = hintLabel(QString());
    m_tlsStatus->setParent(netCard);
    netLayout->addWidget(m_tlsStatus);
    v->addWidget(netCard);

    v->addWidget(sectionLabel(QStringLiteral("说明")));
    QVBoxLayout *noteLayout = nullptr;
    auto *noteCard = card(&noteLayout);
    noteLayout->addWidget(
        hintLabel(QStringLiteral("兼容 OpenAI / DeepSeek / 通义千问 / GLM / OpenRouter / Ollama。"
                                 "识图需要多模态模型，可先点上方「检测连接与多模态」验证。")));
    v->addWidget(noteCard);
    v->addStretch(1);

    const ai::Config c = ai::loadConfig();
    m_aiUrl->setText(c.url);
    m_aiModel->setText(c.model);
    m_aiKey->setText(c.key);
    m_aiSystemProxy->setChecked(c.systemProxy);
    m_aiTrustCert->setChecked(c.trustAnyCert);

    // 直接告诉用户 HTTPS 到底能不能用，别让 "TLS initialization failed" 落到请求阶段
    if (ai::tlsAvailable())
    {
        m_tlsStatus->setText(QStringLiteral("HTTPS 可用（%1）").arg(ai::tlsVersion()));
    }
    else
    {
        m_tlsStatus->setText(ai::tlsProblem());
        m_tlsStatus->setStyleSheet(QStringLiteral("color: %1;").arg(theme::danger().name()));
    }

    // 检测用页面上正在编辑的值，不必先保存
    connect(
        testBtn, &QPushButton::clicked, frame,
        [this, testBtn]()
        {
            ai::Config cfg;
            cfg.url = m_aiUrl->text().trimmed();
            cfg.model = m_aiModel->text().trimmed();
            cfg.key = m_aiKey->text().trimmed();
            cfg.systemProxy = m_aiSystemProxy->isChecked();
            cfg.trustAnyCert = m_aiTrustCert->isChecked();
            if (!cfg.configured())
            {
                m_aiHint->setStyleSheet(QStringLiteral("color: %1;").arg(theme::danger().name()));
                m_aiHint->setText(QStringLiteral("三项都填写后再检测"));
                return;
            }
            testBtn->setEnabled(false);
            m_aiHint->setStyleSheet(QString());
            m_aiHint->setText(QStringLiteral("检测中…"));
            ai::Client::instance().testConnection(
                cfg, m_aiHint,
                [this, testBtn](bool ok, const QString &text)
                {
                    testBtn->setEnabled(true);
                    m_aiHint->setStyleSheet(
                        ok ? QString() : QStringLiteral("color: %1;").arg(theme::danger().name()));
                    m_aiHint->setText(text);
                });
        });

    m_modelPage = scroll;
    addPage(QStringLiteral("ai"), QStringLiteral("大模型"), scroll);
}

// ---- 外观与窗口 ------------------------------------------------------------

void SettingsDialog::buildAppearancePage()
{
    QVBoxLayout *v = nullptr;
    auto *scroll = pageShell(&v);

    v->addWidget(
        pageHeader(QStringLiteral("外观与窗口"),
                   QStringLiteral("主题、各级字号、窗口元素与 AI 浮层尺寸，改动即时生效。")));

    // —— 外观 ——
    v->addWidget(sectionLabel(QStringLiteral("外观")));
    QVBoxLayout *themeLayout = nullptr;
    auto *themeCard = card(&themeLayout);
    QFormLayout *themeForm = cardForm(themeLayout);
    m_themeCombo = new QComboBox(themeCard);
    m_themeCombo->setObjectName(QStringLiteral("settingsThemeCombo"));
    m_themeCombo->setMinimumWidth(180);
    for (const theme::Info &info : theme::available())
        m_themeCombo->addItem(info.name, info.id);
    m_themeCombo->setCurrentIndex(m_themeCombo->findData(theme::currentId()));
    connect(m_themeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), themeCard,
            [this](int idx) { emit themeRequested(m_themeCombo->itemData(idx).toString()); });
    themeForm->addRow(QStringLiteral("主题皮肤"), m_themeCombo);
    v->addWidget(themeCard);

    // —— 字号（统一字号阶梯） ——
    // 放在「主题皮肤」正下方、其余窗口设置之前：同属外观且即时可见，
    // 每个界面元素都只引用这 6 档字号，改任意一档后全部界面同步变化。
    // 用紧凑的 spinbox 网格（一行 3 个）代替滑杆：字号少调、数值直观，
    // 也避免「字号越大滑杆反而越短」的错觉（各档 range 不同所致）。
    v->addWidget(sectionLabel(QStringLiteral("字号")));
    QVBoxLayout *fontLayout = nullptr;
    auto *fontCard = card(&fontLayout);

    const theme::FontSizes curFonts = theme::fontSizes();
    struct FontLevel
    {
        const char *label;
        const char *objName;
        const char *tip;
        int min;
        int max;
        int value;
    };
    const FontLevel levels[] = {
        {"页面标题", "settingsFontPage", "设置页、关于窗口等整屏主标题（默认 16px）", 9, 32,
         curFonts.page},
        {"条目标题", "settingsFontItem",
         "对话框标题、URL 行名称、AI 浮层卡标题、空状态标题（默认 14px）", 9, 32, curFonts.item},
        {"正文与控件", "settingsFontBody", "正文、输入框、下拉框、复选框与所有按钮（默认 13px）", 9,
         32, curFonts.body},
        {"辅助信息", "settingsFontSmall", "提示语、表头、列表计数、直方图刻度与状态栏（默认 12px）",
         9, 32, curFonts.small},
        {"徽标标签", "settingsFontHint", "「当前 / 历史」徽标、状态胶囊等极短标签（默认 11px）", 9,
         32, curFonts.hint},
        {"等宽文本", "settingsFontMono", "URL 地址框与 Hex 视图（默认 13px）", 9, 32,
         curFonts.mono},
    };

    // 应用当前 spinbox 值：立即重刷整窗样式
    const auto applyFonts = [this]()
    {
        if (m_fontSpins.size() != 6)
            return;
        theme::FontSizes fs;
        fs.page = m_fontSpins.at(0)->value();
        fs.item = m_fontSpins.at(1)->value();
        fs.body = m_fontSpins.at(2)->value();
        fs.small = m_fontSpins.at(3)->value();
        fs.hint = m_fontSpins.at(4)->value();
        fs.mono = m_fontSpins.at(5)->value();
        theme::setFontSizes(fs);
    };

    auto *fontGrid = new QGridLayout();
    fontGrid->setContentsMargins(0, 0, 0, 0);
    fontGrid->setHorizontalSpacing(12);
    fontGrid->setVerticalSpacing(6);
    for (int i = 0; i < 6; ++i)
    {
        const FontLevel &lv = levels[i];
        auto *nameLabel = new QLabel(QString::fromUtf8(lv.label), fontCard);
        nameLabel->setToolTip(QString::fromUtf8(lv.tip));
        nameLabel->setProperty("compact", true);

        auto *spin = new QSpinBox(fontCard);
        spin->setObjectName(QString::fromLatin1(lv.objName));
        spin->setRange(lv.min, lv.max);
        spin->setSingleStep(1);
        spin->setValue(lv.value);
        spin->setSuffix(QStringLiteral(" px"));
        spin->setToolTip(QString::fromUtf8(lv.tip));
        spin->setFixedWidth(92);

        fontGrid->addWidget(nameLabel, i / 3, (i % 3) * 2);
        fontGrid->addWidget(spin, i / 3, (i % 3) * 2 + 1);
        m_fontSpins.append(spin);
        connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), this,
                [applyFonts](int) { applyFonts(); });
    }
    fontLayout->addLayout(fontGrid);

    auto *fontFoot = new QHBoxLayout();
    fontFoot->setSpacing(10);
    fontFoot->addWidget(
        hintLabel(QStringLiteral("各档字号即时生效并自动记住；数值为 100% 缩放下的逻辑像素，"
                                 "高分屏由系统统一放大。")),
        1);
    m_fontReset = new QPushButton(QStringLiteral("恢复默认"), fontCard);
    m_fontReset->setObjectName(QStringLiteral("settingsFontReset"));
    m_fontReset->setProperty("compact", true);
    m_fontReset->setToolTip(QStringLiteral("恢复为 16 / 14 / 13 / 12 / 11 / 13 px"));
    m_fontReset->setFocusPolicy(Qt::NoFocus);
    fontFoot->addWidget(m_fontReset, 0, Qt::AlignBottom);
    fontLayout->addLayout(fontFoot);
    v->addWidget(fontCard);

    connect(m_fontReset, &QPushButton::clicked, this,
            [this, applyFonts]()
            {
                const theme::FontSizes d = theme::defaultFontSizes();
                const int vals[6] = {d.page, d.item, d.body, d.small, d.hint, d.mono};
                for (int i = 0; i < m_fontSpins.size() && i < 6; ++i)
                {
                    const QSignalBlocker b(m_fontSpins.at(i));
                    m_fontSpins.at(i)->setValue(vals[i]);
                }
                applyFonts();
            });

    // —— 窗口 ——
    v->addWidget(sectionLabel(QStringLiteral("窗口")));
    QVBoxLayout *winLayout = nullptr;
    auto *winCard = card(&winLayout);
    auto *winGrid = new QGridLayout();
    winGrid->setContentsMargins(0, 0, 0, 0);
    winGrid->setHorizontalSpacing(18);
    winGrid->setVerticalSpacing(8);
    m_chkToolbar = new QCheckBox(QStringLiteral("显示工具栏"), winCard);
    m_chkFilmstrip = new QCheckBox(QStringLiteral("显示缩略图条"), winCard);
    m_chkPin = new QCheckBox(QStringLiteral("窗口置顶"), winCard);
    m_chkRecursive = new QCheckBox(QStringLiteral("打开文件夹时包含子文件夹"), winCard);
    m_chkRecursive->setObjectName(QStringLiteral("settingsRecursiveFolder"));
    m_chkRecursive->setToolTip(
        QStringLiteral("勾选后，「打开文件夹」会一并列出所有子文件夹里的图片"));
    auto *maxRow = new QHBoxLayout();
    maxRow->setSpacing(6);
    maxRow->addWidget(new QLabel(QStringLiteral("单次加载上限"), winCard));
    m_folderMaxImages = new QSpinBox(winCard);
    m_folderMaxImages->setObjectName(QStringLiteral("settingsFolderMaxImages"));
    m_folderMaxImages->setRange(0, 100000);
    m_folderMaxImages->setSingleStep(500);
    const QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
    m_chkRecursive->setChecked(st.value(QStringLiteral("folder/recursive"), false).toBool());
    m_folderMaxImages->setValue(st.value(QStringLiteral("folder/maxImages"), 5000).toInt());
    m_folderMaxImages->setSpecialValueText(QStringLiteral("不设上限"));
    m_folderMaxImages->setSuffix(QStringLiteral(" 张"));
    m_folderMaxImages->setFixedWidth(120);
    m_folderMaxImages->setToolTip(
        QStringLiteral("递归打开文件夹时最多加载多少张图片；0 表示不设上限"));
    maxRow->addWidget(m_folderMaxImages);
    maxRow->addStretch(1);

    winGrid->addWidget(m_chkToolbar, 0, 0);
    winGrid->addWidget(m_chkFilmstrip, 0, 1);
    winGrid->addWidget(m_chkPin, 1, 0);
    winGrid->addWidget(m_chkRecursive, 1, 1);
    winGrid->addLayout(maxRow, 2, 0, 1, 2);
    winGrid->setColumnStretch(0, 1);
    winGrid->setColumnStretch(1, 1);
    winLayout->addLayout(winGrid);
    v->addWidget(winCard);

    // 即改即生效：交回主窗口同步到对应菜单动作（动作 handler 负责落盘）
    connect(m_chkToolbar, &QCheckBox::toggled, this, &SettingsDialog::toolbarRequested);
    connect(m_chkFilmstrip, &QCheckBox::toggled, this, &SettingsDialog::filmstripRequested);
    connect(m_chkPin, &QCheckBox::toggled, this, &SettingsDialog::pinRequested);
    connect(m_chkRecursive, &QCheckBox::toggled, this, &SettingsDialog::recursiveFolderRequested);
    connect(m_folderMaxImages, QOverload<int>::of(&QSpinBox::valueChanged), this,
            &SettingsDialog::folderMaxImagesRequested);

    // —— AI 结果浮层 ——
    v->addWidget(sectionLabel(QStringLiteral("AI 结果浮层")));
    QVBoxLayout *aiLayout = nullptr;
    auto *aiCard = card(&aiLayout);
    QFormLayout *aiForm = cardForm(aiLayout);

    m_cardWidthVal = new QLabel(aiCard);
    m_cardWidthVal->setObjectName(QStringLiteral("settingsValue"));
    m_cardWidthVal->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_cardWidthVal->setMinimumWidth(52);
    m_cardWidth = new QSlider(Qt::Horizontal, aiCard);
    m_cardWidth->setObjectName(QStringLiteral("settingsCardWidth"));
    m_cardWidth->setRange(aicard::kWidthMin, aicard::kWidthMax);
    m_cardWidth->setSingleStep(10);
    m_cardWidth->setPageStep(40);
    m_cardWidth->setValue(aicard::preferredWidth());
    auto *widthRow = new QHBoxLayout();
    widthRow->setSpacing(10);
    widthRow->addWidget(m_cardWidth, 1);
    widthRow->addWidget(m_cardWidthVal);
    aiForm->addRow(QStringLiteral("浮层宽度"), widthRow);

    m_cardHeightVal = new QLabel(aiCard);
    m_cardHeightVal->setObjectName(QStringLiteral("settingsValue"));
    m_cardHeightVal->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_cardHeightVal->setMinimumWidth(52);
    m_cardHeight = new QSlider(Qt::Horizontal, aiCard);
    m_cardHeight->setObjectName(QStringLiteral("settingsCardHeight"));
    m_cardHeight->setRange(aicard::kHeightMin, aicard::kHeightMax);
    m_cardHeight->setPageStep(10);
    m_cardHeight->setValue(aicard::preferredHeightPct());
    auto *heightRow = new QHBoxLayout();
    heightRow->setSpacing(10);
    heightRow->addWidget(m_cardHeight, 1);
    heightRow->addWidget(m_cardHeightVal);
    aiForm->addRow(QStringLiteral("浮层高度"), heightRow);

    m_cardWidthVal->setText(QStringLiteral("%1 px").arg(m_cardWidth->value()));
    m_cardHeightVal->setText(QStringLiteral("%1%").arg(m_cardHeight->value()));

    const auto applyCardSize = [this]()
    {
        const int w = m_cardWidth->value();
        const int pct = m_cardHeight->value();
        m_cardWidthVal->setText(QStringLiteral("%1 px").arg(w));
        m_cardHeightVal->setText(QStringLiteral("%1%").arg(pct));
        aicard::setPreferredSize(w, pct);
        emit aiCardLayoutChanged();
    };
    connect(m_cardWidth, &QSlider::valueChanged, this, [applyCardSize](int) { applyCardSize(); });
    connect(m_cardHeight, &QSlider::valueChanged, this, [applyCardSize](int) { applyCardSize(); });

    aiLayout->addWidget(
        hintLabel(QStringLiteral("高度按画布高度的百分比设上限：结果越长越接近该高度，"
                                 "结果较短时只长到够用，不会空出半屏。拖动浮层顶部可移动位置。")));
    v->addWidget(aiCard);

    // —— 工具栏按钮 ——
    v->addWidget(sectionLabel(QStringLiteral("工具栏按钮")));
    QVBoxLayout *tbLayout = nullptr;
    auto *tbCard = card(&tbLayout);
    tbLayout->addWidget(hintLabel(QStringLiteral("勾选显示、取消隐藏；勾选后工具栏立即重建。")));
    auto *tbWrap = new QWidget(tbCard);
    m_tbGrid = new QGridLayout(tbWrap);
    m_tbGrid->setContentsMargins(0, 2, 0, 0);
    m_tbGrid->setHorizontalSpacing(18);
    m_tbGrid->setVerticalSpacing(7);
    tbLayout->addWidget(tbWrap);
    v->addWidget(tbCard);

    v->addStretch(1);

    addPage(QStringLiteral("appearance"), QStringLiteral("外观与窗口"), scroll);
}

void SettingsDialog::setToolbarButtons(const QStringList &ids, const QStringList &labels,
                                       const QStringList &cats)
{
    if (!m_tbGrid)
        return;
    m_tbIds = ids;

    // 先按分类出现顺序归组（保持主窗口传入的组内顺序）
    QStringList catOrder;
    for (const QString &c : cats)
    {
        if (!catOrder.contains(c))
            catOrder << c;
    }

    QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
    int row = 0;
    for (const QString &cat : catOrder)
    {
        auto *head = new QLabel(cat, m_tbGrid->parentWidget());
        head->setObjectName(QStringLiteral("settingsGroup"));
        m_tbGrid->addWidget(head, row++, 0, 1, 4);
        int col = 0;
        for (int i = 0; i < ids.size(); ++i)
        {
            if (cats.at(i) != cat)
                continue;
            auto *box = new QCheckBox(labels.at(i), m_tbGrid->parentWidget());
            box->setProperty("tbId", ids.at(i));
            box->setChecked(
                st.value(QStringLiteral("toolbar/btn/%1").arg(ids.at(i)), true).toBool());
            connect(box, &QCheckBox::toggled, this,
                    [this, box](bool on)
                    {
                        QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
                        st.setValue(
                            QStringLiteral("toolbar/btn/%1").arg(box->property("tbId").toString()),
                            on);
                        emit toolbarLayoutChanged();
                    });
            m_tbGrid->addWidget(box, row, col);
            if (++col == 4)
            {
                col = 0;
                ++row;
            }
        }
        if (col != 0)
            ++row;
        ++row; // 组间留一行空隙
    }
}

// ---- 文件关联 ----------------------------------------------------------------

void SettingsDialog::buildAssocPage()
{
    // 内嵌 AssocPanel：注册表读写、分组勾选、系统设置跳转都在面板里
    auto *page = new QWidget();
    page->setObjectName(QStringLiteral("settingsPage"));
    auto *v = new QVBoxLayout(page);
    v->setContentsMargins(22, 16, 22, 0);
    v->setSpacing(6);
    v->addWidget(pageHeader(QStringLiteral("文件关联"), QString()));

    auto *panel = new AssocPanel(page);
    v->addWidget(panel, 1);

    addPage(QStringLiteral("link"), QStringLiteral("文件关联"), page);
}

// ---- 保存 --------------------------------------------------------------------

void SettingsDialog::saveAll()
{
    ai::Config c = ai::loadConfig(); // 保留未在本页暴露的字段
    c.url = m_aiUrl->text().trimmed();
    c.model = m_aiModel->text().trimmed();
    c.key = m_aiKey->text().trimmed();
    c.systemProxy = m_aiSystemProxy->isChecked();
    c.trustAnyCert = m_aiTrustCert->isChecked();
    ai::saveConfig(c);

    m_saveHint->setText(
        QStringLiteral("已保存（%1）")
            .arg(QDateTime::currentDateTime().toString(QStringLiteral("hh:mm:ss"))));
}
