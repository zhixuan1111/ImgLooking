#include <QApplication>
#include <QIcon>
#include <QSettings>

#include "core/lanshare/service.h"
#include "core/mermaid.h"
#include "core/singleinstance.h"
#include "core/version.h"
#include "ui/mainwindow.h"
#include "ui/theme.h"

int main(int argc, char **argv)
{
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling, true);
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps, true);
#endif
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("ImgLooking"));
    QCoreApplication::setApplicationName(QStringLiteral("ImgLooking"));
    QApplication::setApplicationDisplayName(QStringLiteral("ImgLooking"));
    QApplication::setApplicationVersion(QStringLiteral(IMGLOOKING_VERSION));
    // 任务栏 / Alt+Tab 用 exe 里内嵌的同一份多尺寸图标
    app.setWindowIcon(QIcon(QStringLiteral(":/app.ico")));

    // 读取上次选择的皮肤（新装默认「暖白 · 浅色」；旧的 "dark"/"light" 会自动映射）
    QSettings settings(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
    theme::apply(app, settings.value(QStringLiteral("ui/theme"), theme::defaultId()).toString());

    // 命令行：ImgLooking.exe [--new-instance] [文件或文件夹]
    // --new-instance 跳过单实例判定，用于「在新窗口中打开」并排比对
    bool forceNewInstance = false;
    QString target;
    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i)
    {
        const QString &arg = args.at(i);
        if (arg == QLatin1String("--new-instance"))
        {
            forceNewInstance = true;
            continue;
        }
        if (arg.startsWith(QLatin1String("--")))
            continue;
        if (target.isEmpty())
            target = arg;
    }

    if (!forceNewInstance && !singleInstance::acquire())
    {
        // 已经有窗口在跑：把要打开的东西交给它，本进程不建窗口直接退出。
        // 转发失败（对端刚好在崩溃 / 卡死）就自己开一个，别让用户点了没反应。
        if (singleInstance::forward(target))
            return 0;
    }

    MainWindow window;
    if (!forceNewInstance)
    {
        singleInstance::installReceiver([&window](const QString &path)
                                        { window.activateFromOtherInstance(path); });
    }
    window.show();
    if (!target.isEmpty())
        window.openPath(target);

    const int code = app.exec();
    // 常驻 Mermaid 渲染进程（如果起过）连同它拉起的浏览器一起收掉
    mermaid::shutdown();
    LanShareService::instance()->shutdown(); // 发 bye，从别人的设备列表里摘掉自己
    singleInstance::release();
    return code;
}
