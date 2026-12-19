#include "convertdialog.h"

#include "core/mermaid.h"
#include "core/yuv.h"
#include "ui/theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>

// ---------------------------------------------------------------------------
// ConvertWorker
// ---------------------------------------------------------------------------

ConvertWorker::ConvertWorker(const QStringList &files, const ConvertOptions &opts)
    : m_files(files), m_opts(opts)
{
}

void ConvertWorker::run()
{
    int ok = 0;
    int failed = 0;
    QStringList errors;
    QStringList written;
    const int total = m_files.size();
    for (int i = 0; i < total; ++i)
    {
        if (m_cancel)
            break;
        const QString &src = m_files.at(i);
        emit progress(i + 1, total, QFileInfo(src).fileName());
        QString err;
        const QString dst = convertOne(src, m_opts, &err);
        if (dst.isEmpty())
        {
            ++failed;
            errors << QStringLiteral("%1：%2").arg(QFileInfo(src).fileName(), err);
        }
        else
        {
            ++ok;
            written << dst;
        }
    }
    emit finished(ok, failed, errors, written);
}

// ---------------------------------------------------------------------------
// ConvertDialog
// ---------------------------------------------------------------------------

ConvertDialog::ConvertDialog(const QString &currentPath, const QStringList &siblings,
                             const YuvSpec &yuvSpec, bool hasSpec, QWidget *parent)
    : FramelessDialog(parent), m_current(currentPath), m_siblings(siblings), m_spec(yuvSpec),
      m_hasSpec(hasSpec)
{
    setTitleText(QStringLiteral("格式转换"));

    auto *root = bodyLayout();

    auto *head =
        new QLabel(QStringLiteral("<b>源文件</b>　%1").arg(QFileInfo(currentPath).fileName()));
    head->setTextInteractionFlags(Qt::TextSelectableByMouse);
    root->addWidget(head);

    auto *scope = new QGroupBox(QStringLiteral("转换范围"), this);
    auto *scopeRow = new QHBoxLayout(scope);
    m_single = new QRadioButton(QStringLiteral("仅当前图片"), scope);
    m_batch =
        new QRadioButton(QStringLiteral("当前文件夹全部（%1 张）").arg(siblings.size()), scope);
    m_single->setChecked(true);
    if (siblings.size() <= 1)
        m_batch->setEnabled(false);
    scopeRow->addWidget(m_single);
    scopeRow->addWidget(m_batch);
    scopeRow->addStretch(1);
    root->addWidget(scope);

    auto *form = new QFormLayout();
    form->setSpacing(9);

    m_format = new QComboBox(this);
    const auto formats = exportFormats();
    for (auto it = formats.constBegin(); it != formats.constEnd(); ++it)
        m_format->addItem(QStringLiteral("%1   ·   %2").arg(it.key().toUpper(), it.value().label),
                          it.key());
    form->addRow(QStringLiteral("输出格式"), m_format);

    m_qualityRow = new QWidget(this);
    auto *qualityLayout = new QHBoxLayout(m_qualityRow);
    qualityLayout->setContentsMargins(0, 0, 0, 0);
    qualityLayout->setSpacing(6);
    m_quality = new QSpinBox(m_qualityRow);
    m_quality->setRange(1, 100);
    m_quality->setValue(92);
    m_quality->setSuffix(QStringLiteral(" %"));
    qualityLayout->addWidget(m_quality, 1);
    form->addRow(QStringLiteral("质量"), m_qualityRow);

    m_scale = new QSpinBox(this);
    m_scale->setRange(1, 1000);
    m_scale->setValue(100);
    m_scale->setSuffix(QStringLiteral(" %"));
    form->addRow(QStringLiteral("尺寸"), m_scale);

    m_suffix = new QLineEdit(this);
    m_suffix->setPlaceholderText(QStringLiteral("例如 _converted"));
    form->addRow(QStringLiteral("文件名后缀"), m_suffix);

    auto *outRow = new QWidget(this);
    auto *outLayout = new QHBoxLayout(outRow);
    outLayout->setContentsMargins(0, 0, 0, 0);
    outLayout->setSpacing(6);
    m_outDir = new QLineEdit(QFileInfo(currentPath).absolutePath(), outRow);
    auto *browse = new QPushButton(QStringLiteral("浏览…"), outRow);
    outLayout->addWidget(m_outDir, 1);
    outLayout->addWidget(browse);
    form->addRow(QStringLiteral("输出目录"), outRow);

    m_overwrite = new QCheckBox(QStringLiteral("覆盖同名文件"), this);
    form->addRow(QString(), m_overwrite);

    root->addLayout(form);

    m_yuvGroup = new QGroupBox(QStringLiteral("YUV 输出参数"), this);
    auto *yuvForm = new QFormLayout(m_yuvGroup);
    yuvForm->setContentsMargins(12, 8, 12, 10);
    yuvForm->setSpacing(8);

    m_yuvFmt = new QComboBox(m_yuvGroup);
    for (const QString &key : yuvExportFormats())
    {
        const yuv::Format &f = yuv::format(key);
        m_yuvFmt->addItem(QStringLiteral("%1   ·   %2").arg(f.key, f.label), f.key);
    }
    yuvForm->addRow(QStringLiteral("像素格式"), m_yuvFmt);

    m_yuvMatrix = new QComboBox(m_yuvGroup);
    m_yuvMatrix->addItem(QStringLiteral("BT.709  HD / 常见相机"), QStringLiteral("bt709"));
    m_yuvMatrix->addItem(QStringLiteral("BT.601  SD"), QStringLiteral("bt601"));
    m_yuvMatrix->addItem(QStringLiteral("BT.2020  UHD"), QStringLiteral("bt2020"));
    yuvForm->addRow(QStringLiteral("色彩矩阵"), m_yuvMatrix);

    m_yuvRange = new QComboBox(m_yuvGroup);
    m_yuvRange->addItem(QStringLiteral("Limited 16-235（视频标准）"), 0);
    m_yuvRange->addItem(QStringLiteral("Full 0-255（与图像一致）"), 1);
    yuvForm->addRow(QStringLiteral("量化范围"), m_yuvRange);

    auto *note = new QLabel(
        QStringLiteral("导出的是单帧裸流，没有文件头；再次打开时需填同样的宽高与像素格式。"),
        m_yuvGroup);
    note->setWordWrap(true);
    note->setProperty("role", QStringLiteral("hint"));
    yuvForm->addRow(note);

    root->addWidget(m_yuvGroup);

    m_preview = new QLabel(this);
    m_preview->setWordWrap(true);
    m_preview->setProperty("role", QStringLiteral("secondary"));
    m_preview->setMinimumHeight(34);
    root->addWidget(m_preview);

    m_progress = new QProgressBar(this);
    m_progress->setVisible(false);
    root->addWidget(m_progress);

    m_status = new QLabel(this);
    m_status->setProperty("dim", true);
    root->addWidget(m_status);

    root->addStretch(1);

    auto *buttons = new QHBoxLayout();
    buttons->addStretch(1);
    m_ok = new QPushButton(QStringLiteral("开始转换"), this);
    m_ok->setProperty("accent", true);
    auto *close = new QPushButton(QStringLiteral("关闭"), this);
    buttons->addWidget(m_ok);
    buttons->addWidget(close);
    root->addLayout(buttons);

    connect(browse, &QPushButton::clicked, this, &ConvertDialog::chooseDir);
    connect(m_ok, &QPushButton::clicked, this, &ConvertDialog::startConvert);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_format, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &ConvertDialog::onFormatChanged);
    connect(m_yuvFmt, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &ConvertDialog::updatePreview);
    connect(m_yuvMatrix, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &ConvertDialog::updatePreview);
    connect(m_yuvRange, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &ConvertDialog::updatePreview);
    connect(m_scale, QOverload<int>::of(&QSpinBox::valueChanged), this,
            &ConvertDialog::updatePreview);
    connect(m_suffix, &QLineEdit::textChanged, this, &ConvertDialog::updatePreview);
    connect(m_outDir, &QLineEdit::textChanged, this, &ConvertDialog::updatePreview);

    onFormatChanged();
}

void ConvertDialog::setOutputDir(const QString &dir)
{
    if (dir.isEmpty())
        return;
    // textChanged 会顺带刷新预览
    m_outDir->setText(dir);
}

void ConvertDialog::chooseDir()
{
    const QString dir =
        QFileDialog::getExistingDirectory(this, QStringLiteral("选择输出目录"), m_outDir->text());
    if (!dir.isEmpty())
        m_outDir->setText(dir);
}

ConvertOptions ConvertDialog::options() const
{
    ConvertOptions o;
    o.targetFormat = m_format->currentData().toString();
    o.quality = m_quality->value();
    o.scalePercent = m_scale->value();
    o.outDir = m_outDir->text().trimmed();
    o.nameSuffix = m_suffix->text().trimmed();
    o.overwrite = m_overwrite->isChecked();
    o.yuvFormat = m_yuvFmt->currentData().toString();
    o.yuvMatrix = m_yuvMatrix->currentData().toString();
    o.yuvFullRange = m_yuvRange->currentData().toInt() == 1;
    o.hasSrcSpec = m_hasSpec;
    o.srcSpec = m_spec;
    return o;
}

void ConvertDialog::onFormatChanged()
{
    const QString fmt = m_format->currentData().toString();
    m_yuvGroup->setVisible(fmt == QLatin1String("yuv"));
    const bool hasQuality = exportFormats().value(fmt).quality;
    m_qualityRow->setVisible(hasQuality);
    updatePreview();
}

void ConvertDialog::updatePreview()
{
    if (m_current.isEmpty())
    {
        m_preview->setText(QStringLiteral("没有可转换的图片"));
        return;
    }
    const ConvertOptions opts = options();
    QString text = QStringLiteral("输出示例：%1").arg(opts.outputPath(m_current));
    if (opts.targetFormat == QLatin1String("svg"))
    {
        if (mermaid::isMermaidPath(m_current))
            text += QStringLiteral("\nMermaid：复制渲染出的矢量 SVG（未缩放时）。");
        else if (isSvgPath(m_current))
            text += QStringLiteral("\n源文件是 SVG 且未缩放：原样复制，保留矢量信息。");
        else
            text += QStringLiteral("\n注意：位图不能自动矢量化，输出的 SVG 会把原图内嵌为 PNG"
                                   "数据（浏览器/设计软件可正常显示）。");
    }
    if (opts.targetFormat == QLatin1String("rgb"))
    {
        int w = 0, h = 0;
        if (m_hasSpec && m_spec.isRgb)
        {
            w = m_spec.width;
            h = m_spec.height;
        }
        else
        {
            const QSize sz = QImageReader(m_current).size();
            w = sz.width();
            h = sz.height();
        }
        if (w > 0 && h > 0)
        {
            w = qMax(1, w * opts.scalePercent / 100);
            h = qMax(1, h * opts.scalePercent / 100);
            text += QStringLiteral("\n单帧 %1 × %2  RGB888 ≈ %3 MB")
                        .arg(w)
                        .arg(h)
                        .arg(qint64(w) * h * 3 / 1024.0 / 1024.0, 0, 'f', 2);
        }
        text += QStringLiteral("\n注意：裸 RGB 没有文件头，之后打开时需指定宽高。");
    }
    if (opts.targetFormat == QLatin1String("yuv"))
    {
        int w = 0, h = 0;
        const QString suffix = QFileInfo(m_current).suffix().toLower();
        if (yuv::isYuvPath(m_current))
        {
            if (m_hasSpec)
            {
                w = m_spec.width;
                h = m_spec.height;
            }
        }
        else
        {
            const QSize sz = QImageReader(m_current).size();
            if (sz.isValid())
            {
                w = sz.width();
                h = sz.height();
            }
        }
        if (w > 0 && h > 0)
        {
            w = qMax(1, w * opts.scalePercent / 100);
            h = qMax(1, h * opts.scalePercent / 100);
            const int bytes = yuv::frameSize(w, h, yuv::format(opts.yuvFormat));
            text += QStringLiteral("\n单帧 %1 × %2  %3  ≈ %4 MB")
                        .arg(w)
                        .arg(h)
                        .arg(opts.yuvFormat)
                        .arg(bytes / 1024.0 / 1024.0, 0, 'f', 2);
            if (yuv::format(opts.yuvFormat).layout == yuv::Layout::Packed && (w % 2))
            {
                text += QStringLiteral("\n⚠ 宽度为奇数，YUYV/UYVY/YVYU 需要偶数宽。");
            }
        }
    }
    m_preview->setText(text);
}

void ConvertDialog::startConvert()
{
    if (m_done)
    {
        accept();
        return;
    }
    if (m_current.isEmpty())
    {
        msgbox::warning(this, QStringLiteral("无法转换"), QStringLiteral("请先打开一张图片。"));
        return;
    }
    ConvertOptions opts = options();
    if (opts.outDir.isEmpty())
    {
        msgbox::warning(this, QStringLiteral("输出目录"), QStringLiteral("请指定输出目录。"));
        return;
    }
    if (!QDir().mkpath(opts.outDir))
    {
        msgbox::warning(this, QStringLiteral("输出目录"),
                        QStringLiteral("无法创建目录：%1").arg(opts.outDir));
        return;
    }

    const QStringList files = m_single->isChecked() ? QStringList{m_current} : m_siblings;

    if (!opts.overwrite)
    {
        QStringList existing;
        for (const QString &f : files)
        {
            if (QFileInfo::exists(opts.outputPath(f)))
                existing << f;
        }
        if (!existing.isEmpty())
        {
            const bool go = msgbox::confirm(
                this, QStringLiteral("文件已存在"),
                QStringLiteral(
                    "有 %1 个目标文件已存在，是否继续？<br>（勾选“覆盖同名文件”可直接覆盖）")
                    .arg(existing.size()));
            if (!go)
                return;
        }
    }

    m_progress->setVisible(true);
    m_progress->setRange(0, files.size());
    m_progress->setValue(0);
    m_ok->setEnabled(false);
    m_ok->setText(QStringLiteral("转换中…"));
    m_written.clear();

    m_thread = new QThread(this);
    m_worker = new ConvertWorker(files, opts);
    m_worker->moveToThread(m_thread);
    connect(m_thread, &QThread::started, m_worker, &ConvertWorker::run);
    connect(m_worker, &ConvertWorker::progress, this, &ConvertDialog::onProgress);
    connect(m_worker, &ConvertWorker::finished, this, &ConvertDialog::onFinished);
    m_thread->start();
}

void ConvertDialog::onProgress(int current, int total, const QString &name)
{
    m_progress->setValue(current);
    m_status->setText(QStringLiteral("(%1/%2)  %3").arg(current).arg(total).arg(name));
}

void ConvertDialog::onFinished(int ok, int failed, const QStringList &errors,
                               const QStringList &written)
{
    m_written = written;
    if (m_thread)
    {
        m_thread->quit();
        m_thread->wait(3000);
        m_thread = nullptr;
    }
    if (m_worker)
    {
        m_worker->deleteLater();
        m_worker = nullptr;
    }
    m_done = true;
    m_ok->setEnabled(true);
    m_ok->setText(QStringLiteral("完成"));

    if (failed > 0)
    {
        m_status->setText(QStringLiteral("完成：成功 %1，失败 %2").arg(ok).arg(failed));
        msgbox::warning(this, QStringLiteral("部分文件转换失败"),
                        QStringLiteral("成功 %1 个，失败 %2 个。\n\n%3")
                            .arg(ok)
                            .arg(failed)
                            .arg(errors.mid(0, 8).join(QStringLiteral("\n"))));
    }
    else
    {
        m_status->setText(QStringLiteral("全部完成：%1 个文件").arg(ok));
    }
}
