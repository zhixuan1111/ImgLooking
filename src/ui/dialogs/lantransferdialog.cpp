#include "ui/dialogs/lantransferdialog.h"

#include "core/lanshare/qrcode.h"
#include "core/lanshare/service.h"
#include "core/lanshare/sender.h"
#include "core/lanshare/webupload.h"
#include "ui/dialogs/framelessdialog.h"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/widgets/toggleswitch.h"

#include <QStyle>

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QHostAddress>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QTabWidget>
#include <QStyledItemDelegate>
#include <QTcpSocket>
#include <QTimer>
#include <QVBoxLayout>

using lanshare::LanDiscovery;

namespace
{
constexpr qint64 kRequestCountdownMs = 30 * 1000;

QString humanSize(qint64 bytes)
{
    if (bytes >= 1024 * 1024)
        return QStringLiteral("%1 MB").arg(QString::number(bytes / 1048576.0, 'f', 1));
    if (bytes >= 1024)
        return QStringLiteral("%1 KB").arg(int(bytes / 1024));
    return QStringLiteral("%1 B").arg(qint64(bytes));
}

// 进度卡片一行放不下长文件名，先按字符数截（QLabel 自己不会省略号）
QString shortName(const QString &name, int max = 26)
{
    if (name.size() <= max)
        return name;
    return name.left(max - 1) + QChar(0x2026);
}

// 设备行自绘：绿点 + 名称 + IP 两行。
// QListWidgetItem 只能一个字号一种颜色，做不出「名称深、IP 浅」的两行；
// 行高固定 46，上一版那种第二行被行高裁掉的问题不会再出现。
class DeviceDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
    {
        return QSize(0, 46);
    }

    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &idx) const override
    {
        const style::Tokens &t = theme::tokens();
        const bool sel = opt.state & QStyle::State_Selected;
        const bool hov = opt.state & QStyle::State_MouseOver;
        const QRect r = opt.rect;

        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        if (sel)
            p->fillRect(r, t.selection);
        else if (hov)
            p->fillRect(r, t.hover);

        // 在线圆点
        p->setPen(Qt::NoPen);
        p->setBrush(t.primary);
        p->drawEllipse(QPointF(r.left() + 12, r.center().y()), 3.0, 3.0);

        QFont nf = opt.font;
        nf.setPixelSize(t.fontBody);
        QFont iof = opt.font;
        iof.setPixelSize(t.fontSmall);
        const QFontMetrics nm(nf);
        const QFontMetrics im(iof);

        const int x = r.left() + 24;
        const int wText = qMax(20, r.right() - x - 8);
        const int hName = nm.height();
        const int hIp = im.height();
        const int yTop = r.center().y() - (hName + hIp + 2) / 2;

        p->setFont(nf);
        p->setPen(sel ? t.selectionText : t.text);
        p->drawText(QRect(x, yTop, wText, hName), Qt::AlignLeft | Qt::AlignVCenter,
                    nm.elidedText(idx.data(Qt::UserRole + 2).toString(), Qt::ElideRight, wText));
        p->setFont(iof);
        p->setPen(sel ? t.selectionText : t.textFaint);
        p->drawText(QRect(x, yTop + hName + 2, wText, hIp), Qt::AlignLeft | Qt::AlignVCenter,
                    im.elidedText(idx.data(Qt::UserRole + 3).toString(), Qt::ElideRight, wText));
        p->restore();
    }
};
} // namespace

LanTransferDialog::LanTransferDialog(QWidget *parent) : FramelessDialog(parent)
{
    setTitleText(QStringLiteral("局域网传图"));
    resize(640, 460);
    setMinimumSize(560, 400);

    auto *root = bodyLayout();
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("lanTabs"));
    root->addWidget(m_tabs);

    auto *pcTab = new QWidget(m_tabs);
    auto *pcRoot = new QVBoxLayout(pcTab);
    pcRoot->setContentsMargins(14, 12, 14, 12);
    pcRoot->setSpacing(10);
    m_tabs->addTab(pcTab, QStringLiteral("电脑互传"));

    // —— 顶部：允许接收（胶囊开关）+ 保存位置（胶囊）+ 本机信息 ——
    auto *top = new QHBoxLayout;
    top->setSpacing(8);
    m_recvToggle = new ToggleSwitch(this);
    m_recvToggle->setToolTip(
        QStringLiteral("打开后本机才会出现在其它设备的列表里；关闭面板不影响"));
    m_recvToggle->setChecked(LanShareService::instance()->receiveEnabled());
    connect(m_recvToggle, &QAbstractButton::toggled, this,
            [](bool on) { LanShareService::instance()->setReceiveEnabled(on); });
    m_recvLabel = new QLabel(QStringLiteral("允许接收"), this);
    QFont recvFont = m_recvLabel->font();
    recvFont.setWeight(QFont::Medium);
    m_recvLabel->setFont(recvFont);
    m_recvLabel->setCursor(Qt::PointingHandCursor); // 点文字等同点开关
    m_recvLabel->installEventFilter(this);

    // 保存位置：做成浅灰胶囊，只露最后一级目录名，点它改目录
    m_saveChip = new QFrame(this);
    m_saveChip->setProperty("role", "chipButton");
    m_saveChip->setCursor(Qt::PointingHandCursor);
    m_saveChip->installEventFilter(this);
    auto *chipLay = new QHBoxLayout(m_saveChip);
    chipLay->setContentsMargins(8, 3, 8, 3);
    chipLay->setSpacing(5);
    auto *chipIcon = new QLabel(m_saveChip);
    chipIcon->setPixmap(icons::pixmap(QStringLiteral("folder"), 13, theme::textFaint()));
    chipIcon->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_saveDirLabel = new QLabel(m_saveChip);
    m_saveDirLabel->setProperty("role", "secondary");
    m_saveDirLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *chipHint = new QLabel(QStringLiteral("修改"), m_saveChip);
    chipHint->setProperty("role", "hint");
    chipHint->setAttribute(Qt::WA_TransparentForMouseEvents);
    chipLay->addWidget(chipIcon);
    chipLay->addWidget(m_saveDirLabel);
    chipLay->addWidget(chipHint);

    m_selfLabel = new QLabel(this);
    m_selfLabel->setProperty("role", "secondary");
    updateSelfLabel();
    // 换 WiFi / 插拔网线后 IP 会变：定时重算，不用重启软件
    m_selfTick = new QTimer(this);
    m_selfTick->setInterval(2000);
    connect(m_selfTick, &QTimer::timeout, this,
            [this]()
            {
                updateSelfLabel();
                updateWebPage();
            });
    m_selfTick->start();
    top->addWidget(m_recvToggle);
    top->addWidget(m_recvLabel);
    top->addSpacing(4);
    top->addWidget(m_saveChip);
    top->addStretch();
    top->addWidget(m_selfLabel);
    pcRoot->addLayout(top);

    // —— 中部：左设备列表 / 右传输区 ——
    auto *split = new QHBoxLayout;
    split->setSpacing(10);

    auto *leftCol = new QVBoxLayout;
    leftCol->setSpacing(6);
    m_deviceCount = new QLabel(this);
    m_deviceCount->setProperty("role", "secondary");
    leftCol->addWidget(m_deviceCount);
    m_devices = new QListWidget(this);
    m_devices->setSelectionMode(QAbstractItemView::SingleSelection);
    m_devices->setMinimumWidth(226);
    m_devices->setMouseTracking(true); // 悬停高亮
    m_devices->setUniformItemSizes(true);
    m_devices->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_devices->setItemDelegate(new DeviceDelegate(m_devices));
    connect(m_devices, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem *)
            {
                emit currentImageRequested(); // MainWindow 回填当前图（没有则清空）
                sendToCurrentDevice();        // 双击设备 = 发送当前正在看的这张
            });
    leftCol->addWidget(m_devices, 1);
    auto *manual = new QPushButton(QStringLiteral("手动添加 IP…"), this);
    connect(manual, &QPushButton::clicked, this, &LanTransferDialog::addManualIp);
    leftCol->addWidget(manual);
    split->addLayout(leftCol, 5);

    auto *rightCol = new QVBoxLayout;
    rightCol->setSpacing(6);
    auto *transferTitle = new QLabel(QStringLiteral("传输"), this);
    transferTitle->setProperty("role", "secondary");
    rightCol->addWidget(transferTitle);

    m_stack = new QStackedWidget(this);

    // 页 0：空态（给一句下一步引导，别只留一句灰字）
    auto *emptyPage = new QWidget(this);
    auto *emptyRoot = new QVBoxLayout(emptyPage);
    emptyRoot->setContentsMargins(0, 0, 0, 0);
    emptyRoot->setSpacing(6);
    auto *emptyIcon = new QLabel(emptyPage);
    emptyIcon->setPixmap(icons::pixmap(QStringLiteral("info"), 26, theme::placeholderIcon()));
    emptyIcon->setAlignment(Qt::AlignCenter);
    m_emptyLabel = new QLabel(QStringLiteral("无进行中的传输"), emptyPage);
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setProperty("role", "secondary");
    m_emptyHint = new QLabel(QStringLiteral("选择左侧设备，再点下方发送按钮"), emptyPage);
    m_emptyHint->setAlignment(Qt::AlignCenter);
    m_emptyHint->setProperty("role", "hint");
    emptyRoot->addStretch(1);
    emptyRoot->addWidget(emptyIcon);
    emptyRoot->addWidget(m_emptyLabel);
    emptyRoot->addWidget(m_emptyHint);
    emptyRoot->addStretch(1);
    m_stack->addWidget(emptyPage);

    // 页 1：请求卡片（来源 / 摘要 / 文件清单 / 操作 + 倒计时）
    auto *reqCard = new QFrame(this);
    reqCard->setProperty("role", "card");
    auto *reqRoot = new QVBoxLayout(reqCard);
    reqRoot->setContentsMargins(14, 12, 14, 12);
    reqRoot->setSpacing(6);
    reqRoot->addStretch(1);
    m_reqTitle = new QLabel(reqCard);
    m_reqTitle->setProperty("role", "secondary");
    m_reqSummary = new QLabel(reqCard);
    QFont summaryFont = m_reqSummary->font();
    summaryFont.setWeight(QFont::Medium);
    m_reqSummary->setFont(summaryFont);
    m_reqFiles = new QLabel(reqCard);
    m_reqFiles->setProperty("role", "hint");
    m_reqFiles->setWordWrap(false);
    m_reqCountdown = new QLabel(reqCard);
    m_reqCountdown->setProperty("role", "hint");
    auto *reqBtns = new QHBoxLayout;
    reqBtns->setSpacing(8);
    auto *acceptBtn = new QPushButton(QStringLiteral("接收"), reqCard);
    acceptBtn->setProperty("accent", true);
    acceptBtn->setCursor(Qt::PointingHandCursor);
    auto *rejectBtn = new QPushButton(QStringLiteral("拒绝"), reqCard);
    rejectBtn->setCursor(Qt::PointingHandCursor);
    reqBtns->addWidget(acceptBtn);
    reqBtns->addWidget(rejectBtn);
    reqBtns->addStretch();
    reqBtns->addWidget(m_reqCountdown);
    reqRoot->addWidget(m_reqTitle);
    reqRoot->addWidget(m_reqSummary);
    reqRoot->addSpacing(2);
    reqRoot->addWidget(m_reqFiles);
    reqRoot->addSpacing(4);
    reqRoot->addLayout(reqBtns);
    reqRoot->addStretch(1);
    connect(acceptBtn, &QPushButton::clicked, this, &LanTransferDialog::acceptRequest);
    connect(rejectBtn, &QPushButton::clicked, this, &LanTransferDialog::rejectRequest);
    m_stack->addWidget(reqCard);

    // 页 2：进度卡片（三行：状态+取消 / 进度条+百分比 / 速度+已传）
    auto *progCard = new QFrame(this);
    progCard->setProperty("role", "card");
    auto *progRoot = new QVBoxLayout(progCard);
    progRoot->setContentsMargins(14, 12, 14, 12);
    progRoot->setSpacing(8);
    progRoot->addStretch(1); // 内容垂直居中，卡片不留单侧大空洞
    auto *cancelBtn = new QPushButton(QStringLiteral("取消"), progCard);
    cancelBtn->setCursor(Qt::PointingHandCursor);
    auto *headRow = new QHBoxLayout;
    headRow->setSpacing(8);
    m_progressText = new QLabel(progCard);
    m_progressText->setWordWrap(false);
    // 长文件名不能把卡片撑宽：忽略自身宽度诉求，由上面的 shortName() 截断
    m_progressText->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    headRow->addWidget(m_progressText, 1);
    headRow->addWidget(cancelBtn);
    auto *barRow = new QHBoxLayout;
    barRow->setSpacing(8);
    m_progressBar = new QProgressBar(progCard);
    m_progressBar->setTextVisible(false);
    m_progressBar->setFixedHeight(8);
    m_progressPercent = new QLabel(progCard);
    m_progressPercent->setProperty("role", "hint");
    m_progressPercent->setFixedWidth(38);
    m_progressPercent->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    barRow->addWidget(m_progressBar, 1);
    barRow->addWidget(m_progressPercent);
    auto *footRow = new QHBoxLayout;
    footRow->setSpacing(8);
    m_progressSpeed = new QLabel(progCard);
    m_progressSpeed->setProperty("role", "hint");
    m_progressBytes = new QLabel(progCard);
    m_progressBytes->setProperty("role", "hint");
    m_progressBytes->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    footRow->addWidget(m_progressSpeed, 1);
    footRow->addWidget(m_progressBytes);
    progRoot->addLayout(headRow);
    progRoot->addLayout(barRow);
    progRoot->addLayout(footRow);
    progRoot->addStretch(1);
    connect(cancelBtn, &QPushButton::clicked, this,
            [this]()
            {
                if (m_receiving && !m_token.isEmpty())
                    LanShareService::instance()->cancelReceive(m_token);
                else
                    LanShareService::instance()->rawSender()->cancel();
                showIdleCard();
            });
    m_stack->addWidget(progCard);

    m_stack->setCurrentIndex(0);
    rightCol->addWidget(m_stack, 1);
    split->addLayout(rightCol, 4);
    pcRoot->addLayout(split, 1);

    // —— 底部：只放「发什么」（保存位置已上移到开关后面）——
    auto *bottom = new QHBoxLayout;
    bottom->setSpacing(8);
    m_sendCurrent = new QPushButton(QStringLiteral("发送当前图片"), this);
    m_sendAll = new QPushButton(QStringLiteral("发送全部图片"), this);
    m_sendFiles = new QPushButton(QStringLiteral("发送文件…"), this);
    m_sendCurrent->setProperty("accent", true);
    for (QPushButton *b : {m_sendCurrent, m_sendAll, m_sendFiles})
        b->setCursor(Qt::PointingHandCursor);
    m_sendAll->setEnabled(false); // 只有 >1 张时才有意义（由 setOpenImageCount 决定）
    auto *bottomHint = new QLabel(QStringLiteral("双击设备 = 发送当前图片"), this);
    bottomHint->setProperty("role", "hint");
    setSaveDirLabel(LanShareService::instance()->saveDir());
    bottom->addWidget(m_sendCurrent);
    bottom->addWidget(m_sendAll);
    bottom->addWidget(m_sendFiles);
    bottom->addStretch();
    bottom->addWidget(bottomHint);
    pcRoot->addLayout(bottom);

    connect(m_sendCurrent, &QPushButton::clicked, this,
            [this]()
            {
                emit currentImageRequested(); // MainWindow 同步回填 m_pending
                sendToCurrentDevice();
            });
    connect(m_sendAll, &QPushButton::clicked, this,
            [this]()
            {
                emit openImagesRequested(); // MainWindow 同步回填全部打开的图片
                sendToCurrentDevice();
            });
    connect(m_sendFiles, &QPushButton::clicked, this,
            [this]()
            {
                const QStringList files =
                    QFileDialog::getOpenFileNames(this, QStringLiteral("选择要发送的文件"),
                                                  QString(), QStringLiteral("所有文件 (*.*)"));
                if (files.isEmpty())
                    return;
                setPendingFiles(files);
                sendToCurrentDevice();
            });

    // —— 跨设备上传页：二维码 + 网址 + 开关 ——
    auto *webTab = new QWidget(m_tabs);
    auto *webRoot = new QVBoxLayout(webTab);
    webRoot->setContentsMargins(14, 12, 14, 12);
    webRoot->setSpacing(10);
    m_tabs->addTab(webTab, QStringLiteral("跨设备上传"));

    auto *webHead = new QHBoxLayout;
    webHead->setSpacing(8);
    auto *webTitle = new QLabel(QStringLiteral("跨设备上传"), webTab);
    QFont webFont = webTitle->font();
    webFont.setWeight(QFont::Medium);
    webTitle->setFont(webFont);
    m_webToggle = new ToggleSwitch(webTab);
    m_webToggle->setObjectName(QStringLiteral("lanWebToggle"));
    m_webToggle->setToolTip(
        QStringLiteral("打开后会在 9000 端口托管上传网页；关闭即停止监听，不影响电脑互传"));
    m_webToggle->setChecked(LanShareService::instance()->webUploadEnabled());
    connect(m_webToggle, &QAbstractButton::toggled, this,
            [this](bool on)
            {
                LanShareService::instance()->setWebUploadEnabled(on);
                updateWebPage();
            });
    m_webToggleLabel = new QLabel(QStringLiteral("允许跨设备上传"), webTab);
    m_webToggleLabel->setObjectName(QStringLiteral("lanWebToggleLabel"));
    m_webToggleLabel->setCursor(Qt::PointingHandCursor);
    m_webToggleLabel->installEventFilter(this);
    webHead->addWidget(webTitle);
    webHead->addStretch();
    webHead->addWidget(m_webToggle);
    webHead->addWidget(m_webToggleLabel);
    webRoot->addLayout(webHead);

    auto *webCard = new QFrame(webTab);
    webCard->setProperty("role", "card");
    auto *cardRoot = new QHBoxLayout(webCard);
    cardRoot->setContentsMargins(16, 14, 16, 14);
    cardRoot->setSpacing(16);
    m_qrLabel = new QLabel(webCard);
    m_qrLabel->setObjectName(QStringLiteral("lanWebQr"));
    m_qrLabel->setFixedSize(168, 168);
    m_qrLabel->setAlignment(Qt::AlignCenter);
    m_qrLabel->setProperty("role", "qrCard");
    cardRoot->addWidget(m_qrLabel);

    auto *infoCol = new QVBoxLayout;
    infoCol->setSpacing(6);
    auto *urlRow = new QHBoxLayout;
    urlRow->setSpacing(8);
    m_webUrlLabel = new QLabel(webCard);
    m_webUrlLabel->setObjectName(QStringLiteral("lanWebUrl"));
    m_webUrlLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_webUrlLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    QFont urlFont = m_webUrlLabel->font();
    urlFont.setWeight(QFont::Medium);
    m_webUrlLabel->setFont(urlFont);
    m_webCopyBtn = new QPushButton(QStringLiteral("复制网址"), webCard);
    m_webCopyBtn->setObjectName(QStringLiteral("lanWebCopy"));
    m_webCopyBtn->setCursor(Qt::PointingHandCursor);
    urlRow->addWidget(m_webUrlLabel, 1);
    urlRow->addWidget(m_webCopyBtn);
    connect(m_webCopyBtn, &QPushButton::clicked, this,
            [this]()
            {
                const QString url = LanShareService::instance()->webUploadUrl();
                if (url.isEmpty())
                    return;
                QApplication::clipboard()->setText(url);
                m_webCopyBtn->setText(QStringLiteral("已复制"));
                QTimer::singleShot(1800, m_webCopyBtn,
                                   [this]() { m_webCopyBtn->setText(QStringLiteral("复制网址")); });
            });

    auto *tip1 = new QLabel(
        QStringLiteral("手机 / 平板 / 电脑连同一局域网，扫码或打开上方网址即可上传图片"), webCard);
    tip1->setProperty("role", "secondary");
    tip1->setWordWrap(true);
    auto *tip2 = new QLabel(QStringLiteral("选图后电脑弹出「接收」确认（30 秒）"), webCard);
    tip2->setProperty("role", "secondary");
    auto *tip3 = new QLabel(QStringLiteral("单批最多 200 张 / 500 MB · 仅本机局域网"), webCard);
    tip3->setProperty("role", "hint");
    infoCol->addLayout(urlRow);
    infoCol->addWidget(tip1);
    infoCol->addWidget(tip2);
    infoCol->addWidget(tip3);
    infoCol->addStretch(1);
    cardRoot->addLayout(infoCol, 1);
    webRoot->addWidget(webCard);

    m_webStatusLabel = new QLabel(webTab);
    m_webStatusLabel->setObjectName(QStringLiteral("lanWebStatus"));
    m_webStatusLabel->setProperty("role", "hint");
    webRoot->addWidget(m_webStatusLabel);
    webRoot->addStretch(1);
    updateWebPage();

    // 请求倒计时
    m_countdown = new QTimer(this);
    m_countdown->setInterval(100);
    m_left = 0;
    connect(m_countdown, &QTimer::timeout, this,
            [this]()
            {
                m_left -= m_countdown->interval();
                if (m_left <= 0)
                {
                    m_countdown->stop();
                    rejectRequest(); // 与右下角提示条同语义：超时 = 默认拒绝
                    return;
                }
                m_reqCountdown->setText(
                    QStringLiteral("%1 秒后自动拒绝").arg(int((m_left + 999) / 1000)));
            });

    // 服务信号
    auto *svc = LanShareService::instance();
    connect(svc, &LanShareService::devicesChanged, this, &LanTransferDialog::refreshDevices);
    connect(svc, &LanShareService::receiveProgress, this,
            [this](const QString &, int index, qint64 rec, qint64 total)
            {
                if (m_stack->currentIndex() != 2 || !m_receiving)
                    return;
                updateProgressUi(rec, total);
                // 速度按单文件算：rec 是当前文件的字节数，时钟必须同文件对齐，
                // 否则跨文件累计会把 MB/s 算成几十 KB/s（实测踩坑）
                if (index != m_speedFileIndex)
                {
                    m_speedFileIndex = index;
                    m_speedClock.restart();
                }
                if (!m_speedClock.isValid())
                    m_speedClock.start();
                const qint64 el = m_speedClock.elapsed();
                if (el > 400)
                    m_progressSpeed->setText(humanSize(el > 1000 ? rec * 1000 / el : 0) +
                                             QStringLiteral("/s"));
                m_progressBytes->setText(
                    QStringLiteral("已收 %1 / %2").arg(humanSize(rec), humanSize(total)));
                m_progressText->setText(QStringLiteral("正在接收 %1 / %2 · %3")
                                            .arg(index + 1)
                                            .arg(m_reqCount)
                                            .arg(shortName(m_reqFileName)));
            });
    connect(svc, &LanShareService::sendProgress, this,
            [this](qint64 sent, qint64 total)
            {
                if (m_stack->currentIndex() != 2 || m_receiving)
                    return;
                updateProgressUi(sent, total);
            });
    connect(svc, &LanShareService::sendFileStarted, this,
            [this](int index, int count, const QString &name)
            {
                if (m_receiving)
                    return;
                m_reqCount = count;
                m_reqFileName = name;
                m_speedFileIndex = index;
                m_speedClock.restart();
                m_progressText->setText(QStringLiteral("正在发送 %1 / %2 · %3")
                                            .arg(index + 1)
                                            .arg(count)
                                            .arg(shortName(name)));
                m_progressSpeed->setText(QString());
                m_progressBytes->setText(QString());
            });
    // 接收完成/失败：进度卡片给结果定格，几秒后回到空态
    connect(svc, &LanShareService::receiveFinished, this,
            [this](const QString &token, int count, const QString &error, const QStringList &saved)
            {
                // 拒绝走 reject() 也会发 finished(0, "")，没有东西可展示
                if (!m_receiving || token != m_token ||
                    (error.isEmpty() && count == 0 && saved.isEmpty()))
                    return;
                m_token.clear();
                m_receiving = false;
                m_speedClock.invalidate();
                updateProgressUi(1, 1); // 满格定格
                m_progressText->setText(error.isEmpty()
                                            ? QStringLiteral("接收完成，共 %1 张图片").arg(count)
                                            : QStringLiteral("接收失败：%1").arg(error));
                m_progressSpeed->setText(QString());
                m_progressBytes->setText(QString());
                QTimer::singleShot(4000, this,
                                   [this]()
                                   {
                                       if (!m_receiving && m_token.isEmpty())
                                           showIdleCard();
                                   });
            });
    // 发送完成/失败：同样在卡片上给结果（此前只有状态栏提示，容易看不到）
    connect(svc, &LanShareService::sendFinished, this,
            [this](int count, const QString &error)
            {
                if (m_receiving)
                    return;
                m_speedClock.invalidate();
                updateProgressUi(1, 1);
                m_progressText->setText(error.isEmpty()
                                            ? QStringLiteral("发送完成，共 %1 个文件").arg(count)
                                            : QStringLiteral("发送失败：%1").arg(error));
                m_progressSpeed->setText(QString());
                m_progressBytes->setText(QString());
                QTimer::singleShot(4000, this,
                                   [this]()
                                   {
                                       if (!m_receiving && m_token.isEmpty())
                                           showIdleCard();
                                   });
            });
    m_speedClock.invalidate();

    refreshDevices();
    setSaveDirLabel(svc->saveDir());
    showIdleCard();
}

void LanTransferDialog::closeEvent(QCloseEvent *event)
{
    // 正在传输时确认中断；纯浏览状态直接关
    if (m_stack->currentIndex() == 2)
    {
        if (!msgbox::confirm(this, QStringLiteral("局域网传图"),
                             QStringLiteral("正在传输，关闭面板将中断本次传输。确定吗？")))
        {
            event->ignore();
            return;
        }
        if (m_receiving && !m_token.isEmpty())
            LanShareService::instance()->cancelReceive(m_token);
        else
            LanShareService::instance()->rawSender()->cancel();
    }
    m_countdown->stop();
    event->accept();
}

bool LanTransferDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_saveChip)
    {
        if (event->type() == QEvent::MouseButtonRelease)
        {
            pickSaveDir();
            return true;
        }
        if (event->type() == QEvent::Enter || event->type() == QEvent::Leave)
        {
            const bool on = event->type() == QEvent::Enter;
            m_saveChip->setProperty("hover", on);
            m_saveChip->style()->unpolish(m_saveChip);
            m_saveChip->style()->polish(m_saveChip);
        }
    }
    // 点「允许接收」四个字等同点开关本身
    if (watched == m_recvLabel && event->type() == QEvent::MouseButtonRelease)
    {
        m_recvToggle->toggle();
        return true;
    }
    if (watched == m_webToggleLabel && event->type() == QEvent::MouseButtonRelease)
    {
        m_webToggle->toggle();
        return true;
    }
    return FramelessDialog::eventFilter(watched, event);
}

void LanTransferDialog::refreshDevices()
{
    const QVector<LanDiscovery::Device> devs = LanShareService::instance()->devices();
    // 记住当前选中项：心跳每 2 秒重建列表，不保留选择会被强行拉回第一行
    const QString keep = m_devices->currentItem()
                             ? m_devices->currentItem()->data(Qt::UserRole).toString()
                             : QString();
    m_devices->clear();
    // 两行式：名称在上、IP 在下（由 DeviceDelegate 自绘，行高 46）
    const auto addDevice = [this](const LanDiscovery::Device &d, bool manual)
    {
        auto *it = new QListWidgetItem(m_devices);
        it->setSizeHint(QSize(0, 46));
        it->setData(Qt::UserRole, d.host);
        it->setData(Qt::UserRole + 1, d.port);
        it->setData(Qt::UserRole + 2, manual ? QStringLiteral("手动添加") : d.name);
        it->setData(Qt::UserRole + 3, d.host);
        it->setToolTip(
            manual ? QStringLiteral("手动添加的设备（已探测连通）\n%1 : %2").arg(d.host).arg(d.port)
                   : QStringLiteral("%1\n%2 : %3").arg(d.name, d.host).arg(d.port));
    };
    for (const LanDiscovery::Device &d : devs)
        addDevice(d, false);
    for (const LanDiscovery::Device &d : m_manual)
        addDevice(d, true);
    m_deviceCount->setText(QStringLiteral("附近设备 (%1)").arg(m_devices->count()));
    if (m_devices->count() > 0)
    {
        int row = 0;
        for (int i = 0; i < m_devices->count(); ++i)
        {
            if (m_devices->item(i)->data(Qt::UserRole).toString() == keep)
            {
                row = i;
                break;
            }
        }
        m_devices->setCurrentRow(row);
    }
    updateSelfLabel();
}

void LanTransferDialog::addManualIp()
{
    bool ok = false;
    const QString ip = QInputDialog::getText(this, QStringLiteral("手动添加设备"),
                                             QStringLiteral("输入对方 IPv4 地址："),
                                             QLineEdit::Normal, QString(), &ok)
                           .trimmed();
    if (!ok || ip.isEmpty())
        return;

    // 可达性探测：对方 TCP 端口范围 49501~49510 逐个试（约 2 秒）
    int found = 0;
    for (int p = 49501; p <= 49510 && !found; ++p)
    {
        QTcpSocket probe;
        probe.connectToHost(QHostAddress(ip), quint16(p));
        if (probe.waitForConnected(300))
            found = p;
    }
    if (!found)
    {
        msgbox::warning(this, QStringLiteral("手动添加设备"),
                        QStringLiteral("没有连通 %1（对方可能没有开启 ImgLooking，\n"
                                       "或没打开「允许接收」，或防火墙拦截了端口）。")
                            .arg(ip));
        return;
    }
    LanDiscovery::Device d;
    d.host = ip;
    d.port = found;
    d.name = QStringLiteral("已连接设备");
    for (int i = 0; i < m_manual.size(); ++i)
        if (m_manual.at(i).host == d.host && m_manual.at(i).port == d.port)
            m_manual.removeAt(i--);
    m_manual.append(d);
    refreshDevices();
}

void LanTransferDialog::sendToCurrentDevice()
{
    auto *it = m_devices->currentItem();
    if (!it)
    {
        emit notice(QStringLiteral("附近没有设备：请让对方打开面板并打开「允许接收」"), 6000);
        return;
    }
    if (m_pending.isEmpty())
    {
        emit notice(QStringLiteral("没有要发送的文件，请先点「发送当前图片」或「发送文件…」"),
                    6000);
        return;
    }
    LanDiscovery::Device dev;
    dev.host = it->data(Qt::UserRole).toString();
    dev.port = it->data(Qt::UserRole + 1).toInt();
    LanShareService::instance()->sendTo(dev, m_pending);
    m_receiving = false;
    m_token.clear();
    showProgressCard(QStringLiteral("正在连接 %1 …").arg(dev.host), m_pendingTotal);
}

void LanTransferDialog::showRequest(const QString &token, const QString &peer,
                                    const QVector<lanshare::IncomingFile> &files, qint64 total,
                                    qint64 remainingMs)
{
    m_token = token;
    m_receiving = true;
    m_reqCount = files.size();
    m_receivedNames.clear();
    QStringList shown;
    // 卡片高度有限，最多列 3 个文件，其余折成一行
    for (int i = 0; i < files.size() && i < 3; ++i)
        shown << QStringLiteral("%1 · %2").arg(files.at(i).name, humanSize(files.at(i).size));
    if (files.size() > 3)
        shown << QStringLiteral("… 等共 %1 个文件").arg(files.size());
    // 全是常见图片就叫「张图片」，混了别的格式就叫「个文件」，别把 exe 说成图片
    static const QStringList kPicExt = {
        QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png"),
        QStringLiteral("bmp"), QStringLiteral("gif"),  QStringLiteral("webp"),
        QStringLiteral("tif"), QStringLiteral("tiff"), QStringLiteral("svg"),
        QStringLiteral("ico"), QStringLiteral("heic"), QStringLiteral("avif"),
    };
    bool allPics = !files.isEmpty();
    for (const lanshare::IncomingFile &f : files)
    {
        if (!kPicExt.contains(QFileInfo(f.name).suffix().toLower()))
        {
            allPics = false;
            break;
        }
    }
    m_reqTitle->setText(QStringLiteral("来自 %1 的请求").arg(peer));
    m_reqSummary->setText(QStringLiteral("%1 %2 · 共 %3")
                              .arg(files.size())
                              .arg(allPics ? QStringLiteral("张图片") : QStringLiteral("个文件"))
                              .arg(humanSize(total)));
    m_reqFiles->setText(shown.join(QLatin1Char('\n')));
    m_left = remainingMs >= 0 ? remainingMs : kRequestCountdownMs;
    m_reqCountdown->setText(QStringLiteral("%1 秒后自动拒绝").arg(int((m_left + 999) / 1000)));
    m_countdown->start();
    updateProgressUi(0, total);
    m_tabs->setCurrentIndex(0); // 请求到达时切回电脑互传页，确保确认卡片可见
    m_stack->setCurrentIndex(1);
    QApplication::alert(this); // 任务栏闪烁，不抢焦点
}

void LanTransferDialog::showRequestPending(const QString &token, const QString &peer,
                                           const QStringList &names, qint64 total,
                                           qint64 remainingMs)
{
    QVector<lanshare::IncomingFile> files;
    const qint64 each = names.isEmpty() ? 0 : total / qint64(names.size());
    for (const QString &n : names)
    {
        lanshare::IncomingFile f;
        f.name = n;
        f.size = each;
        files.append(f);
    }
    showRequest(token, peer, files, total, remainingMs);
}

void LanTransferDialog::showReceiveProgress(const QString &token, const QString &peer,
                                            int fileCount, qint64 total)
{
    // 提示条「接收」直达：跳过请求卡片，直接进入接收进度
    m_token = token;
    m_receiving = true;
    m_reqCount = fileCount;
    m_reqFileName = QStringLiteral("…");
    m_tabs->setCurrentIndex(0);
    showProgressCard(QStringLiteral("正在接收来自 %1 的图片 …").arg(peer), total);
}

void LanTransferDialog::acceptRequest()
{
    m_countdown->stop();
    if (m_token.isEmpty())
        return;
    LanShareService::instance()->acceptRequest(m_token);
    showProgressCard(QStringLiteral("正在接收 …"), m_progressBar->maximum());
}

void LanTransferDialog::rejectRequest()
{
    m_countdown->stop();
    if (m_token.isEmpty())
        return;
    LanShareService::instance()->rejectRequest(m_token);
    m_token.clear();
    showIdleCard();
}

void LanTransferDialog::pickSaveDir()
{
    auto *svc = LanShareService::instance();
    const QString dir =
        QFileDialog::getExistingDirectory(this, QStringLiteral("选择接收保存位置"), svc->saveDir());
    if (dir.isEmpty())
        return;
    svc->setSaveDir(dir);
    setSaveDirLabel(dir);
}

void LanTransferDialog::setSaveDirLabel(const QString &dir)
{
    // 胶囊里只放最后一级目录名，完整路径进悬停提示（否则顶栏会被撑爆）
    QString name = QDir(dir).dirName();
    if (name.isEmpty())
        name = QDir::toNativeSeparators(dir);
    m_saveDirLabel->setText(QStringLiteral("保存到 %1").arg(name));
    m_saveChip->setToolTip(
        QStringLiteral("接收的文件保存到：\n%1\n点击可修改").arg(QDir::toNativeSeparators(dir)));
}

void LanTransferDialog::setPendingFiles(const QStringList &paths)
{
    m_pending = paths;
    m_pendingTotal = 0;
    for (const QString &p : paths)
        m_pendingTotal += QFileInfo(p).size();
}

void LanTransferDialog::setOpenImageCount(int count)
{
    m_openImageCount = count;
    m_sendAll->setText(QStringLiteral("发送全部图片 (%1)").arg(count));
    m_sendAll->setEnabled(count > 1);
    m_sendAll->setToolTip(
        count > 1 ? QStringLiteral("把主窗口当前打开的全部 %1 张图片一起发送").arg(count)
                  : QStringLiteral("当前只打开了一张图片"));
}

void LanTransferDialog::updateSelfLabel()
{
    auto *svc = LanShareService::instance();
    const QVector<LanDiscovery::Device> devs = svc->devices();
    // 有对端时按「同网段」取本机地址，比默认路由出口更贴近实际通信路径
    const QString ip = devs.isEmpty() ? LanShareService::localAddress()
                                      : LanShareService::localAddressForPeer(devs.first().host);
    m_selfLabel->setText(QStringLiteral("本机  %1 · %2").arg(LanShareService::selfName(), ip));
}

void LanTransferDialog::updateWebPage()
{
    auto *svc = LanShareService::instance();
    const QString url = svc->webUploadUrl();
    if (url.isEmpty())
    {
        m_webUrlLabel->setText(QStringLiteral("开启后显示上传网址"));
        m_qrLabel->setPixmap(QPixmap());
        m_qrLabel->setText(QStringLiteral("二维码"));
        m_webCopyBtn->setEnabled(false);
        m_webStatusLabel->setText(QStringLiteral("服务已关闭 · 开启后同局域网设备可扫码上传"));
        m_lastWebUrl.clear();
        return;
    }
    if (url != m_lastWebUrl)
    {
        m_lastWebUrl = url;
        m_webUrlLabel->setText(url);
        m_qrLabel->setText(QString());
        const QImage qr = qrcode::makeImage(url.toUtf8(), 160);
        if (!qr.isNull())
            m_qrLabel->setPixmap(QPixmap::fromImage(qr));
        m_webCopyBtn->setEnabled(true);
    }
    const int port = svc->rawWebUpload() ? svc->rawWebUpload()->port() : 0;
    QString status = QStringLiteral("服务已开启 · %1 端口").arg(port);
    if (port != svc->webUploadPort())
        status += QStringLiteral("（%1 被占用，已改用 %2）").arg(svc->webUploadPort()).arg(port);
    m_webStatusLabel->setText(status);
}

void LanTransferDialog::updateProgressUi(qint64 done, qint64 total)
{
    const qint64 maxV = qMax<qint64>(total, 1);
    m_progressBar->setMaximum(int(maxV));
    m_progressBar->setValue(int(qBound<qint64>(0, done, maxV)));
    m_progressPercent->setText(QStringLiteral("%1%").arg(int(done * 100 / maxV)));
}

void LanTransferDialog::showProgressCard(const QString &text, qint64 total)
{
    m_progressText->setText(text);
    updateProgressUi(0, total);
    m_progressSpeed->setText(QString());
    m_progressBytes->setText(QString());
    m_speedClock.restart();
    m_speedFileIndex = -1;
    m_stack->setCurrentIndex(2);
}

void LanTransferDialog::showIdleCard()
{
    m_stack->setCurrentIndex(0);
}
