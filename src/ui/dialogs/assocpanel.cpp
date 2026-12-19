#include "ui/dialogs/assocpanel.h"

#include "core/assoc.h"
#include "ui/dialogs/framelessdialog.h" // msgbox
#include "ui/theme.h"

#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QToolTip>
#include <QVBoxLayout>
#include <QVariant>
#include <QWidget>

namespace
{

// 状态后缀：让用户在勾选前就知道影响面（应用后 refreshStatuses 会重写）
QString statusSuffix(const assoc::ExtState &st)
{
    switch (st.status)
    {
    case assoc::Status::Ours:
        return QStringLiteral("　·　已关联");
    case assoc::Status::Locked:
        return QStringLiteral("　·　系统默认「%1」").arg(st.owner);
    case assoc::Status::None:
        return QString();
    }
    return QString();
}

QString statusTooltip(const assoc::ExtState &st)
{
    switch (st.status)
    {
    case assoc::Status::Ours:
        return QStringLiteral("当前已由 ImgLooking 关联");
    case assoc::Status::Locked:
        return QStringLiteral("Windows 已记住这个扩展名的默认程序为「%1」，"
                              "且受系统保护（UserChoice），任何程序都无法直接改写。\n"
                              "应用后 ImgLooking 会出现在系统候选列表里，"
                              "再到 系统设置 → 应用 → 默认应用 搜索该扩展名，"
                              "选择 ImgLooking 即可生效。")
            .arg(st.owner);
    case assoc::Status::None:
        return st.owner == QStringLiteral("无关联")
                   ? QStringLiteral("当前没有默认打开程序")
                   : QStringLiteral("当前默认程序为「%1」，应用后将改为 ImgLooking").arg(st.owner);
    }
    return QString();
}

constexpr int kColumns = 4;

} // namespace

QString AssocPanel::extOf(const QCheckBox *box)
{
    return box ? box->property("ext").toString() : QString();
}

AssocPanel::AssocPanel(QWidget *parent) : QWidget(parent)
{
    buildUi();
    refreshStatuses();
}

void AssocPanel::buildUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(24, 10, 24, 12);
    root->setSpacing(10);

    auto *intro = new QLabel(
        QStringLiteral("勾选后，双击对应格式将用 ImgLooking 打开（仅当前用户，无需管理员权限）。"),
        this);
    intro->setProperty("dim", true);
    intro->setWordWrap(true);
    root->addWidget(intro);

    m_exeLabel = new QLabel(this);
    m_exeLabel->setProperty("dim", true);
    QFont small = m_exeLabel->font();
    small.setPixelSize(qMax(8, theme::tokens().fontSmall));
    m_exeLabel->setFont(small);
    root->addWidget(m_exeLabel);

    // 被锁定扩展名的提示条（默认隐藏）
    m_banner = new QLabel(this);
    m_banner->setWordWrap(true);
    m_banner->setStyleSheet(
        QStringLiteral("background:%1; border:1px solid %2; border-radius:4px; "
                       "padding:6px; color:%3;")
            .arg(theme::panelAlt().name(), theme::danger().name(), theme::text().name()));
    m_banner->hide();

    m_settingsBtn = new QPushButton(QStringLiteral("打开系统默认应用设置"), this);
    m_settingsBtn->hide();
    connect(m_settingsBtn, &QPushButton::clicked, this, []() { assoc::openDefaultAppsSettings(); });
    auto *bannerRow = new QHBoxLayout();
    bannerRow->setContentsMargins(0, 0, 0, 0);
    bannerRow->addWidget(m_banner, 1);
    bannerRow->addWidget(m_settingsBtn, 0, Qt::AlignTop);

    auto *inner = new QWidget(this);
    auto *innerLayout = new QVBoxLayout(inner);
    innerLayout->setContentsMargins(0, 0, 0, 0);
    innerLayout->setSpacing(10);

    const auto groups = assoc::groups();
    for (const assoc::Group &g : groups)
    {
        auto *frame = new QFrame(inner);
        frame->setStyleSheet(QStringLiteral("QFrame { background:%1; border:1px solid %2; "
                                            "border-radius:8px; }")
                                 .arg(theme::bg().name(), theme::border().name()));
        auto *gl = new QGridLayout(frame);
        gl->setContentsMargins(10, 8, 10, 8);
        gl->setHorizontalSpacing(18);
        gl->setVerticalSpacing(4);

        GroupRow row;
        row.begin = m_boxes.size();
        row.count = g.exts.size();
        row.header = new QCheckBox(g.title, frame);
        QFont hf = row.header->font();
        hf.setBold(true);
        row.header->setFont(hf);
        row.header->setTristate(true);
        connect(row.header, &QCheckBox::clicked, this, &AssocPanel::onGroupToggled);
        gl->addWidget(row.header, 0, 0, 1, kColumns);

        int col = 0, r = 1;
        for (const QString &ext : g.exts)
        {
            auto *box = new QCheckBox(QStringLiteral(".") + ext, frame);
            // 扩展名挂在属性上：既不依赖 QVector 元素里的 QString 存活，
            // 也不用去解析带状态后缀的显示文本
            box->setProperty("ext", ext);
            connect(box, &QCheckBox::toggled, this, &AssocPanel::onChildToggled);
            m_boxes << box;
            gl->addWidget(box, r, col);
            if (++col == kColumns)
            {
                col = 0;
                ++r;
            }
        }
        innerLayout->addWidget(frame);
        m_rows << row;
    }
    innerLayout->addStretch(1);

    m_scroll = new QScrollArea(this);
    m_scroll->setWidget(inner);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    root->addWidget(m_scroll, 1);
    root->addLayout(bannerRow);

    m_hint = new QLabel(this);
    m_hint->setProperty("dim", true);
    m_hint->setWordWrap(true);
    root->addWidget(m_hint);

    // 底部按钮：恢复推荐 | 弹性 | 应用
    auto *btnRow = new QHBoxLayout();
    auto *restore = new QPushButton(QStringLiteral("恢复推荐选择"), this);
    connect(restore, &QPushButton::clicked, this, &AssocPanel::restoreRecommended);
    btnRow->addWidget(restore);
    btnRow->addStretch(1);

    auto *applyBtn = new QPushButton(QStringLiteral("应用"), this);
    applyBtn->setProperty("accent", true);
    connect(applyBtn, &QPushButton::clicked, this, &AssocPanel::applyChanges);
    btnRow->addWidget(applyBtn);
    root->addLayout(btnRow);
}

void AssocPanel::refreshStatuses()
{
    m_exeLabel->setText(QStringLiteral("程序位置：%1").arg(assoc::exePath()));

    QStringList locked;
    for (QCheckBox *box : m_boxes)
    {
        const QString ext = extOf(box);
        const assoc::ExtState st = assoc::state(ext);
        box->setText(QStringLiteral(".%1%2").arg(ext, statusSuffix(st)));
        box->setToolTip(statusTooltip(st));
        // 锁定 + 已勾选：应用了也不会生效，收进提示条
        if (st.status == assoc::Status::Locked && box->isChecked())
            locked << QStringLiteral(".%1").arg(ext);
    }
    for (const GroupRow &row : m_rows)
        syncGroupState(row);

    if (locked.isEmpty())
    {
        m_banner->hide();
        m_settingsBtn->hide();
    }
    else
    {
        m_banner->setText(QStringLiteral("⚠ 以下扩展名已被 Windows 记住为其他程序（UserChoice，"
                                         "受系统保护、无法直接改写）：%1\n"
                                         "应用后请到 系统设置 → 应用 → 默认应用，"
                                         "在搜索框输入扩展名并选择 ImgLooking。")
                              .arg(locked.join(QStringLiteral("、"))));
        m_banner->show();
        m_settingsBtn->show();
    }
    m_hint->clear();
}

void AssocPanel::syncGroupState(const GroupRow &row)
{
    int checked = 0;
    for (int i = row.begin; i < row.begin + row.count; ++i)
        checked += m_boxes[i]->isChecked() ? 1 : 0;
    QSignalBlocker blocker(row.header);
    if (checked == 0)
        row.header->setCheckState(Qt::Unchecked);
    else if (checked == row.count)
        row.header->setCheckState(Qt::Checked);
    else
        row.header->setCheckState(Qt::PartiallyChecked);
}

int AssocPanel::indexOfBox(const QCheckBox *box) const
{
    for (int i = 0; i < m_boxes.size(); ++i)
    {
        if (m_boxes[i] == box)
            return i;
    }
    return -1;
}

void AssocPanel::onGroupToggled()
{
    for (const GroupRow &row : m_rows)
    {
        if (sender() != row.header)
            continue;
        // clicked 之后状态已切到下一个值；三态下 PartiallyChecked 也按「全选」处理
        const bool on = row.header->checkState() != Qt::Unchecked;
        const Qt::CheckState next = on ? Qt::Checked : Qt::Unchecked;
        for (int i = row.begin; i < row.begin + row.count; ++i)
        {
            QSignalBlocker blocker(m_boxes[i]);
            m_boxes[i]->setCheckState(next);
        }
        syncGroupState(row);
        return;
    }
}

void AssocPanel::onChildToggled()
{
    const int idx = indexOfBox(qobject_cast<QCheckBox *>(sender()));
    if (idx < 0)
        return;
    for (const GroupRow &row : m_rows)
    {
        if (idx >= row.begin && idx < row.begin + row.count)
        {
            syncGroupState(row);
            break;
        }
    }
    refreshStatuses(); // 锁定提示条随勾选实时更新
}

void AssocPanel::restoreRecommended()
{
    const auto groups = assoc::groups();
    for (int gi = 0; gi < m_rows.size() && gi < groups.size(); ++gi)
    {
        const GroupRow &row = m_rows[gi];
        const assoc::Group &g = groups[gi];
        for (int i = 0; i < row.count && i < g.exts.size(); ++i)
        {
            QCheckBox *box = m_boxes[row.begin + i];
            QSignalBlocker blocker(box);
            box->setChecked(g.recommended.contains(extOf(box)));
        }
        syncGroupState(row);
    }
    refreshStatuses();
}

void AssocPanel::applyChanges()
{
    QStringList toAssociate, toRemove;
    for (QCheckBox *box : m_boxes)
    {
        const QString ext = extOf(box);
        if (box->isChecked())
            toAssociate << ext;
        else if (assoc::state(ext).status == assoc::Status::Ours)
            toRemove << ext;
    }

    if (toAssociate.isEmpty() && toRemove.isEmpty())
    {
        m_hint->setText(QStringLiteral("没有需要更改的项。"));
        return;
    }

    // 有勾选但被锁定的项：提示它们需要系统确认，确认后继续应用
    //（注册仍会写入：ProgID、OpenWithProgids，让本程序出现在系统候选列表里）
    QStringList ineffective;
    for (const QString &ext : toAssociate)
    {
        if (assoc::state(ext).status == assoc::Status::Locked)
            ineffective << QStringLiteral(".%1").arg(ext);
    }
    if (!ineffective.isEmpty())
    {
        const bool go =
            msgbox::confirm(this, QStringLiteral("文件关联"),
                            QStringLiteral("以下扩展名已被 Windows 记住为其他程序（受系统保护），"
                                           "本次应用不能直接改变它们：%1\n"
                                           "仍会登记进系统候选列表，之后需在 系统设置 → 默认应用 "
                                           "里手动确认。继续吗？")
                                .arg(ineffective.join(QStringLiteral("、"))));
        if (!go)
            return;
    }

    QString error;
    if (!assoc::apply(toAssociate, toRemove, &error))
    {
        msgbox::warning(this, QStringLiteral("文件关联"),
                        error.isEmpty() ? QStringLiteral("写入注册表失败") : error);
        return;
    }

    refreshStatuses();

    // 用系统的权威解析（AssocQueryString）如实汇报：哪些真的生效了、
    // 哪些仍被 UserChoice 挡住——不假装成功
    QStringList notYet;
    int effective = 0;
    for (const QString &ext : toAssociate)
    {
        if (assoc::isOursEffective(ext))
            ++effective;
        else
            notYet << QStringLiteral(".%1").arg(ext);
    }
    QString msg =
        QStringLiteral("新关联 %1 项、解除 %2 项。").arg(toAssociate.size()).arg(toRemove.size());
    if (notYet.isEmpty())
    {
        msg += QStringLiteral("\n全部已生效：双击这些文件将用 ImgLooking 打开。");
        m_hint->setText(msg);
    }
    else
    {
        msg += QStringLiteral("\n已生效 %1 项；以下 %2 项被 Windows 锁定为其他程序，"
                              "需到 系统设置 → 应用 → 默认应用 里搜索扩展名后"
                              "选择 ImgLooking：%3")
                   .arg(effective)
                   .arg(notYet.size())
                   .arg(notYet.join(QStringLiteral("、")));
        m_hint->setText(msg);
        if (!assoc::openDefaultAppsSettings())
            m_hint->setText(m_hint->text() +
                            QStringLiteral("\n（未能自动打开系统设置，请手动前往）"));
    }
}
