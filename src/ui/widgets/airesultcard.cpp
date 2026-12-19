#include "ui/widgets/airesultcard.h"

#include "core/ai_session.h"
#include "ui/icons.h"

#include <QApplication>
#include <QCoreApplication>
#include <QClipboard>
#include <QEvent>
#include <QFontMetrics>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

namespace
{
constexpr int kMargin = 16;
constexpr int kTextMin = 72;
// 标题 / 状态 / 按钮行等除正文之外的固定开销（量过实际界面，留一点余量）
constexpr int kChromeHeight = 112;

QString elide(const QLabel *label, const QString &text, int width)
{
    return QFontMetrics(label->font()).elidedText(text, Qt::ElideMiddle, qMax(80, width));
}
} // namespace

namespace aicard
{

int preferredWidth()
{
    QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
    return qBound(kWidthMin, st.value(QStringLiteral("aiCard/width"), kWidthDefault).toInt(),
                  kWidthMax);
}

int preferredHeightPct()
{
    QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
    return qBound(kHeightMin, st.value(QStringLiteral("aiCard/heightPct"), kHeightDefault).toInt(),
                  kHeightMax);
}

void setPreferredSize(int width, int heightPct)
{
    QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
    st.setValue(QStringLiteral("aiCard/width"), qBound(kWidthMin, width, kWidthMax));
    st.setValue(QStringLiteral("aiCard/heightPct"), qBound(kHeightMin, heightPct, kHeightMax));
}

} // namespace aicard

AiResultCard::AiResultCard(ai::Session *session, QWidget *parent)
    : QFrame(parent), m_session(session)
{
    setObjectName(QStringLiteral("aiResultCard"));
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_StyledBackground, true);

    auto *shadow = new QGraphicsDropShadowEffect(this);
    shadow->setBlurRadius(28);
    shadow->setOffset(0, 8);
    shadow->setColor(QColor(0, 0, 0, 80));
    setGraphicsEffect(shadow);

    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(12, 10, 12, 10);
    col->setSpacing(7);

    // —— 标题行（拖动区）——
    m_head = new QWidget(this);
    m_head->setObjectName(QStringLiteral("aiCardHead"));
    m_head->setCursor(Qt::SizeAllCursor);
    m_head->setToolTip(QStringLiteral("按住拖动结果卡"));
    auto *headRow = new QHBoxLayout(m_head);
    headRow->setContentsMargins(0, 0, 0, 0);
    headRow->setSpacing(6);

    m_title = new QLabel(m_head);
    m_title->setObjectName(QStringLiteral("aiCardTitle"));
    m_title->setTextInteractionFlags(Qt::NoTextInteraction);
    // 让按在标题文字上的鼠标事件直接落到标题行，拖动不会漏掉前半段
    m_title->setAttribute(Qt::WA_TransparentForMouseEvents);
    headRow->addWidget(m_title, 1);

    m_close = new QToolButton(m_head);
    m_close->setObjectName(QStringLiteral("aiCardClose"));
    m_close->setIcon(icons::pixmap(QStringLiteral("win_close"), 12));
    m_close->setIconSize(QSize(12, 12));
    m_close->setFixedSize(22, 22);
    m_close->setAutoRaise(true);
    m_close->setFocusPolicy(Qt::NoFocus);
    m_close->setToolTip(QStringLiteral("关闭结果卡（Esc）"));
    m_close->setCursor(Qt::ArrowCursor);
    headRow->addWidget(m_close);
    col->addWidget(m_head);

    // —— 归属提示：结果不属于当前图时出现 ——
    m_badge = new QLabel(this);
    m_badge->setObjectName(QStringLiteral("aiCardBadge"));
    m_badge->setWordWrap(true);
    m_badge->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_badge->setVisible(false);
    col->addWidget(m_badge);

    // —— 正文 ——
    m_text = new QPlainTextEdit(this);
    m_text->setObjectName(QStringLiteral("aiCardText"));
    m_text->setReadOnly(true);
    m_text->setFrameShape(QFrame::NoFrame);
    m_text->setMinimumHeight(kTextMin);
    m_text->setFocusPolicy(Qt::ClickFocus); // 只在点进来选字时才拿焦点
    m_text->setPlaceholderText(QStringLiteral("识别 / 翻译结果会显示在这里"));
    col->addWidget(m_text, 1);

    // —— 状态行 ——
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("aiCardStatus"));
    m_status->setWordWrap(true);
    m_status->setProperty("aiState", QStringLiteral("normal"));
    col->addWidget(m_status);

    // —— 动作行 ——
    auto *actions = new QHBoxLayout();
    actions->setContentsMargins(0, 0, 0, 0);
    actions->setSpacing(6);

    const auto makeBtn = [this](const QString &text, const QString &tip)
    {
        auto *b = new QPushButton(text, this);
        b->setObjectName(QStringLiteral("aiCardBtn"));
        b->setFocusPolicy(Qt::NoFocus);
        b->setCursor(Qt::PointingHandCursor);
        b->setToolTip(tip);
        return b;
    };
    m_copySrc = makeBtn(QStringLiteral("复制原文"), QStringLiteral("复制识别出的原文"));
    m_copyTrans = makeBtn(QStringLiteral("复制译文"), QStringLiteral("只复制译文"));
    m_translate = makeBtn(QStringLiteral("翻译"), QStringLiteral("把原文翻译成目标语言"));
    m_retry = makeBtn(QStringLiteral("重试"), QStringLiteral("重新识别（可用工作台里的修正说明）"));
    m_cancel = makeBtn(QStringLiteral("取消"), QStringLiteral("中止这次请求，保留已有结果"));
    m_expand =
        makeBtn(QStringLiteral("展开"), QStringLiteral("在右侧工作台里查看原文 / 译文与修正重试"));

    actions->addWidget(m_copySrc);
    actions->addWidget(m_copyTrans);
    actions->addWidget(m_translate);
    actions->addWidget(m_retry);
    actions->addWidget(m_cancel);
    actions->addStretch(1);
    actions->addWidget(m_expand);
    col->addLayout(actions);

    m_tick = new QTimer(this);
    m_tick->setInterval(200);
    connect(m_tick, &QTimer::timeout, this, &AiResultCard::updateStatusOnly);

    connect(m_close, &QToolButton::clicked, this, &AiResultCard::dismiss);
    connect(m_copySrc, &QPushButton::clicked, this,
            [this]()
            {
                if (!m_session->sourceText().isEmpty())
                    QApplication::clipboard()->setText(m_session->sourceText());
                m_status->setText(QStringLiteral("原文已复制"));
            });
    connect(m_copyTrans, &QPushButton::clicked, this,
            [this]()
            {
                if (!m_session->translatedText().isEmpty())
                    QApplication::clipboard()->setText(m_session->translatedText());
                m_status->setText(QStringLiteral("译文已复制"));
            });
    connect(m_translate, &QPushButton::clicked, this, [this]() { m_session->runTranslate(); });
    connect(m_retry, &QPushButton::clicked, this, [this]() { m_session->retryOcr(QString()); });
    connect(m_cancel, &QPushButton::clicked, this, [this]() { m_session->cancel(); });
    connect(m_expand, &QPushButton::clicked, this, [this]() { emit expandRequested(); });
    connect(m_session, &ai::Session::changed, this, &AiResultCard::refresh);

    m_head->installEventFilter(this);
    if (parent)
        parent->installEventFilter(this);
    hide();
    refresh();
}

bool AiResultCard::isOpen() const
{
    return isVisible();
}

void AiResultCard::present()
{
    refresh();
    relayout();
    show();
    raise();
    if (m_session->busy() && !m_tick->isActive())
        m_tick->start();
}

void AiResultCard::dismiss()
{
    if (!isVisible())
        return;
    m_tick->stop();
    hide();
    emit dismissed();
}

bool AiResultCard::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_head)
    {
        switch (event->type())
        {
        case QEvent::MouseButtonPress:
        {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton)
            {
                beginDrag(me->globalPos());
                return true;
            }
            break;
        }
        case QEvent::MouseMove:
        {
            auto *me = static_cast<QMouseEvent *>(event);
            if (m_dragging && (me->buttons() & Qt::LeftButton))
            {
                dragTo(me->globalPos());
                return true;
            }
            break;
        }
        case QEvent::MouseButtonRelease:
            if (m_dragging)
            {
                m_dragging = false;
                m_userMoved = true;
                // 拖动期间跳过的尺寸重算在这里补一次（位置保持不动）
                relayout();
                return true;
            }
            break;
        default:
            break;
        }
    }
    if (watched == parentWidget() && event->type() == QEvent::Resize)
    {
        if (!m_dragging && isVisible())
            relayout();
        raise();
    }
    return QFrame::eventFilter(watched, event);
}

void AiResultCard::beginDrag(const QPoint &globalPos)
{
    m_dragging = true;
    m_pressGlobal = globalPos;
    m_startPos = pos(); // 父坐标系里的当前位置
}

void AiResultCard::dragTo(const QPoint &globalPos)
{
    QWidget *p = parentWidget();
    if (!p)
        return;
    // 差量式拖动：目标位置 = 按下时的位置 + 鼠标位移。
    // 不掺入尺寸 / 边框 / DPI 换算，拖动过程中即使卡片重新布局也不会跑偏。
    const QPoint delta = globalPos - m_pressGlobal;
    QPoint target = m_startPos + delta;
    // 标题行至少留 60px 可抓、顶部不越过画布上沿
    const int minX = -width() + 60;
    const int maxX = qMax(minX, p->width() - 60);
    const int maxY = qMax(0, p->height() - 30);
    target.setX(qBound(minX, target.x(), maxX));
    target.setY(qBound(0, target.y(), maxY));
    move(target);
}

void AiResultCard::wheelEvent(QWheelEvent *event)
{
    // 卡片是画布的子控件：滚轮在这里没人管就会冒泡到 Canvas，
    // 那里的滚轮语义是「缩放图片」—— 结果看长文时整张图跟着放大缩小。
    // 所以滚轮只服务正文区，滚到头也在这里吃掉，不再往上冒。
    if (m_text)
    {
        QCoreApplication::sendEvent(m_text, event);
        if (event->isAccepted())
            return;
    }
    event->accept();
}

void AiResultCard::applyLayoutSettings()
{
    if (isVisible())
        relayout();
}

void AiResultCard::relayout()
{
    QWidget *p = parentWidget();
    if (!p || m_dragging)
        return;

    // 宽度取设置值，但不超出画布（窗口很窄时仍留出左右边距）
    const int avail = qMax(240, p->width() - 2 * kMargin);
    const int w = qMin(aicard::preferredWidth(), avail);
    setFixedWidth(w);

    // 高度上限 = 画布高度的百分比（设置项）；正文拿走扣掉标题 / 状态 / 按钮后的余量
    const int maxH =
        qMax(kChromeHeight + kTextMin, int(p->height() * aicard::preferredHeightPct() / 100.0));
    const int textMax = qMax(kTextMin, maxH - kChromeHeight);

    // 正文的自然高度：短文本贴内容，长文本吃到上限（其余内部滚动）
    int textNatural = kTextMin;
    if (!m_bodyCache.isEmpty())
    {
        const int docH = int(m_text->document()->size().height()) + 12;
        textNatural = qBound(kTextMin, docH, textMax);
    }
    m_text->setFixedHeight(textNatural);

    // 旧实现把百分比当「上限」用：短结果的 sizeHint 顶不到上限，
    // 于是拖高度滑杆完全没反应（宽度是 setFixedWidth，所以立即可见）。
    // 现在取「内容自然高度」与「上限」的中点：短结果不会被拉成半张空卡片，
    // 同时高度滑杆一动就能看见卡片变高 / 变矮；长结果本来就顶到上限。
    const int naturalH = layout()->sizeHint().height();
    int h = naturalH;
    if (naturalH < maxH)
        h = naturalH + (maxH - naturalH) / 2;
    h = qMax(naturalH, qMin(h, maxH)); // 画布太小时宁可超上限，也别把内容压坏

    // 多出来的高度交给正文区（滚动区变大 = 一次能多看几行），不在底部留白
    const int textH = qBound(textNatural, textNatural + (h - naturalH), textMax);
    m_text->setFixedHeight(textH);
    resize(w, h);

    if (!m_userMoved)
    {
        move(qMax(0, p->width() - w - kMargin), qMax(0, p->height() - h - kMargin));
    }
    else
    {
        m_title->setText(elide(m_title, m_fullTitle, width() - 80));
        QPoint pos = this->pos();
        pos.setX(qBound(0, pos.x(), qMax(0, p->width() - w)));
        pos.setY(qBound(0, pos.y(), qMax(0, p->height() - h)));
        move(pos);
    }
}

void AiResultCard::refresh()
{
    const bool busy = m_session->busy();
    const bool belongs = m_session->belongsToCurrent();

    m_fullTitle =
        m_session->resultTitle().isEmpty() ? m_session->currentTitle() : m_session->resultTitle();
    if (m_fullTitle.isEmpty())
        m_fullTitle = QStringLiteral("AI 结果");
    m_title->setText(elide(m_title, m_fullTitle, width() - 80));
    m_title->setToolTip(m_fullTitle);

    if (!belongs)
    {
        const QString owner = m_session->resultTitle().isEmpty() ? QStringLiteral("另一张图")
                                                                 : m_session->resultTitle();
        m_badge->setText(
            QStringLiteral("此结果属于 %1，当前已是另一张图 · 翻译 / 重试已停用").arg(owner));
    }
    m_badge->setVisible(!belongs);

    // 浮层正文只放「当前要看的那个结果」：翻译完成后是译文，识别完成后是原文。
    // 不再拼「【原文】」「【译文 · xx】」这类标签——译文语言改放状态行，
    // 需要原文对照时点「展开」到工作台（那里是原文 / 译文分栏）。
    QString body;
    if (m_session->hasTranslation())
        body = m_session->translatedText();
    else if (!m_session->sourceText().isEmpty())
        body = m_session->sourceText();
    if (body != m_bodyCache)
    {
        m_bodyCache = body;
        m_text->setPlainText(body);
        m_text->verticalScrollBar()->setValue(m_text->verticalScrollBar()->minimum());
    }

    m_status->setProperty("aiState", m_session->state() == ai::Session::State::Failed
                                         ? QStringLiteral("error")
                                         : QStringLiteral("normal"));
    m_status->style()->unpolish(m_status);
    m_status->style()->polish(m_status);

    updateStatusOnly();
    setButtons();

    if (busy && !m_tick->isActive())
        m_tick->start();
    else if (!busy)
        m_tick->stop();

    if (isVisible())
        relayout();
}

void AiResultCard::updateStatusOnly()
{
    const qint64 ms = m_session->elapsedMs();
    QString text;
    if (m_session->busy())
    {
        text = QStringLiteral("%1中… %2s · 可取消")
                   .arg(m_session->jobLabel())
                   .arg(ms / 1000.0, 0, 'f', 1);
    }
    else if (m_session->state() == ai::Session::State::Failed)
    {
        text = m_session->error();
    }
    else if (m_session->hasTranslation())
    {
        // 正文只剩译文，语言信息挪到状态行
        const QString lang = m_session->translatedLang();
        text = lang.isEmpty() ? QStringLiteral("识别 + 翻译完成 · %1s").arg(ms / 1000.0, 0, 'f', 1)
                              : QStringLiteral("识别 + 翻译完成（%1）· %2s")
                                    .arg(lang)
                                    .arg(ms / 1000.0, 0, 'f', 1);
    }
    else if (m_session->hasSource())
    {
        text = QStringLiteral("识别完成 · %1s").arg(ms / 1000.0, 0, 'f', 1);
    }
    else
    {
        text = QStringLiteral("还没有结果");
    }
    if (m_session->state() == ai::Session::State::Failed)
        text = QStringLiteral("失败：%1（已保留上次结果）").arg(m_session->error());
    m_status->setText(text);
}

void AiResultCard::setButtons()
{
    const bool busy = m_session->busy();
    const bool belongs = m_session->belongsToCurrent();
    const bool hasSrc = m_session->hasSource();
    const bool hasTr = m_session->hasTranslation();

    m_copySrc->setEnabled(hasSrc);
    m_copyTrans->setVisible(hasTr);
    m_copyTrans->setEnabled(hasTr);

    m_translate->setVisible(!busy);
    m_translate->setEnabled(hasSrc && belongs);
    m_retry->setVisible(!busy && hasSrc);
    m_retry->setEnabled(belongs);
    m_cancel->setVisible(busy);
    m_expand->setEnabled(!busy);
}
