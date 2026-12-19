#pragma once

#include <QImage>
#include <QElapsedTimer>
#include <QVector>
#include <QWidget>

#include "core/imaging.h"

class QComboBox;
class QCheckBox;
class QTableWidget;
class QTreeWidget;
class QPlainTextEdit;
class QLineEdit;
class QLabel;
class QPushButton;
class QSplitter;
class QTimer;
class HistogramPlot;

namespace ai {
class Session;
}

// 属性 + EXIF
class InfoPanel : public QWidget
{
    Q_OBJECT

public:
    explicit InfoPanel(QWidget *parent = nullptr);
    void setLoaded(const LoadedImage &loaded);
    void clear();

private:
    void applyColors();

    QTableWidget *m_table = nullptr;
    QTreeWidget *m_exif = nullptr;
    LoadedImage m_loaded;
};

// RGB / 亮度直方图
class HistogramPanel : public QWidget
{
    Q_OBJECT

public:
    explicit HistogramPanel(QWidget *parent = nullptr);
    void setHistogram(const QVector<int> &hist);

private:
    QVector<int> m_hist;
    QComboBox *m_channel = nullptr;
    QCheckBox *m_log = nullptr;
    HistogramPlot *m_plot = nullptr;
};

// AI 识图 / 翻译工作台（右侧面板的第三个 Tab，也可浮出为独立窗口）
// - 只读 ai::Session 这一份状态，与画布浮层卡共用：原文 / 译文分栏、互不覆盖
// - 「重试识别」带上次原文 + 用户指出的不足一起发回去；修正说明留空则整体重试
// - 请求中可取消；失败保留上一次结果
class AiPanel : public QWidget
{
    Q_OBJECT

public:
    explicit AiPanel(ai::Session *session, QWidget *parent = nullptr);

    void setFloating(bool floating); // 浮出为独立窗口时隐藏「浮出」按钮（窗口自带「停靠」）

signals:
    void settingsRequested();
    void floatRequested();

private:
    void refresh();
    void updateStatusOnly();
    void setStatus(const QString &text, bool error = false);

    ai::Session *m_session = nullptr;
    QLabel *m_status = nullptr;
    QPlainTextEdit *m_source = nullptr;
    QPlainTextEdit *m_trans = nullptr;
    QLabel *m_transHead = nullptr;
    QComboBox *m_lang = nullptr;
    QLineEdit *m_correction = nullptr;
    QPushButton *m_copySourceBtn = nullptr;
    QPushButton *m_copyTransBtn = nullptr;
    QPushButton *m_cancelBtn = nullptr;
    QPushButton *m_translateBtn = nullptr;
    QPushButton *m_retryBtn = nullptr;
    QPushButton *m_settingsBtn = nullptr;
    QPushButton *m_floatBtn = nullptr;
    QSplitter *m_splitter = nullptr;
    QTimer *m_tick = nullptr;
    QString m_sourceCache;
    QString m_transCache;
};
