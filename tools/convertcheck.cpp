// 回归测试：构造并操作「格式转换」对话框，确保不崩溃；可选截图核对外观。
// 用法：convertcheck <图片> [截图输出目录]

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QSpinBox>
#include <QTextStream>
#include <QTimer>

#include "ui/dialogs/convertdialog.h"
#include "ui/dialogs/framelessdialog.h"
#include "ui/theme.h"

static QTextStream out(stdout);

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    theme::apply(app, qEnvironmentVariable("IMGLOOK_THEME", theme::defaultId()));

    const QStringList args = app.arguments();
    if (args.size() < 2)
    {
        out << "usage: convertcheck <image> [shotdir]\n";
        return 1;
    }
    const QString image = args.at(1);
    const QString shotDir = args.size() > 2 ? args.at(2) : QString();
    if (!shotDir.isEmpty())
        QDir().mkpath(shotDir);

    out << "构造 ConvertDialog...\n";
    out.flush();
    ConvertDialog dlg(image, QStringList{image}, YuvSpec(), false, nullptr);
    out << "构造完成，逐项切换输出格式...\n";
    out.flush();

    auto *fmt = dlg.findChild<QComboBox *>();
    if (!fmt)
    {
        out << "找不到格式下拉框\n";
        return 2;
    }
    for (int i = 0; i < fmt->count(); ++i)
    {
        fmt->setCurrentIndex(i);
        app.processEvents();
        out << "  [" << i << "] " << fmt->currentText() << "  ok\n";
        out.flush();
    }

    // 缩放尺寸也走一遍（会触发预览重算）
    if (auto *scale = dlg.findChild<QSpinBox *>())
    {
        scale->setValue(50);
        app.processEvents();
    }

    dlg.show();
    app.processEvents();

    if (!shotDir.isEmpty())
    {
        dlg.grab().save(QDir(shotDir).filePath(QStringLiteral("dialog_convert.png")));
        // YUV 参数区单独来一张
        const int yuvIndex = fmt->findData(QStringLiteral("yuv"));
        if (yuvIndex >= 0)
        {
            fmt->setCurrentIndex(yuvIndex);
            app.processEvents();
            dlg.adjustSize();
            app.processEvents();
            dlg.grab().save(QDir(shotDir).filePath(QStringLiteral("dialog_convert_yuv.png")));
        }
        out << "shots saved\n";
        out.flush();
    }

    // 消息框：用定时器在嵌套事件循环里截图后关掉
    if (!shotDir.isEmpty())
    {
        QTimer::singleShot(200,
                           [&]()
                           {
                               if (QWidget *w = QApplication::activeModalWidget())
                               {
                                   w->grab().save(
                                       QDir(shotDir).filePath(QStringLiteral("dialog_msg.png")));
                                   w->close();
                               }
                           });
        msgbox::confirm(nullptr, QStringLiteral("文件已存在"),
                        QStringLiteral("有 3 个目标文件已存在，是否继续？<br>"
                                       "（勾选“覆盖同名文件”可直接覆盖）"));
    }

    out << "全部通过，无崩溃\n";
    out.flush();
    return 0;
}
