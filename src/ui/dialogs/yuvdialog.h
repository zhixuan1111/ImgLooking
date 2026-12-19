#pragma once

#include "core/imaging.h"
#include "framelessdialog.h"

class QComboBox;
class QLabel;
class QSpinBox;
class QTimer;
class QCheckBox;

// 打开裸 YUV 时的参数对话框（带实时预览）
class YuvOpenDialog : public FramelessDialog
{
    Q_OBJECT

public:
    YuvOpenDialog(const QString &path, const YuvSpec &defaults, QWidget *parent = nullptr);
    YuvSpec spec() const;

private slots:
    void schedulePreview();
    void updatePreview();
    void updateHint();
    void onWidthEdited(int w);
    void onHeightEdited(int h);

private:
    QString m_path;
    QSpinBox *m_width = nullptr;
    QSpinBox *m_height = nullptr;
    QComboBox *m_fmt = nullptr;
    QComboBox *m_matrix = nullptr;
    QComboBox *m_range = nullptr;
    QSpinBox *m_frame = nullptr;
    QLabel *m_preview = nullptr;
    QLabel *m_hint = nullptr;
    QTimer *m_timer = nullptr;
    QCheckBox *m_linkSize = nullptr;
    bool m_syncing = false; // 防止宽高互算时递归
};
