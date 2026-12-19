#pragma once

#include <QAbstractButton>

class QVariantAnimation;

// ---------------------------------------------------------------------------
// 胶囊开关（自绘）
//
// 为什么不用 QCheckBox / QPushButton：
//   Qt5.15 的 QSS 没有 :unchecked 选择器，勾选态只能靠动态属性绕，
//   而且原生指示器在深浅两套皮肤下都得单独重画。这里干脆整只自绘，
//   颜色全部取自 theme::tokens()，主题切换时自己 update()。
//
// 交互与 QAbstractButton 一致：点击 / 空格切换，toggled(bool) 信号照发。
// ---------------------------------------------------------------------------
class ToggleSwitch : public QAbstractButton
{
    Q_OBJECT

public:
    explicit ToggleSwitch(QWidget *parent = nullptr);

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QVariantAnimation *m_anim = nullptr;
    qreal m_pos = 0.0; // 0 = 关，1 = 开（动画插值用）
    bool m_hover = false;
};
