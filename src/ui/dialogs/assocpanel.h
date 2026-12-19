#pragma once

#include <QVector>
#include <QWidget>

class QCheckBox;
class QLabel;
class QPushButton;
class QScrollArea;

// 文件关联面板：按分组勾选要把哪些扩展名设为系统默认用 ImgLooking 打开。
// 嵌入「设置 → 文件关联」页使用（不再有独立对话框）。
// 每个扩展名旁边显示当前关联状态；被 Windows UserChoice 锁定的会标注出来
// （写入不生效，需在系统设置里手动改），并提供一键跳转。
//
// 数据模型：所有扩展名复选框压平成一个 QVector<QCheckBox *>，分组只记下标区间，
// 扩展名本身挂在 widget 的 "ext" 属性上。刻意不把 QString 放进 QVector 的元素
// 结构里——实测该组合下 vector 扩容会让元素里的 QString 变成空串（引用丢失），
// 只存裸指针就没有这个问题。
class AssocPanel : public QWidget
{
    Q_OBJECT

public:
    explicit AssocPanel(QWidget *parent = nullptr);

private slots:
    void onGroupToggled(); // 分组标题三态复选框点击：全选/全不选整组
    void onChildToggled(); // 组内复选框变化：同步分组三态
    void restoreRecommended();
    void applyChanges();

private:
    struct GroupRow
    {
        QCheckBox *header = nullptr;
        int begin = 0; // 在 m_boxes 中的起始下标
        int count = 0;
    };

    void buildUi();
    void refreshStatuses(); // 从注册表重读状态，更新各复选框的文字与提示
    void syncGroupState(const GroupRow &row);
    static QString extOf(const QCheckBox *box);
    int indexOfBox(const QCheckBox *box) const;

    QVector<QCheckBox *> m_boxes; // 扁平：只存指针，扩容无 COW 风险
    QVector<GroupRow> m_rows;     // 分组区间（POD，不含 QString）
    QLabel *m_banner = nullptr;
    QPushButton *m_settingsBtn = nullptr;
    QLabel *m_exeLabel = nullptr;
    QLabel *m_hint = nullptr;
    QScrollArea *m_scroll = nullptr;
};
