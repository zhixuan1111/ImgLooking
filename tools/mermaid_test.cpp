// Mermaid 渲染验证 / 计时工具
//
// 用法：mermaid_test <目录>（目录里放若干 .mmd）
// 逐份渲染，打印：内置渲染库可用性、每次耗时、产物路径与大小。

#include "core/mermaid.h"
#include "core/mermaid_native.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);

    const QString dir = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral(".");
    const QDir d(dir);
    const QStringList files = d.entryList({ QStringLiteral("*.mmd") }, QDir::Files, QDir::Name);
    if (files.isEmpty()) {
        out << "no .mmd in " << dir << "\n";
        return 2;
    }

    const bool nativeOk = mermaid::canRender();
    out << "builtin renderer: " << (nativeOk ? "available" : "unavailable") << "\n";
    if (!nativeOk)
        out << "  reason: " << mermaid::native::loadError() << "\n";
    out << "\n";

    // 直连重复渲染探针：绕过缓存，每个文件连渲两次，
    // 区分「进程首次（字体扫描）」与「每个图首次」的开销
    const int repeat = qEnvironmentVariableIntValue("MERMAID_TEST_REPEAT");
    if (repeat > 0 && nativeOk) {
        for (const QString &name : files) {
            QFile f(d.absoluteFilePath(name));
            if (!f.open(QIODevice::ReadOnly))
                continue;
            const QByteArray source = f.readAll();
            for (int i = 0; i < 2; ++i) {
                QByteArray png;
                QString err;
                QElapsedTimer t;
                t.start();
                const bool ok = mermaid::native::renderPng(source, 2, &png, &err);
                out << QStringLiteral("direct png %1#%2  %3 ms  %4\n")
                               .arg(name, QString::number(i + 1))
                               .arg(t.elapsed())
                               .arg(ok ? QStringLiteral("%1 KB").arg(png.size() / 1024)
                                       : err);
            }
        }
        out << "\n";
    }

    int failures = 0;
    for (const QString &name : files) {
        const QString src = d.absoluteFilePath(name);
        for (const bool vec : { false, true }) {
            QString path;
            QString error;
            QElapsedTimer t;
            t.start();
            const bool ok = vec ? mermaid::renderVector(src, &path, &error)
                                : mermaid::renderForDisplay(src, &path, &error);
            const qint64 ms = t.elapsed();
            const QString tag = vec ? QStringLiteral("svg") : QStringLiteral("png");
            if (ok) {
                out << QStringLiteral("[%1] %2  %3 ms  %4 KB  %5\n")
                                   .arg(tag, name)
                                   .arg(ms)
                                   .arg(QFileInfo(path).size() / 1024)
                                   .arg(path);
            } else {
                ++failures;
                out << QStringLiteral("[%1] %2  FAILED  %3 ms  %4\n")
                                   .arg(tag, name)
                                   .arg(ms)
                                   .arg(error);
            }
        }
    }

    out << "\n" << (failures == 0 ? "ALL PASS" : QStringLiteral("%1 FAILED").arg(failures))
        << "\n";
    mermaid::shutdown();
    return failures == 0 ? 0 : 1;
}
