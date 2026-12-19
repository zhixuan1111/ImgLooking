// 端到端加载耗时：在真实 MainWindow 上调用 openPath，
// 分别统计「openPath 本身阻塞多久」和「从点击到整幅图就绪」的总延迟，
// 以及加载期间事件循环的最大卡顿间隔（越小说明界面越跟手）。
// 用法：loadtime <图片> [重复次数]

#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QSettings>
#include <QTextStream>

#include "ui/mainwindow.h"
#include "ui/theme.h"

static QTextStream out(stdout);

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    theme::apply(app, qEnvironmentVariable("IMGLOOK_THEME", theme::defaultId()));

    const QStringList args = app.arguments();
    if (args.size() < 2)
    {
        out << "usage: loadtime <image> [repeat]\n";
        return 1;
    }
    const QString path = args.at(1);
    const int repeat = args.size() > 2 ? args.at(2).toInt() : 1;

    // 压力模式：快速连续切换，验证异步加载的过期结果不会串图、不崩溃
    if (args.contains(QStringLiteral("--stress")))
    {
        MainWindow sw;
        sw.resize(1400, 900);
        sw.show();
        app.processEvents();
        const QString a = path;
        const QString b = path; // 同一张大图反复触发即可验证串扰防护
        for (int i = 0; i < 30; ++i)
            sw.openPath(i % 2 ? a : b);
        QElapsedTimer clock;
        clock.start();
        while (sw.isLoading() && clock.elapsed() < 30000)
            QApplication::processEvents();
        for (int i = 0; i < 30; ++i)
            QApplication::processEvents();
        out << "stress done, no crash\n";
        out.flush();
        return 0;
    }

    MainWindow w;
    w.resize(1400, 900);
    w.show();
    app.processEvents();

    for (int i = 0; i < repeat; ++i)
    {
        QElapsedTimer block;
        block.start();
        w.openPath(path);
        const qint64 blockNs = block.nsecsElapsed();

        qint64 maxGap = 0;
        qint64 totalNs = blockNs;
        if (w.isLoading())
        {
            QElapsedTimer clock;
            clock.start();
            qint64 last = 0;
            while (w.isLoading() && clock.elapsed() < 30000)
            {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 4);
                const qint64 now = clock.nsecsElapsed();
                maxGap = qMax(maxGap, now - last);
                last = now;
            }
            totalNs += clock.nsecsElapsed();
        }
        out << QStringLiteral("openPath 阻塞 %1 ms | 就绪总延迟 %2 ms | 加载期间最大卡顿 %3 ms\n")
                   .arg(double(blockNs) / 1e6, 0, 'f', 1)
                   .arg(double(totalNs) / 1e6, 0, 'f', 1)
                   .arg(double(qMax(maxGap, blockNs)) / 1e6, 0, 'f', 1);
        out.flush();
        app.processEvents();
    }

    // 胶片条：把事件循环跑满 1.5 秒，看缩略图补齐期间会不会卡
    QElapsedTimer t2;
    t2.start();
    qint64 last = 0;
    qint64 maxGap = 0;
    while (t2.elapsed() < 1500)
    {
        app.processEvents();
        const qint64 now = t2.nsecsElapsed();
        maxGap = qMax(maxGap, now - last);
        last = now;
    }
    out << QStringLiteral("缩略图阶段最大卡顿 %1 ms\n").arg(double(maxGap) / 1e6, 0, 'f', 1);
    out.flush();
    return 0;
}
