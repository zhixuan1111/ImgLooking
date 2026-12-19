#pragma once

#include <QStringList>
#include <QThread>

#include "core/converter.h"
#include "framelessdialog.h"

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QRadioButton;
class QSpinBox;

// 批量转换工作对象
class ConvertWorker : public QObject
{
    Q_OBJECT

public:
    ConvertWorker(const QStringList &files, const ConvertOptions &opts);
    void cancel()
    {
        m_cancel = true;
    }

public slots:
    void run();

signals:
    void progress(int current, int total, const QString &name);
    void finished(int ok, int failed, const QStringList &errors, const QStringList &written);

private:
    QStringList m_files;
    ConvertOptions m_opts;
    bool m_cancel = false;
};

// 格式转换对话框（含 YUV 导出）
class ConvertDialog : public FramelessDialog
{
    Q_OBJECT

public:
    ConvertDialog(const QString &currentPath, const QStringList &siblings, const YuvSpec &yuvSpec,
                  bool hasSpec, QWidget *parent = nullptr);

    QStringList writtenFiles() const
    {
        return m_written;
    }

    // 覆盖默认输出目录（默认是源文件所在目录）。剪贴板粘贴出来的临时文件用它，
    // 免得把用户往 temp 目录里带
    void setOutputDir(const QString &dir);

private slots:
    void onFormatChanged();
    void updatePreview();
    void chooseDir();
    void startConvert();
    void onProgress(int current, int total, const QString &name);
    void onFinished(int ok, int failed, const QStringList &errors, const QStringList &written);

private:
    ConvertOptions options() const;
    QString estimateText(const ConvertOptions &opts) const;

    QString m_current;
    QStringList m_siblings;
    YuvSpec m_spec;
    bool m_hasSpec = false;

    QComboBox *m_format = nullptr;
    QSpinBox *m_quality = nullptr;
    QWidget *m_qualityRow = nullptr;
    QSpinBox *m_scale = nullptr;
    QLineEdit *m_suffix = nullptr;
    QLineEdit *m_outDir = nullptr;
    QCheckBox *m_overwrite = nullptr;
    QRadioButton *m_single = nullptr;
    QRadioButton *m_batch = nullptr;

    QGroupBox *m_yuvGroup = nullptr;
    QComboBox *m_yuvFmt = nullptr;
    QComboBox *m_yuvMatrix = nullptr;
    QComboBox *m_yuvRange = nullptr;

    QLabel *m_preview = nullptr;
    QLabel *m_status = nullptr;
    QProgressBar *m_progress = nullptr;
    QPushButton *m_ok = nullptr;

    QThread *m_thread = nullptr;
    ConvertWorker *m_worker = nullptr;
    QStringList m_written;
    bool m_done = false;
};
