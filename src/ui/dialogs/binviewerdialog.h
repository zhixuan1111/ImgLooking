#pragma once

#include "core/binview/binparse.h"
#include "ui/dialogs/framelessdialog.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QSplitter;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;
class HexView;
class OverviewBar;
class ParseThread;

// 格式感知的二进制查看器：字段树 + 诊断 + 虚拟滚动 Hex 视图 + 概览条。
// 解析在后台线程执行；NV12/YUV420P 无文件头，需要用户给宽高帧参数。
class BinViewerDialog : public FramelessDialog
{
    Q_OBJECT

public:
    explicit BinViewerDialog(const QString &path, QWidget *parent = nullptr);
    ~BinViewerDialog() override;

private slots:
    void onFormatChanged(int index);
    void onGoto();
    void onFind();
    void onFindPrev();
    void onFilterChanged();
    void onTreeCurrentChanged(QTreeWidgetItem *current, QTreeWidgetItem *previous);
    void onDiagCurrentChanged(QTreeWidgetItem *current, QTreeWidgetItem *previous);
    void onCursorMoved(qint64 offset);
    void onSelectionChanged(qint64 start, qint64 len);
    void onOverviewJump(qint64 offset);
    void onDiagnose();
    void onParamChanged();

private:
    void buildUi();
    void startParse(const QString &formatId);
    void populate(const binview::Result &r);
    void updateParamHint();
    void showParamRow(bool visible);
    void prefillYuvParams(const QString &formatId);
    void updateStatusLine();
    QByteArray searchPattern() const; // 当前搜索框 → 字节串（空 = 输入无效）

    QString m_path;
    binview::Params m_params;
    ParseThread *m_parseThread = nullptr;
    bool m_syncing = false;
    bool m_paramTouched = false; // 用户改过参数就不再自动预填
    quint64 m_parseGen = 0;      // 解析代际：作废旧线程的回调，防止重复填充

    binview::Result m_result;
    // 扁平字段表（树已有节点）：反查光标所属字段用
    struct FlatField
    {
        QTreeWidgetItem *item = nullptr;
        qint64 offset = 0;
        qint64 size = 0;
        int depth = 0;
    };
    QVector<FlatField> m_flat;

    // 控件
    QLabel *m_fmtLabel = nullptr;
    QLabel *m_fmtNote = nullptr;
    QComboBox *m_fmtCombo = nullptr;
    QWidget *m_paramRow = nullptr;
    QSpinBox *m_spWidth = nullptr;
    QSpinBox *m_spHeight = nullptr;
    QSpinBox *m_spFrames = nullptr;
    QSpinBox *m_spStride = nullptr;
    QLabel *m_paramHint = nullptr;
    QLineEdit *m_gotoEdit = nullptr;
    QComboBox *m_searchMode = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QCheckBox *m_chkA = nullptr;
    QCheckBox *m_chkB = nullptr;
    QCheckBox *m_chkC = nullptr;
    QSplitter *m_splitter = nullptr;
    QTabWidget *m_tabs = nullptr;
    QTreeWidget *m_tree = nullptr;
    QTreeWidget *m_diagTree = nullptr;
    QLabel *m_diagSummary = nullptr;
    HexView *m_hex = nullptr;
    OverviewBar *m_overview = nullptr;
    QLabel *m_status = nullptr;
};
