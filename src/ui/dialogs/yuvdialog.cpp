#include "yuvdialog.h"

#include "core/yuv.h"
#include "ui/theme.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

namespace
{
constexpr int kPreviewW = 280;
constexpr int kPreviewH = 158;
}

YuvOpenDialog::YuvOpenDialog(const QString &path, const YuvSpec &defaults, QWidget *parent)
    : FramelessDialog(parent), m_path(path)
{
    setTitleText(QStringLiteral("YUV 参数"));

    auto *root = bodyLayout();
    root->setSpacing(12);

    auto *title = new QLabel(QStringLiteral("<b>%1</b>").arg(QFileInfo(path).fileName()), this);
    title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    root->addWidget(title);

    auto *form = new QFormLayout();
    form->setSpacing(8);

    m_width = new QSpinBox(this);
    m_width->setRange(2, 16384);
    m_width->setValue(defaults.width > 0 ? defaults.width : 1920);
    m_height = new QSpinBox(this);
    m_height->setRange(2, 16384);
    m_height->setValue(defaults.height > 0 ? defaults.height : 1080);

    auto *sizeRow = new QHBoxLayout();
    sizeRow->setSpacing(6);
    sizeRow->addWidget(m_width);
    sizeRow->addWidget(new QLabel(QStringLiteral("×"), this));
    sizeRow->addWidget(m_height);
    auto *sizeHolder = new QWidget(this);
    sizeHolder->setLayout(sizeRow);
    form->addRow(QStringLiteral("分辨率"), sizeHolder);

    // 裸数据只有一个方程 宽×高×bpp = 字节数，填一边算另一边最省事
    m_linkSize = new QCheckBox(QStringLiteral("改一边自动算另一边（按文件总像素数）"), this);
    m_linkSize->setChecked(true);
    form->addRow(QString(), m_linkSize);

    m_fmt = new QComboBox(this);
    for (const yuv::Format &f : yuv::formats())
        m_fmt->addItem(QStringLiteral("%1   ·   %2").arg(f.key, f.label), f.key);
    // 裸 RGB 像素流：单独分组，数据项前缀 rgb: 以便和 YUV 键区分
    m_fmt->insertSeparator(m_fmt->count());
    for (const yuv::RgbFormat &f : yuv::rgbFormats())
        m_fmt->addItem(QStringLiteral("%1   ·   %2").arg(f.key, f.label),
                       QStringLiteral("rgb:") + f.key);

    // 按扩展名预选：.rgb/.bgra/.rgb565 之类直接落到对应 RGB 格式
    QString preselect = defaults.fmt;
    const QString ext = QFileInfo(path).suffix().toLower();
    if (defaults.isRgb)
    {
        preselect = QStringLiteral("rgb:") + defaults.fmt;
    }
    else if (ext == QLatin1String("raw"))
    {
        // .raw 语义上就是裸像素流，默认按 RGB888 猜（长度不符时可改成 YUV）
        preselect = QStringLiteral("rgb:RGB888");
    }
    else
    {
        // 扩展名与格式名一一对应（rgb / rgba / bgr / bgra / argb / abgr /
        // rgb565 / bgr565 / rgb555 / bgr555），统一走查表，不再写死 if 链
        for (const yuv::RgbFormat &f : yuv::rgbFormats())
        {
            if (f.key.startsWith(ext, Qt::CaseInsensitive))
            {
                preselect = QStringLiteral("rgb:") + f.key;
                break;
            }
        }
    }
    m_fmt->setCurrentIndex(qMax(0, m_fmt->findData(preselect)));
    form->addRow(QStringLiteral("像素格式"), m_fmt);

    m_matrix = new QComboBox(this);
    m_matrix->addItem(QStringLiteral("自动（按 BT.601 处理）"), QStringLiteral("auto"));
    m_matrix->addItem(QStringLiteral("BT.601  SD"), QStringLiteral("bt601"));
    m_matrix->addItem(QStringLiteral("BT.709  HD"), QStringLiteral("bt709"));
    m_matrix->addItem(QStringLiteral("BT.2020 UHD"), QStringLiteral("bt2020"));
    m_matrix->setCurrentIndex(qMax(0, m_matrix->findData(defaults.matrix)));
    form->addRow(QStringLiteral("色彩矩阵"), m_matrix);

    m_range = new QComboBox(this);
    m_range->addItem(QStringLiteral("Limited 16-235"), 0);
    m_range->addItem(QStringLiteral("Full 0-255"), 1);
    m_range->setCurrentIndex(defaults.fullRange ? 1 : 0);
    form->addRow(QStringLiteral("量化范围"), m_range);

    m_frame = new QSpinBox(this);
    m_frame->setRange(0, 999999);
    m_frame->setValue(defaults.frame);
    m_frame->setPrefix(QStringLiteral("第 "));
    m_frame->setSuffix(QStringLiteral(" 帧"));
    form->addRow(QStringLiteral("帧序号"), m_frame);

    root->addLayout(form);

    m_preview = new QLabel(this);
    m_preview->setFixedSize(kPreviewW, kPreviewH);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setStyleSheet(
        QStringLiteral("background:%1; border:1px solid %2; color:%3;")
            .arg(theme::plotBg().name(), theme::border().name(), theme::textDim().name()));
    root->addWidget(m_preview, 0, Qt::AlignHCenter);

    m_hint = new QLabel(this);
    m_hint->setWordWrap(true);
    m_hint->setProperty("role", QStringLiteral("hint"));
    root->addWidget(m_hint);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("打开"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    buttons->button(QDialogButtonBox::Ok)->setProperty("accent", true);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    m_timer = new QTimer(this);
    m_timer->setSingleShot(true);
    m_timer->setInterval(120);
    connect(m_timer, &QTimer::timeout, this, &YuvOpenDialog::updatePreview);

    connect(m_width, QOverload<int>::of(&QSpinBox::valueChanged), this,
            &YuvOpenDialog::schedulePreview);
    connect(m_height, QOverload<int>::of(&QSpinBox::valueChanged), this,
            &YuvOpenDialog::schedulePreview);
    connect(m_width, QOverload<int>::of(&QSpinBox::valueChanged), this,
            &YuvOpenDialog::onWidthEdited);
    connect(m_height, QOverload<int>::of(&QSpinBox::valueChanged), this,
            &YuvOpenDialog::onHeightEdited);
    connect(m_frame, QOverload<int>::of(&QSpinBox::valueChanged), this,
            &YuvOpenDialog::schedulePreview);
    connect(m_fmt, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &YuvOpenDialog::schedulePreview);
    connect(m_fmt, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &YuvOpenDialog::updateHint);
    connect(m_matrix, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &YuvOpenDialog::schedulePreview);
    connect(m_range, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &YuvOpenDialog::schedulePreview);

    // 按文件大小反推候选尺寸，写进提示（切格式时会重算，见 updateHint）
    updateHint();

    updatePreview();
}

YuvSpec YuvOpenDialog::spec() const
{
    YuvSpec s;
    s.width = m_width->value();
    s.height = m_height->value();
    const QString data = m_fmt->currentData().toString();
    s.isRgb = data.startsWith(QLatin1String("rgb:"));
    s.fmt = s.isRgb ? data.mid(4) : data;
    s.matrix = m_matrix->currentData().toString();
    s.fullRange = m_range->currentIndex() == 1;
    s.frame = m_frame->value();
    return s;
}

void YuvOpenDialog::schedulePreview()
{
    m_timer->start();
}

void YuvOpenDialog::onWidthEdited(int w)
{
    if (m_syncing || !m_linkSize->isChecked())
        return;
    const YuvSpec s = spec();
    const int bpp = s.isRgb ? yuv::rgbFormat(s.fmt).bytesPerPixel : 0;
    if (bpp <= 0)
    {
        // YUV 的帧字节数还跟色度抽样有关，交给 frameSize 反推
        const int fs = yuv::frameSize(1, 1, yuv::format(s.fmt));
        if (fs <= 0)
            return;
        const qint64 px = yuv::fileByteSize(m_path) / fs;
        if (px > 0 && w > 0)
        {
            m_syncing = true;
            m_height->setValue(int(qBound<qint64>(2, px / w, 16384)));
            m_syncing = false;
        }
        return;
    }
    const qint64 px = yuv::fileByteSize(m_path) / bpp;
    if (px <= 0 || w <= 0)
        return;
    m_syncing = true;
    m_height->setValue(int(qBound<qint64>(2, px / w, 16384)));
    m_syncing = false;
}

void YuvOpenDialog::onHeightEdited(int h)
{
    if (m_syncing || !m_linkSize->isChecked())
        return;
    const YuvSpec s = spec();
    const int bpp = s.isRgb ? yuv::rgbFormat(s.fmt).bytesPerPixel : 0;
    if (bpp <= 0)
    {
        const int fs = yuv::frameSize(1, 1, yuv::format(s.fmt));
        if (fs <= 0)
            return;
        const qint64 px = yuv::fileByteSize(m_path) / fs;
        if (px > 0 && h > 0)
        {
            m_syncing = true;
            m_width->setValue(int(qBound<qint64>(2, px / h, 16384)));
            m_syncing = false;
        }
        return;
    }
    const qint64 px = yuv::fileByteSize(m_path) / bpp;
    if (px <= 0 || h <= 0)
        return;
    m_syncing = true;
    m_width->setValue(int(qBound<qint64>(2, px / h, 16384)));
    m_syncing = false;
}

void YuvOpenDialog::updateHint()
{
    const qint64 size = yuv::fileByteSize(m_path);
    const QString curData = m_fmt->currentData().toString();
    if (curData.startsWith(QLatin1String("rgb:")))
    {
        // 裸 RGB 只能反推总像素数：宽×高 = 字节数 / 每像素字节数，
        // 宽高组合有无数种，必须由用户给一个维度或按来源填写。
        const yuv::RgbFormat rf = yuv::rgbFormat(curData.mid(4));
        const qint64 pixels = size / qMax(1, rf.bytesPerPixel);
        m_hint->setText(QStringLiteral("文件大小 %1 MB，按 %2（%3 字节/像素）算约 "
                                       "%4 万像素；裸 RGB 没有文件头，宽高需自行填写。")
                            .arg(size / 1024.0 / 1024.0, 0, 'f', 1)
                            .arg(rf.key)
                            .arg(rf.bytesPerPixel)
                            .arg(pixels / 10000.0, 0, 'f', 1));
    }
    else
    {
        const auto guesses = yuv::guessSizes(size, yuv::format(curData), 4);
        QStringList parts;
        for (const auto &g : guesses)
        {
            parts << QStringLiteral("%1×%2（%3 帧）")
                         .arg(g.first.first)
                         .arg(g.first.second)
                         .arg(g.second);
        }
        if (!parts.isEmpty())
        {
            m_hint->setText(QStringLiteral("文件大小 %1 MB，可整除的候选：%2")
                                .arg(size / 1024.0 / 1024.0, 0, 'f', 1)
                                .arg(parts.join(QStringLiteral("、"))));
        }
        else
        {
            m_hint->setText(
                QStringLiteral("文件大小 %1 MB，没有常见分辨率能整除，请按来源填写宽高。")
                    .arg(size / 1024.0 / 1024.0, 0, 'f', 1));
        }
    }

    // RGB 模式下色彩矩阵 / 量化范围无意义，置灰避免误解
    const bool rgb = spec().isRgb;
    m_matrix->setEnabled(!rgb);
    m_range->setEnabled(!rgb);
}

void YuvOpenDialog::updatePreview()
{
    const YuvSpec s = spec();
    QImage img;
    if (s.isRgb)
    {
        const int bytes = yuv::rgbFormat(s.fmt).bytesPerPixel;
        QFile f(m_path);
        if (f.open(QIODevice::ReadOnly))
        {
            const qint64 frameBytes = qint64(s.width) * s.height * bytes;
            if (frameBytes > 0 && f.size() >= frameBytes && f.seek(qint64(s.frame) * frameBytes))
            {
                img = yuv::decodeRgb(f.read(frameBytes), s.width, s.height, s.fmt);
            }
        }
    }
    else
    {
        const yuv::Frame frame =
            yuv::readFrame(m_path, s.width, s.height, s.fmt, s.frame, s.matrix, s.fullRange);
        img = frame.toImage();
    }
    if (img.isNull())
    {
        m_preview->setPixmap(QPixmap());
        m_preview->setText(QStringLiteral("无法解码"));
        return;
    }
    m_preview->setText(QString());
    m_preview->setPixmap(QPixmap::fromImage(img).scaled(kPreviewW, kPreviewH, Qt::KeepAspectRatio,
                                                        Qt::SmoothTransformation));
}
