// 无头 UI 自测：加载图片、截图核对布局（QT_QPA_PLATFORM=offscreen 下运行）
#include <QApplication>
#include <QContextMenuEvent>
#include "ui/dialogs/lantransferdialog.h"
#include <QDir>
#include <QTemporaryDir>
#include <QFile>
#include <QMouseEvent>
#include <QTimer>
#include <QElapsedTimer>
#include <QThread>
#include <QTabWidget>
#include <QToolBar>
#include <QToolButton>
#include <QLabel>
#include <QLayout>
#include <QLayoutItem>
#include <QDockWidget>
#include <QToolBar>
#include <QAction>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QKeyEvent>
#include <QDebug>

#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include "ui/theme.h"
#include <QSettings>
#include <QTextStream>

#include "core/imaging.h"
#include "core/lanshare/service.h"
#include "core/lanshare/webupload.h"
#include "core/clipboard.h"
#include "core/ai.h"
#include "core/mermaid.h"
#include "core/version.h"
#include "core/ai_session.h"
#include "core/urlshare/config.h"
#include "core/urlshare/shareservice.h"
#include "core/urlshare/util.h"
#include "ui/filmstrip.h"
#include "ui/canvas.h"
#include "ui/dialogs/binviewerdialog.h"
#include "ui/dialogs/settingsdialog.h"
#include "ui/panels.h"
#include "ui/widgets/airesultcard.h"
#include "ui/widgets/hexview.h"
#include "ui/widgets/urlpanel.h"

#include <QLineEdit>
#include <QList>
#include <QListWidget>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTreeWidget>
#include "ui/dialogs/yuvdialog.h"
#include "ui/filmstrip.h"
#include "ui/mainwindow.h"
#include "ui/theme.h"
#include "ui/style/stylesheet.h"

#include <QCheckBox>
#include <QClipboard>
#include <QFileInfo>
#include <QFontInfo>
#include <QTabBar>
#include <QComboBox>
#include <QFrame>
#include <QMouseEvent>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QWheelEvent>
#include <QSlider>
#include <QSpinBox>
#include <QSystemTrayIcon>
#include <QTcpSocket>
#include <QHostAddress>
#include <QToolButton>

static QTextStream out(stdout);

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    theme::apply(app, qEnvironmentVariable("IMGLOOK_THEME", theme::defaultId()));

    const QStringList args = app.arguments();
    if (args.size() < 3)
    {
        out << "usage: ui_test <image> <outdir>\n";
        return 1;
    }
    const QString image = args.at(1);
    const QString outDir = args.at(2);
    QDir().mkpath(outDir);

    // IMGLOOK_AUTO_DIALOG=1：自动应答模态对话框（裸数据参数框直接接受、确认框点"继续"），
    // 让测试能在参数不匹配的裸数据文件上跑完而不卡在对话框里
    if (qEnvironmentVariableIsSet("IMGLOOK_AUTO_DIALOG"))
    {
        auto *timer = new QTimer(&app);
        timer->setInterval(120);
        QObject::connect(timer, &QTimer::timeout,
                         []()
                         {
                             QWidget *modal = QApplication::activeModalWidget();
                             if (!modal)
                                 return;
                             if (auto *yuv = qobject_cast<YuvOpenDialog *>(modal))
                             {
                                 yuv->accept();
                                 return;
                             }
                             for (QPushButton *b : modal->findChildren<QPushButton *>())
                             {
                                 if (b->text() == QStringLiteral("继续") ||
                                     b->text() == QStringLiteral("确定"))
                                 {
                                     out << "auto dialog: " << modal->windowTitle() << "\n";
                                     out.flush();
                                     b->click();
                                     return;
                                 }
                             }
                         });
        timer->start();
    }

    // YUV 文件：预置参数，模拟"上次参数能整除"的自动打开路径
    if (image.endsWith(QStringLiteral(".yuv"), Qt::CaseInsensitive))
    {
        QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
        st.setValue(QStringLiteral("yuv/w"), 320);
        st.setValue(QStringLiteral("yuv/h"), 240);
        st.setValue(QStringLiteral("yuv/fmt"), QStringLiteral("I420"));
        st.setValue(QStringLiteral("yuv/matrix"), QStringLiteral("bt601"));
        st.setValue(QStringLiteral("yuv/range"), 0);
        st.setValue(QStringLiteral("yuv/isRgb"), 0);
        st.sync();
    }
    // 裸 RGB：按 4:3 反推一组参数预置，模拟"上次参数能整除"的自动打开路径
    if (image.endsWith(QStringLiteral(".rgb"), Qt::CaseInsensitive))
    {
        const qint64 px = QFileInfo(image).size() / 3;
        for (int h = 2; qint64(h) * h <= px; ++h)
        {
            if (px % h != 0)
                continue;
            const qint64 w = px / h;
            if (w * 3 != qint64(h) * 4)
                continue;
            QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
            st.setValue(QStringLiteral("yuv/w"), int(w));
            st.setValue(QStringLiteral("yuv/h"), h);
            st.setValue(QStringLiteral("yuv/fmt"), QStringLiteral("RGB888"));
            st.setValue(QStringLiteral("yuv/matrix"), QStringLiteral("auto"));
            st.setValue(QStringLiteral("yuv/range"), 0);
            st.setValue(QStringLiteral("yuv/isRgb"), 1);
            st.sync();
            break;
        }
    }

    // 图片 URL：把本机分享数据目录隔离到临时目录，测试不碰用户真实的历史链接
    {
        const QString dir = QDir(QDir::tempPath())
                                .filePath(QStringLiteral("ImgLooking_urltest_%1")
                                              .arg(QCoreApplication::applicationPid()));
        QDir(dir).removeRecursively();
        qputenv("IMGLOOKING_URLSHARE_DIR", dir.toUtf8());
    }
    // 图片 URL 相关设置（QSettings urlshare/*）：测试会临时改动，结束时整体还原
    const QStringList urlSettingKeys = {
        QStringLiteral("urlshare/port"),
        QStringLiteral("urlshare/publicBase"),
        QStringLiteral("urlshare/expiryHours"),
        QStringLiteral("urlshare/maxSizeMb"),
        QStringLiteral("urlshare/keepOld"),
        QStringLiteral("urlshare/stripExif"),
        QStringLiteral("urlshare/markdownCopy"),
        QStringLiteral("urlshare/remember"),
        QStringLiteral("urlshare/firstConfirmDone"),
    };
    QHash<QString, QVariant> urlSettingBackup;
    {
        QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
        for (const QString &k : urlSettingKeys)
            urlSettingBackup.insert(k, st.value(k));
    }
    const auto restoreUrlSettings = [&]()
    {
        QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
        for (const QString &k : urlSettingKeys)
        {
            const QVariant v = urlSettingBackup.value(k);
            if (v.isValid())
                st.setValue(k, v);
            else
                st.remove(k);
        }
        st.sync();
    };

    MainWindow w;
    // 截图尺寸可按需指定（评审用效果图时想要更大一档的窗口）
    int shotW = 1280, shotH = 820;
    {
        const QStringList wh = qEnvironmentVariable("IMGLOOK_SIZE").split(QLatin1Char('x'));
        if (wh.size() == 2 && wh.at(0).toInt() > 0 && wh.at(1).toInt() > 0)
        {
            shotW = wh.at(0).toInt();
            shotH = wh.at(1).toInt();
        }
    }
    w.resize(shotW, shotH);
    w.show();
    app.processEvents();

    w.openPath(image);
    // 需要拍「加载中」提示层时，在落地前先截一张
    if (qEnvironmentVariableIsSet("IMGLOOKING_CAPTURE_LOADING"))
    {
        QElapsedTimer cap;
        cap.start();
        while (w.isLoading() && cap.elapsed() < 60)
            app.processEvents();
        w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_loading.png")));
        out << "loading saved\n";
        out.flush();
    }
    // 大图走后台加载，等它落地再截图
    QElapsedTimer wait;
    wait.start();
    while (w.isLoading() && wait.elapsed() < 20000)
    {
        app.processEvents();
        QThread::msleep(1);
    }
    for (int i = 0; i < 20; ++i)
        app.processEvents();

    w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_main.png")));
    out << "main saved\n";

    // 菜单截图：核对长文案与右侧快捷键是否互相压字
    if (qEnvironmentVariableIsSet("IMGLOOKING_CAPTURE_MENU"))
    {
        for (QAction *a : w.menuBar()->actions())
        {
            QMenu *m = a->menu();
            if (!m)
                continue;
            m->popup(w.mapToGlobal(QPoint(120, 30)));
            m->show(); // 离屏平台下 popup 抓图不出文字，用普通窗口方式逼它走完整绘制
            for (int i = 0; i < 10; ++i)
                app.processEvents();
            const QImage mi = m->grab().toImage();
            mi.save(QDir(outDir).filePath(QStringLiteral("ui_menu_%1.png").arg(a->text())));
            out << "menu " << a->text() << " size=" << mi.width() << "x" << mi.height() << "\n";
            for (QAction *ia : m->actions())
                out << "   item '" << ia->text() << "' shortcut='" << ia->shortcut().toString()
                    << "' width=" << (ia->text().isEmpty() ? 0 : m->actionGeometry(ia).width())
                    << "\n";
            m->hide();
        }
        // 托盘右键菜单也截一张（要看清勾选状态与「彻底退出」）
        if (auto *tray = w.findChild<QSystemTrayIcon *>())
        {
            if (QMenu *tm = tray->contextMenu())
            {
                tm->popup(w.mapToGlobal(QPoint(200, 60)));
                tm->show();
                for (int i = 0; i < 10; ++i)
                    app.processEvents();
                const QImage ti = tm->grab().toImage();
                ti.save(QDir(outDir).filePath(QStringLiteral("ui_menu_tray.png")));
                out << "menu tray size=" << ti.width() << "x" << ti.height() << "\n";
                tm->hide();
            }
        }
        out.flush();
    }

    auto *canvas = w.findChild<Canvas *>();
    if (canvas)
    {
        // 打开取色器并模拟鼠标悬停，触发放大镜与像素信息
        canvas->setPickerEnabled(true);
        const QPoint pos(canvas->width() / 2, canvas->height() / 2);
        QMouseEvent move(QEvent::MouseMove, pos, canvas->mapToGlobal(pos), Qt::NoButton,
                         Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(canvas, &move);
        app.processEvents();
        w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_picker.png")));
        out << "picker saved\n";
        canvas->setPickerEnabled(false);
    }

    // 切换图片保留缩放 + 状态栏会话序号「12 / 348」
    {
        auto *cv = w.findChild<Canvas *>();
        bool zoomOk = false;
        bool indexOk = false;
        QTemporaryDir tmp;
        if (cv && !w.isLoading() && tmp.isValid())
        {
            const QString p1 = QDir(tmp.path()).filePath(QStringLiteral("a_one.png"));
            const QString p2 = QDir(tmp.path()).filePath(QStringLiteral("b_two.png"));
            QImage img1(320, 240, QImage::Format_RGB32);
            img1.fill(Qt::darkCyan);
            img1.save(p1);
            QImage img2(64, 48, QImage::Format_RGB32);
            img2.fill(Qt::magenta);
            img2.save(p2);

            // ① 缩放保留：手动放大到 250%（脱离自适应），切换后比例应保持
            cv->setScale(2.5, QPointF(cv->width() / 2.0, cv->height() / 2.0));
            app.processEvents();
            const double zoomBefore = cv->scale();
            w.openPath(p1); // 目录里只有这一张，会话列表就是 [a_one]
            QElapsedTimer lw;
            lw.start();
            while (w.isLoading() && lw.elapsed() < 20000)
            {
                app.processEvents();
                QThread::msleep(1);
            }
            for (int i = 0; i < 20; ++i)
                app.processEvents();
            zoomOk = qFuzzyCompare(cv->scale(), zoomBefore) && !cv->isFitMode();

            // ② 状态栏序号：再开同目录第二张 → 「2 / 2」，上一张 → 「1 / 2」
            auto *idxLabel = w.findChild<QLabel *>(QStringLiteral("statusIndex"));
            w.openPath(p2);
            QElapsedTimer lw2;
            lw2.start();
            while (w.isLoading() && lw2.elapsed() < 20000)
            {
                app.processEvents();
                QThread::msleep(1);
            }
            for (int i = 0; i < 20; ++i)
                app.processEvents();
            if (idxLabel)
            {
                indexOk = idxLabel->isVisible() && idxLabel->text() == QStringLiteral("2 / 2");
                for (QMenu *m : w.menuBar()->findChildren<QMenu *>())
                {
                    bool done = false;
                    for (QAction *ia : m->actions())
                    {
                        if (ia->text() == QStringLiteral("上一张") && ia->isEnabled())
                        {
                            ia->trigger();
                            QElapsedTimer lw3;
                            lw3.start();
                            while (w.isLoading() && lw3.elapsed() < 20000)
                            {
                                app.processEvents();
                                QThread::msleep(1);
                            }
                            for (int i = 0; i < 20; ++i)
                                app.processEvents();
                            indexOk = indexOk && idxLabel->text() == QStringLiteral("1 / 2");
                            done = true;
                            break;
                        }
                    }
                    if (done)
                        break;
                }
            }
        }
        out << (zoomOk ? "zoom keep ok" : "ZOOM KEEP FAILED")
            << " scale=" << (cv ? QString::number(cv->scale()) : QStringLiteral("-")) << "\n";
        out << (indexOk ? "index label ok" : "INDEX LABEL FAILED") << "\n";
        out.flush();
    }

    if (auto *tabs = w.findChild<QTabWidget *>())
    {
        tabs->setCurrentIndex(1);
        app.processEvents();
        w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_histogram.png")));
        out << "histogram saved\n";
    }

    // 无边框窗口按钮：最大化 → 截图 → 还原
    QToolButton *minBtn = nullptr, *maxBtn = nullptr, *closeBtn = nullptr;
    for (QToolButton *b : w.findChildren<QToolButton *>())
    {
        if (b->objectName() == QLatin1String("winClose"))
            closeBtn = b;
        else if (b->objectName() == QLatin1String("winBtn"))
        {
            if (b->toolTip().contains(QStringLiteral("最小化")))
                minBtn = b;
            else if (b->toolTip().contains(QStringLiteral("最大化")))
                maxBtn = b;
        }
    }
    if (minBtn && maxBtn && closeBtn)
    {
        maxBtn->click();
        QElapsedTimer st;
        st.start();
        while (!w.isMaximized() && st.elapsed() < 3000)
        {
            app.processEvents();
            QThread::msleep(10);
        }
        w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_maximized.png")));
        out << (w.isMaximized() ? "maximized ok" : "MAXIMIZE FAILED") << "\n";
        maxBtn->click();
        st.restart();
        while (w.isMaximized() && st.elapsed() < 3000)
        {
            app.processEvents();
            QThread::msleep(10);
        }
        out << (w.isMaximized() ? "RESTORE FAILED" : "restore ok") << "\n";
        out << "win buttons ok\n";
    }
    else
    {
        out << "WINDOW BUTTONS MISSING\n";
    }
    out.flush();

    // 窗口置顶：切换后窗口标志应带上 WindowStaysOnTopHint，并保持原显示状态
    {
        QAction *pinAct = nullptr;
        for (QAction *a : w.findChildren<QAction *>())
        {
            if (a->text() == QStringLiteral("窗口置顶"))
            {
                pinAct = a;
                break;
            }
        }
        if (pinAct)
        {
            const bool wasMax = w.isMaximized();
            const bool wasVisible = w.isVisible();
#ifdef Q_OS_WIN
            const quintptr hwndBefore = reinterpret_cast<quintptr>(w.winId());
#endif
            pinAct->trigger();
            for (int i = 0; i < 20; ++i)
                app.processEvents();
#ifdef Q_OS_WIN
            const bool on = (GetWindowLongPtr(reinterpret_cast<HWND>(w.winId()), GWL_EXSTYLE) &
                             WS_EX_TOPMOST) != 0;
#else
            const bool on = (w.windowFlags() & Qt::WindowStaysOnTopHint) != 0;
#endif
            w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_pinned.png")));
            out << (on ? "always-on-top ok" : "ALWAYS-ON-TOP FAILED") << "\n";
            out << ((wasMax == w.isMaximized()) ? "pin keeps state ok" : "PIN STATE CHANGED")
                << "\n";
#ifdef Q_OS_WIN
            out << ((hwndBefore == reinterpret_cast<quintptr>(w.winId()))
                        ? "no window recreate ok"
                        : "WINDOW RECREATED (flicker)")
                << "\n";
            out << ((wasVisible == w.isVisible()) ? "pin keeps visibility ok"
                                                  : "WINDOW HIDDEN BY PIN")
                << "\n";
#endif
            pinAct->trigger();
            for (int i = 0; i < 20; ++i)
                app.processEvents();
#ifdef Q_OS_WIN
            const bool stillTop =
                (GetWindowLongPtr(reinterpret_cast<HWND>(w.winId()), GWL_EXSTYLE) &
                 WS_EX_TOPMOST) != 0;
#else
            const bool stillTop = (w.windowFlags() & Qt::WindowStaysOnTopHint) != 0;
#endif
            out << (stillTop ? "UNPIN FAILED" : "unpin ok") << "\n";
        }
        else
        {
            out << "PIN ACTION MISSING\n";
        }
        out.flush();
    }

    // 工具栏 / 缩略图条折叠：切换后对应控件应隐藏，再切回显示
    {
        QAction *barAct = nullptr;
        QAction *filmAct = nullptr;
        for (QAction *a : w.findChildren<QAction *>())
        {
            if (a->text() == QStringLiteral("显示工具栏"))
                barAct = a;
            else if (a->text() == QStringLiteral("显示缩略图条"))
                filmAct = a;
        }
        if (barAct && filmAct)
        {
            barAct->setChecked(false);
            filmAct->setChecked(false);
            for (int i = 0; i < 20; ++i)
                app.processEvents();
            const bool bothHidden = !w.findChildren<QToolBar *>().isEmpty() &&
                                    !w.findChildren<QToolBar *>().constFirst()->isVisible() &&
                                    !w.findChildren<FilmStrip *>().constFirst()->isVisible();
            w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_collapsed.png")));
            out << (bothHidden ? "toolbar+film hide ok" : "TOGGLE HIDE FAILED") << "\n";
            barAct->setChecked(true);
            filmAct->setChecked(true);
            for (int i = 0; i < 20; ++i)
                app.processEvents();
            const bool bothShown = w.findChildren<QToolBar *>().constFirst()->isVisible() &&
                                   w.findChildren<FilmStrip *>().constFirst()->isVisible();
            out << (bothShown ? "toolbar+film show ok" : "TOGGLE SHOW FAILED") << "\n";
        }
        else
        {
            out << "TOGGLE ACTIONS MISSING\n";
        }
        out.flush();
    }

    // 画布左右切换按钮：默认隐藏，鼠标靠近才浮现，点击发出 navRequested
    if (Canvas *canvas = w.findChild<Canvas *>())
    {
        canvas->setNavButtonsEnabled(true);
        // 先移开鼠标
        {
            QMouseEvent leave(QEvent::Leave, QPointF(-1, -1), Qt::NoButton, Qt::NoButton,
                              Qt::NoModifier);
            QApplication::sendEvent(canvas, &leave);
        }
        for (int i = 0; i < 10; ++i)
            app.processEvents();
        canvas->grab().save(QDir(outDir).filePath(QStringLiteral("ui_nav_hidden.png")));
        const QImage hiddenImg = canvas->grab().toImage();

        // 悬停到左按钮热区（中心左侧 12+宽/2 处）
        const int d = qBound(40, canvas->height() / 9, 56);
        const QPointF hoverPos(12 + d / 2.0, canvas->height() / 2.0);
        {
            QMouseEvent move(QEvent::MouseMove, hoverPos, Qt::NoButton, Qt::NoButton,
                             Qt::NoModifier);
            QApplication::sendEvent(canvas, &move);
        }
        for (int i = 0; i < 10; ++i)
            app.processEvents();
        canvas->grab().save(QDir(outDir).filePath(QStringLiteral("ui_nav_hover.png")));
        const QImage hoverImg = canvas->grab().toImage();
        out << (hiddenImg != hoverImg ? "nav appears on hover ok" : "NAV HOVER FAILED") << "\n";
        out.flush();

        // 点击左按钮，应发出 navRequested(-1)
        int got = 0;
        QObject::connect(canvas, &Canvas::navRequested, canvas, [&got](int delta) { got = delta; });
        canvas->setNavButtonsEnabled(true); // 防止期间 refreshActions() 又把它关掉
        {

            // 必须给真实的 screenPos：否则 globalPos 会等于 localPos，
            // 落在主窗口左边缘的缩放检测带里，被 MainWindow::eventFilter 当拖拽缩放吞掉。
            const QPointF gpos = canvas->mapToGlobal(hoverPos.toPoint());
            QMouseEvent press(QEvent::MouseButtonPress, hoverPos, gpos, Qt::LeftButton,
                              Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(canvas, &press);
            QMouseEvent rel(QEvent::MouseButtonRelease, hoverPos, gpos, Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(canvas, &rel);
        }
        // 注意：不要在这里跑 processEvents 等翻页加载完成——prevImage() 会重新读
        // 文件（本用例的 SVG 有 10MB），会把这个同步断言拖成超时。
        // 信号在 sendEvent 里已经同步发出，直接断言即可。
        out << (got == -1 ? "nav click emits -1 ok" : "NAV CLICK FAILED") << "\n";
        out.flush();

        // 禁用后点击同位置不应再发信号
        canvas->setNavButtonsEnabled(false);
        got = 0;
        {
            // 必须给真实的 screenPos：否则 globalPos 会等于 localPos，
            // 落在主窗口左边缘的缩放检测带里，被 MainWindow::eventFilter 当拖拽缩放吞掉。
            const QPointF gpos = canvas->mapToGlobal(hoverPos.toPoint());
            QMouseEvent press(QEvent::MouseButtonPress, hoverPos, gpos, Qt::LeftButton,
                              Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(canvas, &press);
            QMouseEvent rel(QEvent::MouseButtonRelease, hoverPos, gpos, Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(canvas, &rel);
        }
        out << (got == 0 ? "nav disabled no signal ok" : "NAV DISABLE FAILED") << "\n";
        out.flush();
    }

    // 浮动信息面板：应为无边框窗口、自绘标题栏
    if (QDockWidget *dock = w.findChild<QDockWidget *>(QStringLiteral("infoDock")))
    {
        dock->setFloating(true);
        for (int i = 0; i < 30; ++i)
            app.processEvents();
        dock->grab().save(QDir(outDir).filePath(QStringLiteral("ui_dock_floating.png")));
        const bool frameless = (dock->windowFlags() & Qt::FramelessWindowHint) != 0;
        out << (frameless ? "dock floating frameless ok" : "DOCK FRAMELESS FAILED") << "\n";
        out.flush();
        dock->setFloating(false);
        for (int i = 0; i < 30; ++i)
            app.processEvents();
        w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_dock_docked.png")));
        out << "dock docked saved\n";
    }

    // 皮肤：唯一入口是「设置 → 外观与窗口 → 主题皮肤」（顶部菜单里早已不再挂
    // 一套主题动作）。逐套切换并截图，验证取色 / 图标 / 控件全部跟随；
    // 同时盯住顶部「设置」——QMenuBar 对带图标的动作只画图标不画文字，
    // 换肤时 refreshIcons() 一旦把齿轮重建回来，文字就没了
    // （同时留下评审用的对照图 ui_theme_<id>.png）
    {
        const QString original = theme::currentId();
        bool settingsTextOnly = true;
        int applied = 0;

        auto settingsAction = [&w]() -> QAction *
        {
            for (QAction *a : w.menuBar()->actions())
            {
                if (a->text() == QStringLiteral("设置") && !a->menu())
                    return a;
            }
            return nullptr;
        };
        auto textOnlyNow = [&]()
        {
            QAction *a = settingsAction();
            return a != nullptr && a->text() == QStringLiteral("设置") && a->icon().isNull();
        };

        // 打开设置窗口，在模态里把皮肤切到 id，再关窗。
        // 用轮询定时器而不是固定延时：定时器可能比对话框先到。
        auto switchViaSettings = [&](const QString &id) -> bool
        {
            QAction *act = settingsAction();
            if (!act)
                return false;
            auto *poll = new QTimer(&w);
            poll->setInterval(25);
            QObject::connect(
                poll, &QTimer::timeout, poll,
                [&, poll, id]()
                {
                    auto *dlg = qobject_cast<SettingsDialog *>(QApplication::activeModalWidget());
                    if (!dlg)
                        return; // 窗口还没起来，下一拍再看
                    poll->stop();
                    if (auto *combo =
                            dlg->findChild<QComboBox *>(QStringLiteral("settingsThemeCombo")))
                    {
                        const int idx = combo->findData(id);
                        if (idx >= 0)
                            combo->setCurrentIndex(idx); // → themeRequested → applyTheme
                    }
                    dlg->accept();
                });
            poll->start();
            act->trigger(); // exec() 阻塞，直到上面的定时器关掉窗口
            poll->stop();
            poll->deleteLater();
            return theme::currentId() == id;
        };

        for (const theme::Info &info : theme::available())
        {
            const bool same = switchViaSettings(info.id);
            if (same)
                ++applied;
            if (!textOnlyNow())
            {
                settingsTextOnly = false;
                out << "theme " << info.id << " settings turned into icon\n";
            }
            QElapsedTimer tt;
            tt.start();
            while (tt.elapsed() < 300)
                app.processEvents();
            out << "theme " << info.id << (same ? " ok" : " FAILED") << "\n";
            w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_theme_%1.png").arg(info.id)));
        }
        // 回到启动时的皮肤，后面的截图继续以它为基线
        const bool backOk = switchViaSettings(original);
        for (int i = 0; i < 10; ++i)
            app.processEvents();
        // 回到基线皮肤后再确认一次：状态与切换前一致
        if (!textOnlyNow())
            settingsTextOnly = false;
        out << "menu settings text-only=" << settingsTextOnly
            << (settingsTextOnly ? " ok" : " FAILED") << " themes=" << applied << "/"
            << theme::available().size() << " back=" << backOk << "\n";
    }
    // 像素网格：①开关必须真的有区别（曾经 drawGrid 不看 m_grid，6 倍以上一直在画）
    // ②深色 / 浅色底上都要看得见线（曾经固定半透明黑，深色图上直接消失）
    {
        auto *canvas = w.findChild<Canvas *>();
        QAction *gridAct = nullptr;
        for (QAction *a : w.findChildren<QAction *>())
        {
            if (a->text() == QStringLiteral("像素网格"))
                gridAct = a;
        }
        const bool canRun = canvas && gridAct;
        bool toggleWorks = false, contrastOk = false;
        int gridPx = 0, seenLight = 0, seenDark = 0, badLight = 0, badDark = 0;
        if (canRun)
        {
            const QImage saved = canvas->image();
            // 左半近黑、右半纯白：同一条线跨两种底子，专门盯「深色图上也看得见」
            QImage half(48, 24, QImage::Format_RGB32);
            half.fill(Qt::white);
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 24; ++x)
                    half.setPixelColor(x, y, QColor(16, 16, 16));
            canvas->setImage(half);
            canvas->setScale(8.0, QPointF(canvas->width() / 2.0, canvas->height() / 2.0));

            auto shot = [&]()
            {
                for (int i = 0; i < 4; ++i)
                    app.processEvents();
                return canvas->grab().toImage();
            };
            gridAct->setChecked(false);
            const QImage off = shot();
            gridAct->setChecked(true);
            const QImage on = shot();
            gridAct->setChecked(false);
            const QImage offAgain = shot();
            off.save(QDir(outDir).filePath(QStringLiteral("ui_grid_off.png")));
            on.save(QDir(outDir).filePath(QStringLiteral("ui_grid_on.png")));

            auto luma = [](const QColor &c)
            { return (c.red() * 299 + c.green() * 587 + c.blue() * 114) / 1000; };
            // 与「关」的渲染逐像素相减：差异像素就是网格线本身
            for (int y = 0; y < on.height(); ++y)
            {
                for (int x = 0; x < on.width(); ++x)
                {
                    const QColor a = off.pixelColor(x, y);
                    const QColor b = on.pixelColor(x, y);
                    if (a == b)
                        continue;
                    ++gridPx;
                    const int la = luma(a);
                    const int lb = luma(b);
                    if (la >= 200)
                    {
                        ++seenLight;
                        if (lb >= 200)
                            ++badLight; // 浅色底上没变暗 = 看不见
                    }
                    else if (la <= 60)
                    {
                        ++seenDark;
                        if (lb <= 60)
                            ++badDark; // 深色底上没变亮 = 看不见
                    }
                }
            }
            toggleWorks = gridPx > 200 && off == offAgain;
            contrastOk = seenLight > 50 && seenDark > 50 && badLight == 0 && badDark == 0;

            // 还原真实图片，后面的用例照旧；顺手留一张真实图上的观感截图
            canvas->setImage(saved);
            gridAct->setChecked(true);
            canvas->setScale(8.0, QPointF(canvas->width() / 2.0, canvas->height() / 2.0));
            for (int i = 0; i < 4; ++i)
                app.processEvents();
            canvas->grab().save(QDir(outDir).filePath(QStringLiteral("ui_grid_photo.png")));
            gridAct->setChecked(false);
            canvas->fit();
        }
        const bool ok = canRun && toggleWorks && contrastOk;
        out << (ok ? "pixel grid ok" : "PIXEL GRID FAILED") << " offDiff=" << gridPx
            << " light=" << seenLight << "/" << badLight << " dark=" << seenDark << "/" << badDark
            << "\n";
        out.flush();
    }

    // 「文件 → 重置参数」：改完宽高应立刻按新参数重新解码
    {
        QAction *yuvAct = nullptr;
        for (QAction *a : w.findChildren<QAction *>())
        {
            if (a->shortcut() == QKeySequence(QStringLiteral("Ctrl+Shift+Y")))
                yuvAct = a;
        }
        auto *c = w.findChild<Canvas *>();
        if (yuvAct && c && c->hasImage() && !yuvAct->isEnabled())
        {
            out << "yuv respec skipped (not a raw file)\n";
            out.flush();
        }
        else if (yuvAct && c && c->hasImage() && c->image().width() >= 4)
        {
            const QSize before = c->image().size();
            bool opened = false;
            QTimer::singleShot(0, &w,
                               [&opened, before]()
                               {
                                   auto *dlg = qobject_cast<YuvOpenDialog *>(
                                       QApplication::activeModalWidget());
                                   if (!dlg)
                                       return;
                                   opened = true;
                                   // 「改一边自动算另一边」默认勾选，先取消，才好在保持高度的情况下改宽度
                                   if (auto *link = dlg->findChild<QCheckBox *>())
                                       link->setChecked(false);
                                   // 宽度是 range 2..16384 的 spinbox；帧号那个是 0..999999
                                   for (QSpinBox *s : dlg->findChildren<QSpinBox *>())
                                   {
                                       if (s->minimum() == 2 && s->value() == before.width())
                                       {
                                           s->setValue(before.width() / 2);
                                           break;
                                       }
                                   }
                                   dlg->accept();
                               });
            yuvAct->trigger();
            for (int i = 0; i < 30; ++i)
                app.processEvents();
            const QSize after = c->image().size();
            const bool ok =
                opened && after.width() == before.width() / 2 && after.height() == before.height();
            out << (ok ? "yuv respec ok" : "YUV RESPEC FAILED") << " " << before.width() << "x"
                << before.height() << " -> " << after.width() << "x" << after.height() << "\n";
            out.flush();
        }
    }
    // 「文件 → 关闭」：关掉当前文件后应回到无图初始状态，动作自身禁用
    {
        QAction *closeAct = nullptr;
        for (QAction *a : w.findChildren<QAction *>())
        {
            if (a->text() == QStringLiteral("关闭") &&
                a->shortcut() == QKeySequence(QStringLiteral("Ctrl+W")))
                closeAct = a;
        }
        auto *c = w.findChild<Canvas *>();
        if (closeAct && c)
        {
            const bool enabledBefore = closeAct->isEnabled() && c->hasImage();
            closeAct->trigger();
            for (int i = 0; i < 20; ++i)
                app.processEvents();
            const bool on = !closeAct->isEnabled() && !c->hasImage() &&
                            w.windowTitle() == QStringLiteral("ImgLooking");
            out << (on && enabledBefore ? "close file ok" : "CLOSE FILE FAILED") << "\n";
            out.flush();
        }
        else
        {
            out << "CLOSE ACTION MISSING\n";
            out.flush();
        }
    }

    // 「设置 → 设置…」：模态打开 → 关掉「格式转换」按钮 → 工具栏立即重建 → 恢复
    {
        bool opened = false;
        bool toolbarOk = false;
        QTimer::singleShot(
            0, &w,
            [&opened, &toolbarOk, &w, &outDir]()
            {
                auto *dlg = qobject_cast<SettingsDialog *>(QApplication::activeModalWidget());
                if (!dlg)
                    return;
                opened = true;
                auto *bar = w.findChild<QToolBar *>();
                QAction *conv = nullptr;
                for (QAction *a : w.findChildren<QAction *>())
                {
                    if (a->text() == QStringLiteral("格式转换…"))
                        conv = a;
                }
                const bool before = bar && conv && bar->actions().contains(conv);
                // 关掉「格式转换」按钮
                QCheckBox *convBox = nullptr;
                for (QCheckBox *b : dlg->findChildren<QCheckBox *>())
                {
                    if (b->property("tbId").toString() == QStringLiteral("convert"))
                        convBox = b;
                }
                if (convBox)
                    convBox->setChecked(false);
                for (int i = 0; i < 10; ++i)
                    QApplication::processEvents();
                const bool after = bar && conv && !bar->actions().contains(conv);
                toolbarOk = before && after;
                if (convBox)
                    convBox->setChecked(true); // 恢复
                for (int i = 0; i < 10; ++i)
                    QApplication::processEvents();
                dlg->grab().save(QDir(outDir).filePath(QStringLiteral("ui_settings.png")));
                dlg->accept();
            });
        QAction *settingsAct = nullptr;
        for (QAction *a : w.findChildren<QAction *>())
        {
            if (a->text() == QStringLiteral("设置"))
                settingsAct = a;
        }
        if (settingsAct)
        {
            settingsAct->trigger();
            for (int i = 0; i < 30; ++i)
                app.processEvents();
            out << (opened && toolbarOk ? "settings modal + toolbar customize ok"
                                        : "SETTINGS MODAL FAILED")
                << " opened=" << opened << " toolbar=" << toolbarOk << "\n";
            out.flush();
        }
        else
        {
            out << "SETTINGS ACTION MISSING\n";
            out.flush();
        }
    }

    // 「帮助 → 关于」：必须显示版本号（版本号单一来源是 CMake 的 project VERSION）
    {
        bool opened = false;
        bool hasVersion = false;
        QTimer::singleShot(0, &w,
                           [&opened, &hasVersion]()
                           {
                               auto *dlg = QApplication::activeModalWidget();
                               if (!dlg)
                                   return;
                               opened = true;
                               const QString want = QStringLiteral(IMGLOOKING_VERSION);
                               for (QLabel *l : dlg->findChildren<QLabel *>())
                               {
                                   if (l->text().contains(want))
                                       hasVersion = true;
                               }
                               if (auto *d = qobject_cast<QDialog *>(dlg))
                                   d->accept();
                           });
        QAction *aboutAct = nullptr;
        for (QAction *a : w.findChildren<QAction *>())
        {
            if (a->text().startsWith(QStringLiteral("关于")))
                aboutAct = a;
        }
        if (aboutAct)
        {
            aboutAct->trigger();
            for (int i = 0; i < 30; ++i)
                app.processEvents();
            out << (opened && hasVersion ? "about version ok" : "ABOUT VERSION FAILED")
                << " v=" << QStringLiteral(IMGLOOKING_VERSION) << "\n";
            out.flush();
        }
        else
        {
            out << "ABOUT ACTION MISSING\n";
            out.flush();
        }
    }

    // 剪贴板 → 临时图：粘贴 SVG 源码应直接显示，且不进「最近打开」
    auto pasteAction = [&w]() -> QAction *
    {
        for (QAction *a : w.findChildren<QAction *>())
        {
            if (a->text() == QStringLiteral("粘贴为图片"))
                return a;
        }
        return nullptr;
    };
    auto triggerPaste = [&](const QString &what)
    {
        QAction *act = pasteAction();
        if (!act)
        {
            out << "PASTE ACTION MISSING\n";
            out.flush();
            return false;
        }
        act->trigger();
        QElapsedTimer t;
        t.start();
        while (w.isLoading() && t.elapsed() < 90000)
        {
            app.processEvents();
            QThread::msleep(5);
        }
        for (int i = 0; i < 10; ++i)
            app.processEvents();
        out << "paste " << what << " title=" << w.windowTitle() << "\n";
        out.flush();
        return true;
    };

    {
        QClipboard *cb = QApplication::clipboard();
        const QString svg =
            QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' width='160' height='90'>"
                           "<rect width='160' height='90' fill='#2d7ff9'/>"
                           "<circle cx='80' cy='45' r='30' fill='#ffffff'/></svg>");
        cb->setText(svg);
        const bool triggered = triggerPaste(QStringLiteral("svg"));
        auto *cv = w.findChild<Canvas *>();
        const bool ok =
            triggered && cv && cv->hasImage() && w.windowTitle().contains(QStringLiteral("剪贴板"));
        QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
        const bool polluted =
            st.value(QStringLiteral("recent/files"))
                .toStringList()
                .contains(clipboard::tempDir() + QLatin1Char('/') +
                          clipboard::tempFileName(svg.toUtf8(), QStringLiteral("svg")));
        out << (ok && !polluted ? "paste svg ok" : "PASTE SVG FAILED")
            << " image=" << (cv && cv->hasImage()) << " recentPolluted=" << polluted << "\n";
        out.flush();
        if (cv)
            w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_paste_svg.png")));

        // 连续粘贴第二段代码：不能覆盖第一张，缩略图条里应排成两张
        const QString svg2 =
            QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' width='120' height='120'>"
                           "<rect width='120' height='120' fill='#e0533d'/>"
                           "<rect x='30' y='30' width='60' height='60' fill='#ffe08a'/></svg>");
        cb->setText(svg2);
        const bool t1b = triggerPaste(QStringLiteral("svg2"));
        QStringList pasted;
        if (auto *film = w.findChild<FilmStrip *>())
        {
            for (int i = 0; i < film->count(); ++i)
                pasted << film->item(i)->data(Qt::UserRole).toString();
        }
        const bool okMulti = t1b && pasted.size() == 2 && pasted.at(0) != pasted.at(1) &&
                             QFileInfo::exists(pasted.at(0)) && QFileInfo::exists(pasted.at(1)) &&
                             w.windowTitle().contains(QStringLiteral("2/2"));
        out << (okMulti ? "paste multi ok" : "PASTE MULTI FAILED") << " count=" << pasted.size()
            << " names="
            << (pasted.isEmpty() ? QString()
                                 : QFileInfo(pasted.first()).fileName() + QStringLiteral(",") +
                                       QFileInfo(pasted.last()).fileName())
            << "\n";
        out.flush();

        // 点回第一张：内容要跟着换回蓝底白圆（而不是仍显示第二张）
        if (auto *film = w.findChild<FilmStrip *>())
        {
            if (film->count() == 2)
            {
                film->itemClicked(film->item(0));
                for (int i = 0; i < 10; ++i)
                    app.processEvents();
                const QImage img = cv ? cv->image() : QImage();
                const bool okSwitch = !img.isNull() &&
                                      w.windowTitle().contains(QStringLiteral("1/2")) &&
                                      img.pixelColor(img.width() / 2, 4).blue() > 150;
                out << (okSwitch ? "paste switch ok" : "PASTE SWITCH FAILED")
                    << " title=" << w.windowTitle() << "\n";
                out.flush();
            }
        }

        // 剪贴板位图：截图复制后 Ctrl+V 也应该能看
        QImage shot(120, 60, QImage::Format_RGB32);
        shot.fill(QColor(0x33, 0x99, 0x66));
        cb->setImage(shot);
        const bool t2 = triggerPaste(QStringLiteral("image"));
        const bool ok2 =
            t2 && cv && cv->hasImage() && w.windowTitle().contains(QStringLiteral("剪贴板"));
        out << (ok2 ? "paste image ok" : "PASTE IMAGE FAILED") << "\n";
        out.flush();
        if (cv)
            w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_paste_multi.png")));

        // 「移除此临时图」：Delete 动作只对粘贴临时图可用；触发后磁盘文件应
        // 被删除、缩略图条减一、自动跳到相邻图；全删完回到空状态后动作应禁用
        {
            QAction *actRemove = nullptr, *actReveal = nullptr;
            for (QAction *a : w.findChildren<QAction *>())
            {
                if (a->text() == QStringLiteral("移除此临时图"))
                    actRemove = a;
                else if (a->text() == QStringLiteral("在资源管理器中显示"))
                    actReveal = a;
            }
            QStringList paths;
            if (auto *film = w.findChild<FilmStrip *>())
            {
                for (int i = 0; i < film->count(); ++i)
                    paths << film->item(i)->data(Qt::UserRole).toString();
            }
            const QString pngPath = paths.value(paths.size() - 1); // 刚粘贴的位图
            const QString svg2Path = paths.value(1);
            const bool enabledOnTemp =
                actRemove && actReveal && actRemove->isEnabled() && clipboard::isTempPath(pngPath);

            // 画布右键菜单截图：当前正是粘贴的临时图，菜单里应有「移除此临时图 Del」，
            // 用于回归「文字与快捷键叠字」问题（widenMenu 宽度补偿是否生效）
            QTimer::singleShot(
                250, &w,
                [&app, &out, &outDir]()
                {
                    if (QWidget *pop = QApplication::activePopupWidget())
                    {
                        const QImage im = pop->grab().toImage();
                        im.save(QDir(outDir).filePath(QStringLiteral("ui_menu_canvas.png")));
                        out << "menu canvas size=" << im.width() << "x" << im.height() << "\n";
                        pop->close(); // 关掉菜单，让 showCanvasMenu 里的 exec 返回
                    }
                });
            {
                const QPoint cpos = cv->rect().center();
                QContextMenuEvent cev(QContextMenuEvent::Mouse, cpos, cv->mapToGlobal(cpos));
                QApplication::sendEvent(cv, &cev);
                for (int i = 0; i < 40; ++i)
                    app.processEvents();
            }

            auto filmCount = [&w]()
            {
                if (auto *film = w.findChild<FilmStrip *>())
                    return film->count();
                return 0;
            };
            auto filmCurrent = [&w]() -> QString
            {
                if (auto *film = w.findChild<FilmStrip *>())
                    if (film->currentItem())
                        return film->currentItem()->data(Qt::UserRole).toString();
                return QString();
            };

            if (actRemove)
                actRemove->trigger(); // 删位图（最后一张）→ 跳到 svg2，应显示 2/2
            for (int i = 0; i < 10; ++i)
                app.processEvents();
            const bool step1 = filmCount() == 2 && !QFileInfo::exists(pngPath) &&
                               w.windowTitle().contains(QStringLiteral("2/2"));

            if (actRemove)
                actRemove->trigger(); // 删 svg2 → 剩 svg1，当前项应是它
            for (int i = 0; i < 10; ++i)
                app.processEvents();
            const bool step2 =
                filmCount() == 1 && !QFileInfo::exists(svg2Path) && filmCurrent() != svg2Path;

            if (actRemove)
                actRemove->trigger(); // 删最后一张 → 空状态，动作应禁用
            for (int i = 0; i < 10; ++i)
                app.processEvents();
            const bool step3 = filmCount() == 0 && !actRemove->isEnabled() && !cv->hasImage();

            const bool okRemove = enabledOnTemp && step1 && step2 && step3;
            out << (okRemove ? "remove temp ok" : "REMOVE TEMP FAILED")
                << " enabled=" << enabledOnTemp << " step1=" << step1 << " step2=" << step2
                << " step3=" << step3 << "\n";
            out.flush();
        }

        // Mermaid：内置渲染库可用才测（排版一次，比普通格式慢）。
        // 先把当前图关掉再粘贴，hasImage 就只能是这次渲染出来的
        const bool mmdOk = mermaid::canRender();
        out << "mermaid native=" << mmdOk << "\n";
        out.flush();
        if (mmdOk)
        {
            for (QAction *a : w.findChildren<QAction *>())
            {
                if (a->text() == QStringLiteral("关闭"))
                    a->trigger();
            }
            for (int i = 0; i < 10; ++i)
                app.processEvents();
            cb->setText(QStringLiteral("```mermaid\nflowchart LR\n  A[开始] --> B[结束]\n```"));
            QElapsedTimer mermaidTimer;
            mermaidTimer.start();
            const bool t3 = triggerPaste(QStringLiteral("mermaid"));
            const qint64 firstMs = mermaidTimer.elapsed();
            const bool ok3 =
                t3 && cv && cv->hasImage() && w.windowTitle().contains(QStringLiteral("Mermaid"));
            out << (ok3 ? "paste mermaid ok" : "PASTE MERMAID FAILED") << " first=" << firstMs
                << "ms\n";
            out.flush();
            if (cv)
                w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_paste_mermaid.png")));

            // 第二张 Mermaid（内容不同）：多图粘贴 + 常驻渲染器复用，应明显快于第一张
            cb->setText(QStringLiteral(
                "```mermaid\nsequenceDiagram\n  甲->>乙: 你好\n  乙-->>甲: 收到\n```"));
            mermaidTimer.restart();
            const bool t4 = triggerPaste(QStringLiteral("mermaid2"));
            const qint64 secondMs = mermaidTimer.elapsed();
            const bool ok4 = t4 && cv && cv->hasImage() &&
                             w.windowTitle().contains(QStringLiteral("2/2")) &&
                             w.windowTitle().contains(QStringLiteral("sequenceDiagram"));
            out << (ok4 ? "paste mermaid reuse ok" : "PASTE MERMAID REUSE FAILED")
                << " second=" << secondMs << "ms\n";
            out.flush();
        }
        else
        {
            out << "paste mermaid skipped (no mmdc)\n";
            out.flush();
        }
    }

    // 托盘常驻：点叉只藏窗口、托盘图标仍在、能从托盘菜单叫回来。
    // 离屏平台没有系统托盘，这段会跳过（真实桌面用 QT_QPA_PLATFORM=windows 跑）
    bool trayRan = false;
    if (QSystemTrayIcon::isSystemTrayAvailable())
    {
        auto *tray = w.findChild<QSystemTrayIcon *>();
        const bool trayVisible = tray && tray->isVisible();

        w.close(); // 等价于点窗口右上角的叉
        for (int i = 0; i < 5; ++i)
            app.processEvents();
        const bool hidden = !w.isVisible() && tray && tray->isVisible();

        // Esc 与右上角叉号绑定：同样收进托盘（托盘仍在）
        w.show();
        for (int i = 0; i < 5; ++i)
            app.processEvents();
        QKeyEvent escKey(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(&w, &escKey);
        for (int i = 0; i < 5; ++i)
            app.processEvents();
        const bool escHidden = !w.isVisible() && tray && tray->isVisible();
        out << (escHidden ? "esc close ok" : "ESC CLOSE FAILED") << "\n";
        out.flush();
        w.show();
        for (int i = 0; i < 5; ++i)
            app.processEvents();

        bool restored = false;
        bool hasShowItem = false;
        bool hasSettingsItem = false;
        bool hasQuitItem = false;
        bool noCloseToTrayItem = true;
        bool quitWorks = false;
        // 托盘菜单不再挂 setContextMenu（Windows 原生 TrackPopupMenu 无法被
        // 程序主动收掉，见 setupTray），改为右键时手动 popup——测试直接按
        // 「含『彻底退出』的菜单」找它，触发里面的动作验证行为
        QMenu *trayMenu = nullptr;
        if (tray)
        {
            for (QMenu *m : w.findChildren<QMenu *>())
            {
                bool hasQuit = false;
                for (QAction *a : m->actions())
                    if (a->text() == QStringLiteral("彻底退出"))
                        hasQuit = true;
                if (hasQuit)
                {
                    trayMenu = m;
                    break;
                }
            }
        }
        if (tray && trayMenu)
        {
            QAction *quitAct = nullptr;
            for (QAction *a : trayMenu->actions())
            {
                if (a->text() == QStringLiteral("显示主窗口"))
                {
                    hasShowItem = true;
                    a->trigger();
                }
                else if (a->text() == QStringLiteral("设置"))
                    hasSettingsItem = true;
                else if (a->text() == QStringLiteral("彻底退出"))
                {
                    hasQuitItem = true;
                    quitAct = a;
                }
                else if (a->text() == QStringLiteral("关闭按钮收进托盘"))
                    noCloseToTrayItem = false;
            }
            for (int i = 0; i < 5; ++i)
                app.processEvents();
            restored = w.isVisible();
            if (restored)
                w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_tray_restored.png")));

            // 「彻底退出」要能真的把窗口关掉（而不是又藏回托盘）
            if (quitAct)
            {
                quitAct->trigger();
                for (int i = 0; i < 5; ++i)
                    app.processEvents();
                quitWorks = !w.isVisible() && !tray->isVisible();
            }
        }
        const bool ok5 = trayVisible && hidden && restored && hasShowItem && hasSettingsItem &&
                         hasQuitItem && noCloseToTrayItem && quitWorks;
        out << (ok5 ? "tray hide/restore/quit ok" : "TRAY FAILED") << " tray=" << trayVisible
            << " hidden=" << hidden << " restored=" << restored << " menuitems=" << hasShowItem
            << "/" << hasSettingsItem << "/" << hasQuitItem << " clean=" << noCloseToTrayItem
            << " quit=" << quitWorks << "\n";
        out.flush();
        trayRan = true;
    }
    else
    {
        out << "tray skipped (no system tray on this platform)\n";
        out.flush();
    }

    // 局域网传图面板：打开、断言关键控件、截图（真实平台才有意义）
    {
        QAction *lan = nullptr;
        for (QAction *a : w.findChildren<QAction *>())
            if (a->text() == QStringLiteral("局域网传图…"))
                lan = a;
        if (lan)
        {
            // 默认关闭态与上次运行遗留的 QSettings 无关
            QSettings lanSt(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
            lanSt.setValue(QStringLiteral("lan/webUploadEnabled"), false);
            LanShareService::instance()->setWebUploadEnabled(false);
            lan->trigger();
            for (int i = 0; i < 15; ++i)
                app.processEvents();
            LanTransferDialog *dlg = nullptr;
            for (QWidget *tl : QApplication::topLevelWidgets())
                if ((dlg = qobject_cast<LanTransferDialog *>(tl)) != nullptr)
                    break;
            const bool okLan = dlg != nullptr && dlg->findChild<QAbstractButton *>() !=
                                                     nullptr; // 顶部「允许接收」开关存在
            out << (okLan ? "lan panel ok" : "LAN PANEL FAILED") << "\n";
            out.flush();
            if (dlg)
            {
                QTabWidget *tabs = dlg->findChild<QTabWidget *>(QStringLiteral("lanTabs"));
                QAbstractButton *webToggle =
                    dlg->findChild<QAbstractButton *>(QStringLiteral("lanWebToggle"));
                QLabel *qrLabel = dlg->findChild<QLabel *>(QStringLiteral("lanWebQr"));
                QLabel *urlLabel = dlg->findChild<QLabel *>(QStringLiteral("lanWebUrl"));
                QLabel *statusLabel = dlg->findChild<QLabel *>(QStringLiteral("lanWebStatus"));
                QPushButton *copyBtn = dlg->findChild<QPushButton *>(QStringLiteral("lanWebCopy"));
                const bool tabsOk = tabs && tabs->count() == 2 &&
                                    tabs->tabText(0) == QStringLiteral("双端互传") &&
                                    tabs->tabText(1) == QStringLiteral("扫码传图");
                // 页内不得再出现与页签重复的「扫码传图」标题（开关标签「允许扫码传图」不算）
                bool dupTitle = false;
                if (tabs)
                    for (QLabel *l : tabs->widget(1)->findChildren<QLabel *>())
                        if (l->text().trimmed() == QStringLiteral("扫码传图"))
                            dupTitle = true;
                const bool defaultOff =
                    webToggle && !webToggle->isChecked() && statusLabel &&
                    statusLabel->text().contains(QStringLiteral("服务已关闭")) && qrLabel &&
                    qrLabel->pixmap(Qt::ReturnByValue).isNull();
                if (tabs)
                    tabs->setCurrentIndex(1);
                for (int i = 0; i < 5; ++i)
                    app.processEvents();
                if (webToggle)
                    webToggle->click();
                for (int i = 0; i < 10; ++i)
                    app.processEvents();
                const QString url = LanShareService::instance()->webUploadUrl();
                QApplication::clipboard()->clear();
                if (copyBtn)
                    copyBtn->click();
                const bool webOn = webToggle && webToggle->isChecked() &&
                                   LanShareService::instance()->webUploadEnabled() &&
                                   !url.isEmpty() && url.startsWith(QStringLiteral("http://")) &&
                                   urlLabel && urlLabel->text() == url && qrLabel &&
                                   !qrLabel->pixmap(Qt::ReturnByValue).isNull() && statusLabel &&
                                   statusLabel->text().contains(QStringLiteral("服务已开启")) &&
                                   QApplication::clipboard()->text() == url;
                dlg->grab().save(QDir(outDir).filePath(QStringLiteral("ui_lan_web_upload.png")));
                const bool urlShareStillOk =
                    LanShareService::instance()->rawWebUpload() != nullptr &&
                    LanShareService::instance()->rawWebUpload()->running();
                if (webToggle)
                    webToggle->click(); // 测试结束关闭，恢复默认
                for (int i = 0; i < 5; ++i)
                    app.processEvents();
                const bool webOff = !LanShareService::instance()->webUploadEnabled() &&
                                    !LanShareService::instance()->rawWebUpload()->running() &&
                                    qrLabel && qrLabel->pixmap(Qt::ReturnByValue).isNull();
                const bool webOk =
                    tabsOk && !dupTitle && defaultOff && webOn && urlShareStillOk && webOff;
                out << (webOk ? "web upload panel ok" : "WEB UPLOAD PANEL FAILED")
                    << " tabs=" << tabsOk << " off=" << defaultOff << " on=" << webOn
                    << " running=" << urlShareStillOk << " stopped=" << webOff << "\n";
                out.flush();
                if (tabs)
                    tabs->setCurrentIndex(0);
                for (int i = 0; i < 5; ++i)
                    app.processEvents();
                dlg->grab().save(QDir(outDir).filePath(QStringLiteral("ui_lan_dialog.png")));
                dlg->close();
                for (int i = 0; i < 10; ++i)
                    app.processEvents();
            }
        }
    }

    // 二进制查看器：打开、等后台解析完成、断言字段树与 Hex 视图、截图
    {
        QAction *hexAct = nullptr;
        for (QAction *a : w.findChildren<QAction *>())
            if (a->text() == QStringLiteral("二进制查看…"))
                hexAct = a;
        if (hexAct && hexAct->isEnabled())
        {
            hexAct->trigger();
            for (int i = 0; i < 15; ++i)
                app.processEvents();
            BinViewerDialog *dlg = nullptr;
            for (QWidget *tl : QApplication::topLevelWidgets())
                if ((dlg = qobject_cast<BinViewerDialog *>(tl)) != nullptr)
                    break;
            bool parsed = false;
            bool uiOk = false;
            QString uiDetail;
            qint64 hexSize = 0;
            if (dlg)
            {
                // 后台解析线程完成后结构树根节点才有内容（未知格式也有根节点）
                const auto trees = dlg->findChildren<QTreeWidget *>();
                HexView *hex = dlg->findChild<HexView *>();
                for (int i = 0; i < 200 && !parsed; ++i)
                {
                    app.processEvents();
                    QThread::msleep(10);
                    for (QTreeWidget *t : trees)
                        if (t->topLevelItemCount() > 0)
                            parsed = true;
                }
                if (hex)
                    hexSize = hex->fileSize();

                // 「高亮」+ 三只勾选框：必须圈在一个组里（否则像「高亮结构」一个开关），
                // 且三个勾选分别对应结构 / 载荷 / 异常三类
                auto *group = dlg->findChild<QFrame *>(QStringLiteral("hexFilterGroup"));
                const QList<QCheckBox *> boxes =
                    group ? group->findChildren<QCheckBox *>() : QList<QCheckBox *>();
                bool grouped = boxes.size() == 3;
                QStringList boxText;
                for (QCheckBox *b : boxes)
                    boxText << b->text();
                grouped = grouped &&
                          boxText == QStringList({QStringLiteral("结构"), QStringLiteral("载荷"),
                                                  QStringLiteral("异常")});
                bool hasPrevBtn = false;
                for (QPushButton *b : dlg->findChildren<QPushButton *>())
                    if (b->text() == QStringLiteral("上一个"))
                        hasPrevBtn = true;

                // 载荷区间不能从文件头算起：曾经有一条 offset=0 的汇总区间，
                // 只勾「载荷」时整段数据都被涂成绿色
                bool hasPayload = false, payloadAtZero = false;
                if (hex)
                {
                    for (const HexView::Range &rg : hex->highlights())
                    {
                        if (rg.cls != 1)
                            continue;
                        hasPayload = true;
                        if (rg.start == 0)
                            payloadAtZero = true;
                    }
                }
                // 只勾「载荷」→ 过滤掩码应该正好是 2（三个勾选各自独立）
                int maskPayloadOnly = -1;
                if (boxes.size() == 3)
                {
                    boxes.at(0)->setChecked(false);
                    boxes.at(1)->setChecked(true);
                    boxes.at(2)->setChecked(false);
                    for (int i = 0; i < 4; ++i)
                        app.processEvents();
                    maskPayloadOnly = hex ? hex->classFilter() : -1;
                    for (QCheckBox *b : boxes)
                        b->setChecked(true);
                    for (int i = 0; i < 4; ++i)
                        app.processEvents();
                }
                uiOk = grouped && hasPrevBtn && !payloadAtZero && maskPayloadOnly == 2;
                uiDetail = QStringLiteral("group=%1 prev=%2 payload=%3 zero=%4 mask=%5")
                               .arg(grouped)
                               .arg(hasPrevBtn)
                               .arg(hasPayload)
                               .arg(payloadAtZero)
                               .arg(maskPayloadOnly);
                dlg->grab().save(QDir(outDir).filePath(QStringLiteral("binview_dialog.png")));
                dlg->close();
                for (int i = 0; i < 10; ++i)
                    app.processEvents();
            }
            const bool okHex = dlg != nullptr && parsed && hexSize > 0 && uiOk;
            out << (okHex ? "binview dialog ok" : "BINVIEW FAILED") << " parsed=" << parsed
                << " size=" << hexSize << " ui=" << (uiOk ? 1 : 0) << " " << uiDetail << "\n";
            out.flush();
        }
        else
        {
            out << "binview skipped (no action or no file)\n";
            out.flush();
        }

        // 直接对真实 PNG 构造对话框：验证格式识别 / 字段树 / 高亮的实际渲染
        {
            auto *dlg = new BinViewerDialog(image, nullptr);
            dlg->resize(1200, 780);
            dlg->show();
            bool parsed = false;
            const auto trees = dlg->findChildren<QTreeWidget *>();
            for (int i = 0; i < 200 && !parsed; ++i)
            {
                app.processEvents();
                QThread::msleep(10);
                for (QTreeWidget *t : trees)
                    if (t->topLevelItemCount() > 0 && t->topLevelItem(0)->childCount() > 2)
                        parsed = true;
            }
            dlg->grab().save(QDir(outDir).filePath(QStringLiteral("binview_png.png")));
            dlg->close();
            delete dlg;
            out << (parsed ? "binview png ok" : "BINVIEW PNG FAILED") << "\n";
            out.flush();
        }

        // 真实 JPEG：载荷区间必须从 FFDA 开始（曾经有一条 offset=0 的汇总区间，
        // 只勾「载荷」就把整段文件涂成绿色）
        {
            QFile f(image);
            qint64 sosOff = -1;
            if (f.open(QIODevice::ReadOnly))
            {
                const QByteArray all = f.readAll();
                if (all.startsWith(QByteArray("\xff\xd8", 2)))
                    sosOff = all.indexOf(QByteArray("\xff\xda", 2));
            }
            bool growOk = false;
            QString growDetail;
            if (sosOff < 0)
            {
                out << "binview jpeg payload skipped (not jpeg)\n";
                out.flush();
            }
            else
            {
                auto *dlg = new BinViewerDialog(image, nullptr);
                dlg->resize(1200, 780);
                dlg->show();
                HexView *hex = dlg->findChild<HexView *>();
                bool ready = false;
                for (int i = 0; i < 300 && !ready; ++i)
                {
                    app.processEvents();
                    QThread::msleep(10);
                    ready = hex && hex->fileSize() > 0 && !hex->highlights().isEmpty();
                }
                bool fromSos = false, atZero = false;
                if (hex)
                {
                    for (const HexView::Range &rg : hex->highlights())
                    {
                        if (rg.cls != 1)
                            continue;
                        if (rg.start == 0)
                            atZero = true;
                        if (rg.start == sosOff)
                            fromSos = true;
                    }
                }
                // 窗口拉大后左右两栏必须跟着长：左侧结构树、右侧 hex 都要吃满
                // 新宽度（曾经只有外框变大，内部停在初始尺寸，右边留一大片空白）
                auto *tabs = dlg->findChild<QTabWidget *>();
                const QSize hex0 = hex ? hex->size() : QSize();
                const QSize tabs0 = tabs ? tabs->size() : QSize();
                dlg->resize(dlg->width() + 260, dlg->height() + 180);
                for (int i = 0; i < 8; ++i)
                    app.processEvents();
                const bool grewW = hex && tabs && hex->width() > hex0.width() + 150 &&
                                   tabs->width() > tabs0.width() + 60;
                const bool grewH = hex && hex->height() > hex0.height() + 120;
                growOk = grewW && grewH;
                growDetail = QStringLiteral("hex %1x%2→%3x%4 tabs %5→%6")
                                 .arg(hex0.width())
                                 .arg(hex0.height())
                                 .arg(hex ? hex->width() : -1)
                                 .arg(hex ? hex->height() : -1)
                                 .arg(tabs0.width())
                                 .arg(tabs ? tabs->width() : -1);
                // 拉伸后的样子留一张评审图（左右两栏都该变宽）
                dlg->grab().save(QDir(outDir).filePath(QStringLiteral("binview_resized.png")));
                dlg->resize(1200, 780);
                for (int i = 0; i < 6; ++i)
                    app.processEvents();

                // 搜索：下一个 / 上一个 要能来回定位（FF DB 在 JPEG 里有多处）
                QLineEdit *searchEdit = nullptr;
                for (QLineEdit *e : dlg->findChildren<QLineEdit *>())
                {
                    if (e->placeholderText().contains(QStringLiteral("搜索")))
                        searchEdit = e;
                }
                QPushButton *nextBtn = nullptr, *prevBtn = nullptr;
                for (QPushButton *b : dlg->findChildren<QPushButton *>())
                {
                    if (b->text() == QStringLiteral("下一个"))
                        nextBtn = b;
                    if (b->text() == QStringLiteral("上一个"))
                        prevBtn = b;
                }
                auto waitSearch = [&](qint64 from) -> qint64
                {
                    for (int i = 0; i < 300; ++i)
                    {
                        app.processEvents();
                        QThread::msleep(5);
                        if (hex && hex->selectionStart() != from)
                            return hex->selectionStart();
                    }
                    return -1;
                };
                bool findOk = false;
                qint64 hit1 = -1, hit2 = -1, back = -1;
                if (searchEdit && nextBtn && prevBtn && hex)
                {
                    searchEdit->setText(QStringLiteral("FF DB"));
                    hex->gotoOffset(0);
                    nextBtn->click();
                    hit1 = waitSearch(-1);
                    nextBtn->click();
                    hit2 = waitSearch(hit1);
                    prevBtn->click();
                    back = waitSearch(hit2);
                    findOk = hit1 >= 0 && hit2 > hit1 && back == hit1;
                }
                // 默认尺寸下 16 字节 + ASCII 必须放得下，不该出现横向滚动
                const int hmax = hex ? hex->horizontalScrollBar()->maximum() : -1;
                const bool noHScroll = hmax == 0;
                growDetail += QStringLiteral(" find=%1(%2,%3,%4) hscroll=%5")
                                  .arg(findOk)
                                  .arg(hit1)
                                  .arg(hit2)
                                  .arg(back)
                                  .arg(hmax);

                // 压到最小尺寸：顶部按钮必须全部留在容器内（曾经搜索行比容器宽，
                // 「一键诊断」被顶出右边缘）
                bool fitOk = false;
                bool barOk = false;
                QString fitDetail;
                {
                    dlg->resize(dlg->minimumSize());
                    for (int i = 0; i < 10; ++i)
                        app.processEvents();
                    int outside = 0;
                    const QRect box = dlg->rect();
                    for (QWidget *c : dlg->findChildren<QWidget *>())
                    {
                        if (!c->isVisible() || c->parentWidget() == dlg)
                            continue;
                        if (!qobject_cast<QPushButton *>(c) && !qobject_cast<QComboBox *>(c) &&
                            !qobject_cast<QLineEdit *>(c))
                            continue;
                        const QRect g(c->mapTo(dlg, QPoint(0, 0)), c->size());
                        if (!box.contains(g))
                            ++outside;
                    }
                    fitOk = outside == 0;
                    fitDetail = QStringLiteral("outside=%1").arg(outside);
                    dlg->grab().save(QDir(outDir).filePath(QStringLiteral("binview_narrow.png")));
                }
                // 概览条：灰底只铺在中间的色条上，两端的刻度文字落在外面
                if (auto *ov = dlg->findChild<QWidget *>(QStringLiteral("hexOverview")))
                {
                    const QImage img = ov->grab().toImage();
                    // 灰底只出现在中段色条上：两端（刻度文字区）不能是 surfaceAlt，
                    // 拉满整宽时（旧实现）左右两端也会被涂成 surfaceAlt
                    // 取 y=4：在色条带内、又在刻度文字（垂直居中）之上，
                    // 否则会采到「0」「0x…」的字形像素
                    const QColor mid = img.pixelColor(img.width() / 2, 4);
                    const QColor l = img.pixelColor(2, 4);
                    const QColor r = img.pixelColor(img.width() - 3, 4);
                    barOk = l.rgb() == r.rgb() && l.rgb() != theme::tokens().surfaceAlt.rgb() &&
                            mid.rgb() != l.rgb();
                    fitDetail += QStringLiteral(" bar=%1(mid=%2 l=%3 r=%4)")
                                     .arg(barOk)
                                     .arg(mid.name(), l.name(), r.name());
                }
                dlg->resize(1200, 780);
                for (int i = 0; i < 6; ++i)
                    app.processEvents();

                // 只勾「载荷」留一张图：文件头那几行不该被染色
                for (QCheckBox *b : dlg->findChildren<QCheckBox *>())
                {
                    if (b->parent() &&
                        b->parent()->objectName() == QStringLiteral("hexFilterGroup"))
                        b->setChecked(b->text() == QStringLiteral("载荷"));
                }
                for (int i = 0; i < 6; ++i)
                    app.processEvents();
                dlg->grab().save(QDir(outDir).filePath(QStringLiteral("binview_jpeg_payload.png")));
                dlg->close();
                delete dlg;
                out << ((fromSos && !atZero && growOk && findOk) ? "binview jpeg payload ok"
                                                                 : "BINVIEW JPEG PAYLOAD FAILED")
                    << " sos=0x" << QString::number(sosOff, 16) << " fromSos=" << fromSos
                    << " atZero=" << atZero << " grow=" << growOk << " " << growDetail
                    << " fit=" << fitOk << " " << fitDetail << "\n";
                out.flush();
            }
        }

        // NV12 裸流：参数行出现、改参数后重新解析出帧/平面
        {
            const QString nv12Path = QDir(outDir).filePath(QStringLiteral("t.nv12"));
            QFile f(nv12Path);
            f.open(QIODevice::WriteOnly);
            f.write(QByteArray(12 + 5, '\x80')); // 2 帧（每帧 6B）+ 尾部多 5B
            f.close();
            auto *dlg = new BinViewerDialog(nv12Path, nullptr);
            dlg->show();
            const auto spins = dlg->findChildren<QSpinBox *>();
            bool parsed = false;
            // 等首轮解析（识别为 nv12 裸流，提示参数）
            const auto trees = dlg->findChildren<QTreeWidget *>();
            for (int i = 0; i < 200; ++i)
            {
                app.processEvents();
                QThread::msleep(10);
                bool any = false;
                for (QTreeWidget *t : trees)
                    if (t->topLevelItemCount() > 0)
                        any = true;
                if (any)
                    break;
            }
            if (spins.size() >= 4)
            {
                // 宽 2 高 2 stride 2 帧 2 → 每帧 6B，文件 17B → 尾部多 5B 诊断
                spins.at(0)->setValue(2);
                spins.at(1)->setValue(2);
                spins.at(3)->setValue(2);
                spins.at(2)->setValue(2);
                for (int i = 0; i < 200 && !parsed; ++i)
                {
                    app.processEvents();
                    QThread::msleep(10);
                    for (QTreeWidget *t : trees)
                        for (int r = 0; r < t->topLevelItemCount(); ++r)
                            for (int k = 0; k < t->topLevelItem(r)->childCount(); ++k)
                                if (t->topLevelItem(r)->child(k)->text(0).contains(
                                        QStringLiteral("帧 #")))
                                    parsed = true;
                }
            }
            dlg->grab().save(QDir(outDir).filePath(QStringLiteral("binview_nv12.png")));
            dlg->close();
            delete dlg;
            QFile::remove(nv12Path);
            out << (parsed ? "binview nv12 ok" : "BINVIEW NV12 FAILED") << " spins=" << spins.size()
                << "\n";
            out.flush();
        }
    }

    // 设置窗口：四页齐全（外观与窗口 / 文件关联 / 大模型 / 图片 URL，按基础重要性排序）+ 导航 + 浮层尺寸
    {
        bool ok = false;
        int dbgNav = -1, dbgPages = -1, dbgTb = 0, dbgExt = 0, dbgGrp = 0, dbgAiTab = -1;
        bool navOrder = false, navCompact = false, cardSizeUi = false, cardSizeSaved = false;
        bool behaviorUi = false, behaviorSaved = false, behaviorCompact = false;
        QVariant autoStartBackup, closeToTrayBackup;
        {
            QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
            autoStartBackup = st.value(QStringLiteral("behavior/autoStart"));
            closeToTrayBackup = st.value(QStringLiteral("ui/closeToTray"));
            st.remove(QStringLiteral("behavior/autoStart"));
            st.remove(QStringLiteral("ui/closeToTray"));
        }
        bool defaultValuePage = false, urlPageUi = false, urlPageSaved = false;
        bool settingsDirect = false, viewMenuOk = false;
        bool wheelSafe = false, wheelScrollable = false;
        bool tbHasNew = false, tbConfigurable = false, menusClean = false;
        bool aiNetUi = false, aiNetSaved = false;
        bool fontUi = false, fontSaved = false, fontApplied = false, fontReset = false;
        bool fontSpinbox = false;
        {
            SettingsDialog dlg(nullptr);
            dlg.show();
            // 工具栏按钮清单由主窗口传入（openSettings），独立构造时手动喂一份
            QStringList ids, labels, cats2;
            ids << QStringLiteral("open") << QStringLiteral("prev") << QStringLiteral("rotl")
                << QStringLiteral("picker") << QStringLiteral("hex") << QStringLiteral("lan");
            labels << QStringLiteral("打开") << QStringLiteral("上一张")
                   << QStringLiteral("逆时针旋转") << QStringLiteral("取色器")
                   << QStringLiteral("二进制查看") << QStringLiteral("局域网传图");
            cats2 << QStringLiteral("文件") << QStringLiteral("查看") << QStringLiteral("图像")
                  << QStringLiteral("工具") << QStringLiteral("工具") << QStringLiteral("工具");
            dlg.setToolbarButtons(ids, labels, cats2);
            auto *pages = dlg.findChild<QStackedWidget *>(QStringLiteral("settingsPages"));
            QList<QToolButton *> nav =
                dlg.findChildren<QToolButton *>(QStringLiteral("settingsNavBtn"));
            // 导航顺序按基础重要性：行为 → 外观与窗口 → 文件关联 → 大模型 → 图片 URL（放最后）
            navOrder = nav.size() == 5 && nav.at(0)->text() == QStringLiteral("行为") &&
                       nav.at(1)->text() == QStringLiteral("外观与窗口") &&
                       nav.at(2)->text() == QStringLiteral("文件关联") &&
                       nav.at(3)->text() == QStringLiteral("大模型") &&
                       nav.at(4)->text() == QStringLiteral("图片 URL");
            // 打开设置默认停在「行为」（首位）
            defaultValuePage =
                pages && pages->currentIndex() == 0 && nav.size() == 5 && nav.at(0)->isChecked();
            // 条目是紧凑横排：小图标在左、文字在右、行高接近工具栏密度，
            // 导航栏自身也不再占掉一大块宽度
            auto *navFrame = dlg.findChild<QFrame *>(QStringLiteral("settingsNav"));
            navCompact = nav.size() == 5 && navFrame != nullptr && navFrame->width() <= 160 &&
                         nav.at(0)->toolButtonStyle() == Qt::ToolButtonTextBesideIcon &&
                         nav.at(0)->iconSize().width() <= 18 && nav.at(0)->minimumHeight() <= 36 &&
                         !nav.at(0)->icon().isNull();

            // 行为页（置顶）：开机自启动默认关闭，点叉默认收进托盘；切换发出同步信号
            {
                auto *autoStart = dlg.findChild<QCheckBox *>(QStringLiteral("settingsAutoStart"));
                auto *trayRadio =
                    dlg.findChild<QRadioButton *>(QStringLiteral("settingsCloseToTray"));
                auto *quitRadio =
                    dlg.findChild<QRadioButton *>(QStringLiteral("settingsCloseToQuit"));
                behaviorUi = autoStart && trayRadio && quitRadio && !autoStart->isChecked() &&
                             trayRadio->isChecked() && !quitRadio->isChecked();
                if (behaviorUi)
                {
                    int toggled = 0;
                    auto conn = QObject::connect(trayRadio, &QRadioButton::toggled, &dlg,
                                                 [&toggled](bool) { ++toggled; });
                    quitRadio->click();
                    for (int i = 0; i < 4; ++i)
                        app.processEvents();
                    behaviorSaved =
                        toggled >= 1 && quitRadio->isChecked() && !trayRadio->isChecked();
                    QObject::disconnect(conn);
                    trayRadio->click();
                    for (int i = 0; i < 4; ++i)
                        app.processEvents();
                    dlg.grab().save(
                        QDir(outDir).filePath(QStringLiteral("ui_settings_behavior.png")));
                }
                for (int i = 0; i < 6; ++i)
                    app.processEvents();
                // 底部弹簧吃掉剩余空间：标题与分组卡片紧凑排布，不把空白均摊到各组之间
                auto *behaviorScroll =
                    qobject_cast<QScrollArea *>(pages ? pages->widget(0) : nullptr);
                auto *behaviorContent = behaviorScroll ? behaviorScroll->widget() : nullptr;
                auto *behaviorLayout = behaviorContent ? behaviorContent->layout() : nullptr;
                if (behaviorLayout && behaviorLayout->count() > 0)
                {
                    QLayoutItem *last = behaviorLayout->itemAt(behaviorLayout->count() - 1);
                    const bool bottomSpring =
                        last && last->spacerItem() &&
                        (last->spacerItem()->expandingDirections() & Qt::Vertical);
                    QList<QFrame *> cards;
                    QList<QLabel *> sections;
                    for (int i = 0; i < behaviorLayout->count(); ++i)
                    {
                        QWidget *w = behaviorLayout->itemAt(i)->widget();
                        if (auto *f = qobject_cast<QFrame *>(w))
                            if (f->objectName() == QStringLiteral("settingsCard"))
                                cards << f;
                        if (auto *l = qobject_cast<QLabel *>(w))
                            if (l->objectName() == QStringLiteral("settingsSection"))
                                sections << l;
                    }
                    const bool headerActor = behaviorLayout->count() > 0 &&
                                             behaviorLayout->itemAt(0)->geometry().bottom() > 0;
                    behaviorCompact =
                        bottomSpring && headerActor && cards.size() == 2 && sections.size() == 2 &&
                        sections.at(0)->geometry().top() -
                                behaviorLayout->itemAt(0)->geometry().bottom() <=
                            28 &&
                        cards.at(0)->geometry().top() - sections.at(0)->geometry().bottom() <= 20 &&
                        sections.at(1)->geometry().top() - cards.at(0)->geometry().bottom() <= 28 &&
                        cards.at(1)->geometry().top() - sections.at(1)->geometry().bottom() <= 20 &&
                        behaviorContent->height() - cards.at(1)->geometry().bottom() >= 60;
                }
            }

            // AI 浮层宽 / 高可调：滑杆改了立即落盘，卡片据此重排
            QSlider *wSlider = dlg.findChild<QSlider *>(QStringLiteral("settingsCardWidth"));
            QSlider *hSlider = dlg.findChild<QSlider *>(QStringLiteral("settingsCardHeight"));
            cardSizeUi = wSlider != nullptr && hSlider != nullptr;
            if (cardSizeUi)
            {
                const int oldW = aicard::preferredWidth();
                const int oldH = aicard::preferredHeightPct();
                wSlider->setValue(500);
                hSlider->setValue(74);
                cardSizeSaved =
                    aicard::preferredWidth() == 500 && aicard::preferredHeightPct() == 74;
                // 滑杆也放回去，后面的截图与真实默认值一致
                wSlider->setValue(oldW);
                hSlider->setValue(oldH);
            }

            // 滚轮防误触：下拉框 / 滑杆上的滚轮要滚页面，不能改值
            auto *themeCombo = dlg.findChild<QComboBox *>(QStringLiteral("settingsThemeCombo"));
            // 缩小窗口，让外观页真的出现滚动条（否则"滚轮滚页面"无从验证）
            dlg.showPage(SettingsDialog::PageAppearance);
            dlg.resize(820, 470);
            for (int i = 0; i < 6; ++i)
                app.processEvents();
            QScrollArea *pageScroll = nullptr;
            for (QScrollArea *sa :
                 dlg.findChildren<QScrollArea *>(QStringLiteral("settingsScroll")))
            {
                if (sa->isVisible())
                {
                    pageScroll = sa;
                    break;
                }
            }
            if (themeCombo && wSlider && pageScroll)
            {
                QScrollBar *vsb = pageScroll->verticalScrollBar();
                wheelScrollable = vsb->maximum() > 0;
                vsb->setValue(0);
                const int idx0 = themeCombo->currentIndex();
                const int w0 = wSlider->value();
                QWheelEvent wheelCombo(
                    QPointF(10, 10), QPointF(themeCombo->mapToGlobal(QPoint(10, 10))), QPoint(),
                    QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                QApplication::sendEvent(themeCombo, &wheelCombo);
                const bool comboKept = themeCombo->currentIndex() == idx0;
                QWheelEvent wheelSlider(
                    QPointF(10, 10), QPointF(wSlider->mapToGlobal(QPoint(10, 10))), QPoint(),
                    QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                QApplication::sendEvent(wSlider, &wheelSlider);
                const bool sliderKept = wSlider->value() == w0;
                for (int i = 0; i < 4; ++i)
                    app.processEvents();
                wheelSafe = comboKept && sliderKept && wheelScrollable && vsb->value() > 0;
                vsb->setValue(0);
            }
            dlg.resize(880, 640); // 还原，后面的截图用标准尺寸
            for (int i = 0; i < 6; ++i)
                app.processEvents();

            // AI 工作台现在是右侧 Dock 的第三个 Tab；浮层卡挂在画布上
            AiPanel *ai = w.findChild<AiPanel *>();
            auto *dockTabs = w.findChild<QTabWidget *>(QStringLiteral("dockTabs"));
            const bool aiOk = ai != nullptr && dockTabs != nullptr && dockTabs->indexOf(ai) >= 0 &&
                              w.findChild<AiResultCard *>() != nullptr;
            // 工具栏自定义：按分类分组的勾选框（带 tbId 属性）
            int tbBoxes = 0;
            for (QCheckBox *b : dlg.findChildren<QCheckBox *>())
            {
                if (!b->property("tbId").toString().isEmpty())
                    ++tbBoxes;
            }
            // 文件关联页：分组三态头 + 扩展名复选框（文本必须 ".xxx"）
            dlg.showPage(SettingsDialog::PageAssoc);
            for (int i = 0; i < 10; ++i)
                app.processEvents();
            int extCount = 0;
            int groupCount = 0;
            QStringList broken;
            for (QCheckBox *b : dlg.findChildren<QCheckBox *>())
            {
                if (!b->property("ext").toString().isEmpty())
                {
                    ++extCount;
                    if (b->text().size() <= 1)
                        broken << b->text();
                }
                else if (b->isTristate())
                {
                    ++groupCount;
                }
            }
            dlg.grab().save(QDir(outDir).filePath(QStringLiteral("assoc_page.png")));
            dlg.showPage(
                SettingsDialog::PageAppearance); // 外观与窗口页（含浮层尺寸与工具栏自定义）截图
            for (int i = 0; i < 10; ++i)
                app.processEvents();
            dlg.grab().save(QDir(outDir).filePath(QStringLiteral("ui_settings.png")));
            dlg.showPage(SettingsDialog::PageModel); // 大模型页（字体 / 分组与其他页一致）
            for (int i = 0; i < 10; ++i)
                app.processEvents();
            dlg.grab().save(QDir(outDir).filePath(QStringLiteral("ui_settings_model.png")));

            // 图片 URL 设置页（导航末位）：控件齐全、改动立即落盘
            {
                dlg.showPage(SettingsDialog::PageUrlShare);
                for (int i = 0; i < 10; ++i)
                    app.processEvents();
                auto *expiry = dlg.findChild<QComboBox *>(QStringLiteral("settingsUrlExpiry"));
                auto *maxSz = dlg.findChild<QComboBox *>(QStringLiteral("settingsUrlMaxSize"));
                auto *port = dlg.findChild<QSpinBox *>(QStringLiteral("settingsUrlPort"));
                auto *pub = dlg.findChild<QLineEdit *>(QStringLiteral("settingsUrlPublicBase"));
                auto *strip = dlg.findChild<QCheckBox *>(QStringLiteral("settingsUrlStripExif"));
                auto *remember = dlg.findChild<QCheckBox *>(QStringLiteral("settingsUrlRemember"));
                auto *regenKeep =
                    dlg.findChild<QRadioButton *>(QStringLiteral("settingsUrlRegenKeep"));
                auto *copyMd =
                    dlg.findChild<QRadioButton *>(QStringLiteral("settingsUrlCopyMarkdown"));
                auto *clearBtn = dlg.findChild<QPushButton *>(QStringLiteral("settingsUrlClear"));
                auto *statusLbl = dlg.findChild<QLabel *>(QStringLiteral("urlShareServerStatus"));
                urlPageUi = expiry && maxSz && port && pub && strip && remember && regenKeep &&
                            copyMd && clearBtn && statusLbl && expiry->count() == 3 &&
                            maxSz->count() == 4 && port->minimum() >= 1024 &&
                            port->maximum() <= 65535;
                if (urlPageUi)
                {
                    const urlshare::Settings before = urlshare::loadSettings();
                    QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
                    expiry->setCurrentIndex(qMax(0, expiry->findData(168)));
                    for (int i = 0; i < 4; ++i)
                        app.processEvents();
                    const bool expSaved =
                        st.value(QStringLiteral("urlshare/expiryHours")).toInt() == 168;
                    const bool stripBefore = strip->isChecked();
                    strip->setChecked(!stripBefore);
                    const bool stripSaved =
                        st.value(QStringLiteral("urlshare/stripExif")).toBool() ==
                        strip->isChecked();
                    pub->setText(QStringLiteral("http://192.168.1.50:49300/"));
                    emit pub->editingFinished();
                    const bool baseSaved =
                        st.value(QStringLiteral("urlshare/publicBase")).toString() ==
                        QStringLiteral("http://192.168.1.50:49300");
                    // 还原控件（信号会写回旧值），再按原始键值还原 QSettings（含未设置过的键）
                    {
                        const QSignalBlocker b1(expiry);
                        const QSignalBlocker b2(pub);
                        const QSignalBlocker b3(strip);
                        expiry->setCurrentIndex(qMax(0, expiry->findData(before.expiryHours)));
                        pub->setText(before.publicBase);
                        strip->setChecked(before.stripExif);
                    }
                    urlshare::saveSettings(before);
                    restoreUrlSettings();
                    urlshare::ShareService::instance().reloadConfig();
                    urlPageSaved = expSaved && stripSaved && baseSaved && before.expiryHours != 168;
                    for (int i = 0; i < 4; ++i)
                        app.processEvents();
                }
                dlg.grab().save(QDir(outDir).filePath(QStringLiteral("ui_settings_url.png")));
                for (QScrollArea *sa :
                     dlg.findChildren<QScrollArea *>(QStringLiteral("settingsScroll")))
                {
                    if (sa->isVisible())
                    {
                        sa->verticalScrollBar()->setValue(sa->verticalScrollBar()->maximum());
                        for (int i = 0; i < 6; ++i)
                            app.processEvents();
                        dlg.grab().save(
                            QDir(outDir).filePath(QStringLiteral("ui_settings_url_bottom.png")));
                        sa->verticalScrollBar()->setValue(0);
                        break;
                    }
                }
            }

            // 大模型页「网络与证书」：系统代理 / 自签证书两个开关 + TLS 自检文案，
            // 且勾选后点保存能落盘（否则用户改了等于没改）
            {
                QCheckBox *proxyBox = nullptr;
                QCheckBox *trustBox = nullptr;
                QLabel *tlsLbl = nullptr;
                for (QCheckBox *b : dlg.findChildren<QCheckBox *>())
                {
                    if (b->text().contains(QStringLiteral("遵循系统代理")))
                        proxyBox = b;
                    if (b->text().contains(QStringLiteral("信任自签名证书")))
                        trustBox = b;
                }
                for (QLabel *l : dlg.findChildren<QLabel *>())
                {
                    if (l->text().startsWith(QStringLiteral("HTTPS 可用")) ||
                        l->text().contains(QStringLiteral("缺少 OpenSSL")))
                        tlsLbl = l;
                }
                bool tlsTextOk = false;
                if (tlsLbl)
                {
                    // 文案必须与实际 TLS 后端状态一致：可用要报版本，不可用要指到 DLL
                    tlsTextOk = ai::tlsAvailable()
                                    ? tlsLbl->text().contains(QStringLiteral("OpenSSL"))
                                    : tlsLbl->text().contains(QStringLiteral("libssl-1_1-x64.dll"));
                }
                aiNetUi = proxyBox && trustBox && tlsTextOk;

                if (proxyBox && trustBox)
                {
                    const ai::Config before = ai::loadConfig();
                    proxyBox->setChecked(true);
                    trustBox->setChecked(true);
                    for (QPushButton *b : dlg.findChildren<QPushButton *>())
                    {
                        if (b->text() != QStringLiteral("保存"))
                            continue;
                        b->click();
                        const ai::Config after = ai::loadConfig();
                        aiNetSaved = after.systemProxy && after.trustAnyCert;
                        break;
                    }
                    ai::saveConfig(before); // 还原用户原有配置
                }
            }
            // 工具栏新增「二进制查看 / 局域网传图」，且设置页为它们生成了开关
            {
                QStringList tbTexts;
                if (QToolBar *bar = w.findChild<QToolBar *>())
                    for (QAction *a : bar->actions())
                        tbTexts << a->text();
                tbHasNew = tbTexts.contains(QStringLiteral("二进制查看…")) &&
                           tbTexts.contains(QStringLiteral("局域网传图…"));
                for (QCheckBox *b : dlg.findChildren<QCheckBox *>())
                {
                    const QString id = b->property("tbId").toString();
                    if (id == QStringLiteral("hex") || id == QStringLiteral("lan"))
                        tbConfigurable = true;
                }
                bool fileHasAssoc = false, helpHasMermaid = false;
                for (QAction *top : w.menuBar()->actions())
                {
                    if (!top->menu())
                        continue;
                    for (QAction *ia : top->menu()->actions())
                    {
                        if (top->text() == QStringLiteral("文件") &&
                            ia->text().contains(QStringLiteral("文件关联")))
                            fileHasAssoc = true;
                        if (top->text() == QStringLiteral("帮助") &&
                            ia->text().contains(QStringLiteral("Mermaid")))
                            helpHasMermaid = true;
                    }
                }
                menusClean = !fileHasAssoc && !helpHasMermaid;
            }

            // 「查看」里不该同时有「工具面板」和「AI 结果工作台」（同一个面板）
            for (QAction *a : w.menuBar()->actions())
            {
                if (a->text() != QStringLiteral("查看") || !a->menu())
                    continue;
                bool hasPanel = false, hasDup = false;
                for (QAction *ia : a->menu()->actions())
                {
                    if (ia->text() == QStringLiteral("工具面板"))
                        hasPanel = true;
                    if (ia->text() == QStringLiteral("AI 结果工作台"))
                        hasDup = true;
                }
                viewMenuOk = hasPanel && !hasDup;
            }

            // 顶部「设置」是菜单栏上的直接动作：单击一次就打开，不再先展开菜单
            for (QAction *a : w.menuBar()->actions())
            {
                // 文案就是「设置」，不带省略号（QMenuBar 上不要「设置…」）
                if (a->text() == QStringLiteral("设置") && a->menu() == nullptr)
                    settingsDirect = true;
            }

            // 字号设置（外观页）：六档 spinbox 可逐级调整，立即生效并落盘，恢复默认回到 16/14/13/12/11/13
            {
                const QStringList fontKeys = {
                    QStringLiteral("ui/fontPage"), QStringLiteral("ui/fontItem"),
                    QStringLiteral("ui/fontBody"), QStringLiteral("ui/fontSmall"),
                    QStringLiteral("ui/fontHint"), QStringLiteral("ui/fontMono"),
                };
                QHash<QString, QVariant> fontBackup;
                {
                    QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
                    for (const QString &k : fontKeys)
                        fontBackup.insert(k, st.value(k));
                }
                QSpinBox *pageS = dlg.findChild<QSpinBox *>(QStringLiteral("settingsFontPage"));
                QSpinBox *itemS = dlg.findChild<QSpinBox *>(QStringLiteral("settingsFontItem"));
                QSpinBox *bodyS = dlg.findChild<QSpinBox *>(QStringLiteral("settingsFontBody"));
                QSpinBox *smallS = dlg.findChild<QSpinBox *>(QStringLiteral("settingsFontSmall"));
                QSpinBox *hintS = dlg.findChild<QSpinBox *>(QStringLiteral("settingsFontHint"));
                QSpinBox *monoS = dlg.findChild<QSpinBox *>(QStringLiteral("settingsFontMono"));
                QPushButton *resetBtn =
                    dlg.findChild<QPushButton *>(QStringLiteral("settingsFontReset"));
                fontUi = pageS && itemS && bodyS && smallS && hintS && monoS && resetBtn;
                // 字号控件改为 spinbox：无 QSlider、各档 range 一致（消除「越大越短」错觉）
                if (fontUi)
                {
                    const QSpinBox *all[6] = {pageS, itemS, bodyS, smallS, hintS, monoS};
                    bool sameRange = true;
                    for (int i = 0; i < 6; ++i)
                        sameRange = sameRange && all[i]->minimum() == 9 && all[i]->maximum() == 32;
                    fontSpinbox =
                        sameRange && !dlg.findChild<QSlider *>(QStringLiteral("settingsFontPage"));
                }
                if (fontUi)
                {
                    const theme::FontSizes cur = theme::fontSizes();
                    const bool initOk = pageS->value() == cur.page && itemS->value() == cur.item &&
                                        bodyS->value() == cur.body &&
                                        smallS->value() == cur.small &&
                                        hintS->value() == cur.hint && monoS->value() == cur.mono;
                    dlg.showPage(SettingsDialog::PageAppearance);
                    for (int i = 0; i < 8; ++i)
                        app.processEvents();
                    pageS->setValue(20);
                    bodyS->setValue(15);
                    for (int i = 0; i < 8; ++i)
                        app.processEvents();
                    const theme::FontSizes now = theme::fontSizes();
                    QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
                    fontSaved = initOk && now.page == 20 && now.body == 15 &&
                                st.value(QStringLiteral("ui/fontPage")).toInt() == 20 &&
                                st.value(QStringLiteral("ui/fontBody")).toInt() == 15;
                    int titlePx = -1;
                    for (QLabel *l :
                         dlg.findChildren<QLabel *>(QStringLiteral("settingsPageTitle")))
                    {
                        if (l->isVisible())
                            titlePx = QFontInfo(l->font()).pixelSize();
                    }
                    fontApplied =
                        titlePx == 20 && qAbs(QApplication::font().pointSizeF() - 11.25) < 0.01;
                    resetBtn->click();
                    for (int i = 0; i < 8; ++i)
                        app.processEvents();
                    const theme::FontSizes back = theme::fontSizes();
                    fontReset = back.page == 16 && back.item == 14 && back.body == 13 &&
                                back.small == 12 && back.hint == 11 && back.mono == 13 &&
                                pageS->value() == 16 && bodyS->value() == 13;
                }
                // 还原用例前用户的字号设置，并把样式与基准字体重新套用回去
                {
                    QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
                    for (const QString &k : fontKeys)
                    {
                        const QVariant v = fontBackup.value(k);
                        if (v.isValid())
                            st.setValue(k, v);
                        else
                            st.remove(k);
                    }
                    st.sync();
                }
                theme::apply(app, theme::currentId());
                for (int i = 0; i < 6; ++i)
                    app.processEvents();
            }

            ok = pages != nullptr && nav.size() == 5 && pages->count() == 5 && navOrder &&
                 navCompact && defaultValuePage && behaviorUi && behaviorSaved && behaviorCompact &&
                 urlPageUi && urlPageSaved && cardSizeUi && cardSizeSaved && settingsDirect &&
                 viewMenuOk && wheelSafe && tbHasNew && tbConfigurable && menusClean && aiNetUi &&
                 aiNetSaved && fontUi && fontSpinbox && fontSaved && fontApplied && fontReset &&
                 aiOk && tbBoxes >= 4 && extCount >= 30 && groupCount >= 6 && broken.isEmpty();
            dbgNav = nav.size();
            dbgPages = pages ? pages->count() : -1;
            dbgTb = tbBoxes;
            dbgExt = extCount;
            dbgGrp = groupCount;
            dbgAiTab = (dockTabs && ai) ? dockTabs->indexOf(ai) : -1;
        }
        out << (ok ? "settings dialog ok pages=5" : "SETTINGS FAILED") << " nav=" << dbgNav
            << " pages=" << dbgPages << " order=" << navOrder << " compact=" << navCompact
            << " defaultPage=" << defaultValuePage << " behavior=" << behaviorUi << "/"
            << behaviorSaved << "/" << behaviorCompact << " urlPage=" << urlPageUi
            << " urlSaved=" << urlPageSaved << " cardSize=" << cardSizeUi
            << " saved=" << cardSizeSaved << " settingsDirect=" << settingsDirect
            << " viewMenu=" << viewMenuOk << " wheelSafe=" << wheelSafe
            << " scrollable=" << wheelScrollable << " tbNew=" << tbHasNew
            << " tbCfg=" << tbConfigurable << " menusClean=" << menusClean << " aiNet=" << aiNetUi
            << " aiNetSaved=" << aiNetSaved << " fontUi=" << fontUi << " fontSpin=" << fontSpinbox
            << " fontSaved=" << fontSaved << " fontApplied=" << fontApplied
            << " fontReset=" << fontReset << " tbBoxes=" << dbgTb << " exts=" << dbgExt
            << " groups=" << dbgGrp << " aiPanel=" << (w.findChild<AiPanel *>() != nullptr)
            << " aiTab=" << dbgAiTab << "\n";
        out.flush();
        {
            QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
            auto restore = [&](const QString &key, const QVariant &v)
            {
                if (v.isValid())
                    st.setValue(key, v);
                else
                    st.remove(key);
            };
            restore(QStringLiteral("behavior/autoStart"), autoStartBackup);
            restore(QStringLiteral("ui/closeToTray"), closeToTrayBackup);
        }
    }

    // 信息页「属性 / EXIF」页签字号与顶部导航「信息」同级（13/600，不再更大）；
    // AI 面板空闲且无结果时不显示引导文案（状态行收起，不留两行空白）
    {
        bool tabFontOk = false, aiHintGoneOk = false;
        auto *dockTabs = w.findChild<QTabWidget *>(QStringLiteral("dockTabs"));
        if (dockTabs)
        {
            dockTabs->setCurrentIndex(0); // 信息页
            for (int i = 0; i < 6; ++i)
                app.processEvents();
            // 页签字号在 QSS 的 QTabBar::tab 规则里显式声明（Qt5 拿不到 tab 渲染
            // 字体，用规则文本回归检查），与顶部导航同档：13px / 600
            const style::Tokens &tk = theme::tokens();
            const QString qss = style::stylesheet(tk);
            const int p = qss.indexOf(QStringLiteral("QTabBar::tab"));
            const QString rule =
                p >= 0 ? qss.mid(p, qss.indexOf(QLatin1Char('}'), p) - p) : QString();
            tabFontOk = rule.contains(QStringLiteral("font-size: %1px").arg(tk.fontBody)) &&
                        rule.contains(QStringLiteral("font-weight: 600"));
            w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_info_panel.png")));
        }
        if (AiPanel *ai = w.findChild<AiPanel *>())
        {
            QLabel *status = nullptr;
            for (QLabel *l : ai->findChildren<QLabel *>())
            {
                if (l->property("aiState").isValid())
                {
                    status = l;
                    break;
                }
            }
            aiHintGoneOk = status && !status->isVisible() &&
                           !status->text().contains(QStringLiteral("把图显示在画布上"));
        }
        out << (tabFontOk && aiHintGoneOk ? "panel typography ok" : "PANEL TYPOGRAPHY FAILED")
            << " tabs=" << tabFontOk << " aiHint=" << aiHintGoneOk << "\n";
        out.flush();
    }

#ifdef Q_OS_WIN
    // 窗口四边 / 四角：WM_NCHITTEST 命中正确，且 WM_SETCURSOR 给出对应拉伸光标
    // （回归：Qt 内部消费 WM_SETCURSOR 并用画布 OpenHand 覆盖，左右上下都不变光标）
    {
        bool cursorOk = true, hitOk = true;
        HWND hwnd = reinterpret_cast<HWND>(w.winId());
        if (!hwnd)
        {
            cursorOk = hitOk = false;
        }
        else
        {
            struct HitCursor
            {
                int hit;
                LPCSTR idc;
            } cases[] = {
                {HTLEFT, IDC_SIZEWE},       {HTRIGHT, IDC_SIZEWE},
                {HTTOP, IDC_SIZENS},        {HTBOTTOM, IDC_SIZENS},
                {HTTOPLEFT, IDC_SIZENWSE},  {HTBOTTOMRIGHT, IDC_SIZENWSE},
                {HTTOPRIGHT, IDC_SIZENESW}, {HTBOTTOMLEFT, IDC_SIZENESW},
            };
            for (const auto &c : cases)
            {
                SendMessage(hwnd, WM_SETCURSOR, reinterpret_cast<WPARAM>(hwnd),
                            MAKELPARAM(c.hit, 0));
                if (GetCursor() != LoadCursor(nullptr, c.idc))
                    cursorOk = false;
            }
            const QRect g = w.frameGeometry();
            const int mx = (g.left() + g.right()) / 2, my = (g.top() + g.bottom()) / 2;
            struct HitPoint
            {
                int x, y, expect;
            } pts[] = {
                {g.left() + 3, my, HTLEFT},
                {g.right() - 4, my, HTRIGHT},
                {mx, g.top() + 3, HTTOP},
                {mx, g.bottom() - 4, HTBOTTOM},
                {g.left() + 3, g.top() + 3, HTTOPLEFT},
                {g.right() - 4, g.top() + 3, HTTOPRIGHT},
                {g.left() + 3, g.bottom() - 4, HTBOTTOMLEFT},
                {g.right() - 4, g.bottom() - 4, HTBOTTOMRIGHT},
            };
            for (const auto &p : pts)
            {
                if (SendMessage(hwnd, WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y)) != p.expect)
                    hitOk = false;
            }
        }
        out << (cursorOk && hitOk ? "window resize cursor ok" : "WINDOW RESIZE CURSOR FAILED")
            << " cursor=" << cursorOk << " hit=" << hitOk << "\n";
        out.flush();
    }
#endif

    // 图片 URL：首次公开提示 + 确认后的即时反馈
    // （回归：确认后曾因确认条被清掉又重新弹出，表现成「点了确认没反应」）
    {
        w.show();
        w.raise();
        for (int i = 0; i < 8; ++i)
            app.processEvents();
        w.openPath(image);
        {
            QElapsedTimer lt;
            lt.start();
            while (w.isLoading() && lt.elapsed() < 10000)
            {
                app.processEvents();
                QThread::msleep(5);
            }
        }
        QAction *urlAct = nullptr;
        for (QAction *a : w.findChildren<QAction *>())
        {
            if (a->text() == QStringLiteral("图片 URL…"))
            {
                urlAct = a;
                break;
            }
        }
        if (urlAct)
            urlAct->trigger();
        for (int i = 0; i < 10; ++i)
            app.processEvents();

        auto *urlPanel = w.findChild<UrlPanel *>();
        auto &svc = urlshare::ShareService::instance();
        const QString canon = QFileInfo(image).canonicalFilePath();
        const QString key = QStringLiteral("local:") +
                            (canon.isEmpty() ? QFileInfo(image).absoluteFilePath() : canon);

        const auto waitUntil = [&](auto pred, int ms = 5000)
        {
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < ms)
            {
                if (pred())
                    return true;
                app.processEvents();
                QThread::msleep(10);
            }
            return pred();
        };
        const auto findRowPrimary = [&](const QString &text) -> QPushButton *
        {
            if (!urlPanel)
                return nullptr;
            for (QFrame *f : urlPanel->findChildren<QFrame *>(QStringLiteral("urlRow")))
            {
                if (!f->isVisible())
                    continue;
                auto *b = f->findChild<QPushButton *>(QStringLiteral("urlRowPrimary"));
                if (b && b->isVisible() && (text.isEmpty() || b->text() == text))
                    return b;
            }
            return nullptr;
        };
        const auto findConfirm = [&](QString *text, QPushButton **btnA, QCheckBox **check) -> bool
        {
            if (!urlPanel)
                return false;
            for (QFrame *r : urlPanel->findChildren<QFrame *>(QStringLiteral("urlRow")))
            {
                if (!r->isVisible())
                    continue;
                auto *cf = r->findChild<QFrame *>(QStringLiteral("urlConfirm"));
                auto *ca = r->findChild<QPushButton *>(QStringLiteral("urlConfirmA"));
                if (cf && cf->isVisible() && ca && ca->isVisible())
                {
                    auto *ct = r->findChild<QLabel *>(QStringLiteral("urlConfirmText"));
                    if (text)
                        *text = ct ? ct->text() : QString();
                    if (btnA)
                        *btnA = ca;
                    if (check)
                        *check = r->findChild<QCheckBox *>(QStringLiteral("urlConfirmNoRemind"));
                    return true;
                }
            }
            return false;
        };
        const auto rowStatusText = [&]() -> QString
        {
            if (!urlPanel)
                return QString();
            for (QFrame *f : urlPanel->findChildren<QFrame *>(QStringLiteral("urlRow")))
            {
                if (!f->isVisible())
                    continue;
                auto *c = f->findChild<QLabel *>(QStringLiteral("urlRowLine"));
                if (c && c->isVisible())
                    return c->text();
            }
            return QString();
        };

        // 清掉这张图已有记录，确保从「未生成」开始
        svc.dropRecordsForSource(key, true);
        {
            QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
            st.setValue(QStringLiteral("urlshare/firstConfirmDone"), false);
            st.setValue(QStringLiteral("urlshare/stripExif"), true);
            st.setValue(QStringLiteral("urlshare/keepOld"), false);
            st.setValue(QStringLiteral("urlshare/markdownCopy"), false);
            st.setValue(QStringLiteral("urlshare/expiryHours"), 24);
            st.setValue(QStringLiteral("urlshare/maxSizeMb"), 20);
            st.sync();
        }
        svc.reloadConfig();
        if (urlPanel)
            urlPanel->refreshFromSettings();
        for (int i = 0; i < 6; ++i)
            app.processEvents();

        bool confirmShown = false, feedbackOk = false, stillAsksOk = false;
        bool chainOk = false, noRemindSaved = false, noRemindOk = false;
        QString firstLinkId;

        // 1) 首次确认：点确认后必须立即消失并进入「生成中」，随后生成成功
        QPushButton *genBtn = findRowPrimary(QStringLiteral("生成链接"));
        if (genBtn)
        {
            genBtn->click();
            for (int i = 0; i < 6; ++i)
                app.processEvents();
            QString ctext;
            QPushButton *ca = nullptr;
            confirmShown =
                findConfirm(&ctext, &ca, nullptr) && ctext.contains(QStringLiteral("无需登录"));
            bool busySeen = false, done = false;
            if (ca)
            {
                ca->click();
                const bool hidden = waitUntil(
                    [&]()
                    {
                        QString t;
                        return !findConfirm(&t, nullptr, nullptr);
                    },
                    600);
                const bool started = waitUntil(
                    [&]()
                    {
                        const QString stt = rowStatusText();
                        if (stt.contains(QStringLiteral("正在生成")) ||
                            stt.contains(QStringLiteral("正在移除")))
                            busySeen = true;
                        const auto rs = svc.recordsForSource(key);
                        if (!rs.isEmpty() &&
                            urlshare::ShareService::isActive(rs.first(), svc.nowMs()))
                        {
                            firstLinkId = rs.first()->id;
                            done = true;
                            return true;
                        }
                        return false;
                    },
                    5000);
                for (int i = 0; i < 6; ++i)
                    app.processEvents();
                QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
                const bool settingUntouched =
                    !st.value(QStringLiteral("urlshare/firstConfirmDone"), false).toBool();
                feedbackOk = hidden && started && done && busySeen &&
                             rowStatusText().contains(QStringLiteral("有效")) && settingUntouched;
            }
        }

        // 2) 未勾「不再提示」：下次仍先弹首次公开提示；勾选后继续走「重新生成」确认
        if (feedbackOk)
        {
            QPushButton *regen =
                urlPanel ? urlPanel->findChild<QPushButton *>(QStringLiteral("urlDetailRegen"))
                         : nullptr;
            if (regen && regen->isVisible())
            {
                const QString oldId = firstLinkId;
                regen->click();
                for (int i = 0; i < 6; ++i)
                    app.processEvents();
                QString ctext;
                QPushButton *ca = nullptr;
                QCheckBox *check = nullptr;
                stillAsksOk = findConfirm(&ctext, &ca, &check) && check &&
                              ctext.contains(QStringLiteral("无需登录")) && !check->isChecked();
                if (ca && check)
                {
                    check->setChecked(true);
                    ca->click();
                    for (int i = 0; i < 6; ++i)
                        app.processEvents();
                    QString t2;
                    QPushButton *ca2 = nullptr;
                    const bool regenConfirm =
                        findConfirm(&t2, &ca2, nullptr) && t2.contains(QStringLiteral("立即失效"));
                    {
                        QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
                        noRemindSaved =
                            st.value(QStringLiteral("urlshare/firstConfirmDone")).toBool();
                    }
                    chainOk = regenConfirm;
                    if (ca2)
                    {
                        const QSet<QString> before = [&]()
                        {
                            QSet<QString> ids;
                            for (const urlshare::ShareRecord *r : svc.recordsForSource(key))
                                ids.insert(r->id);
                            return ids;
                        }();
                        ca2->click();
                        const bool done = waitUntil(
                            [&]()
                            {
                                const auto rs = svc.recordsForSource(key);
                                return !rs.isEmpty() && !before.contains(rs.first()->id) &&
                                       urlshare::ShareService::isActive(rs.first(), svc.nowMs());
                            });
                        for (int i = 0; i < 6; ++i)
                            app.processEvents();
                        const auto rs = svc.recordsForSource(key);
                        noRemindOk = done && !rs.isEmpty() && rs.first()->id != oldId &&
                                     urlshare::ShareService::isActive(rs.first(), svc.nowMs()) &&
                                     rowStatusText().contains(QStringLiteral("有效"));
                    }
                }
            }
        }

        // 清理：删掉本用例生成的记录并还原设置
        svc.dropRecordsForSource(key, true);
        restoreUrlSettings();
        svc.reloadConfig();
        if (urlPanel)
            urlPanel->refreshFromSettings();
        for (int i = 0; i < 6; ++i)
            app.processEvents();

        const bool ok =
            confirmShown && feedbackOk && stillAsksOk && chainOk && noRemindSaved && noRemindOk;
        out << (ok ? "url first confirm ok" : "URL CONFIRM FAILED") << " shown=" << confirmShown
            << " feedback=" << feedbackOk << " asksAgain=" << stillAsksOk << " chain=" << chainOk
            << " noRemindSaved=" << noRemindSaved << " second=" << noRemindOk << "\n";
        out.flush();
    }

    // 图片 URL 面板：入口 / 校验 / 空状态 / 生成 / 复制 / 重新生成 / 撤销 / 访客页 / 从链接加载
    {
        w.show();
        w.raise();
        for (int i = 0; i < 8; ++i)
            app.processEvents();
        // 前面的用例可能把当前图切成了粘贴的代码图：先重新打开测试位图，
        // 让「当前图片」是一张可分享的普通图片
        w.openPath(image);
        {
            QElapsedTimer lt;
            lt.start();
            while (w.isLoading() && lt.elapsed() < 10000)
            {
                app.processEvents();
                QThread::msleep(5);
            }
            for (int i = 0; i < 10; ++i)
                app.processEvents();
        }

        auto *urlPanel = w.findChild<UrlPanel *>();
        auto *dockTabs = w.findChild<QTabWidget *>(QStringLiteral("dockTabs"));
        auto *canvas = w.findChild<Canvas *>();
        auto *dock = w.findChild<QDockWidget *>();
        auto &svc = urlshare::ShareService::instance();

        // 固定本用例所需的设置（结束后统一还原）
        {
            QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
            st.setValue(QStringLiteral("urlshare/firstConfirmDone"), true);
            st.setValue(QStringLiteral("urlshare/stripExif"), true);
            st.setValue(QStringLiteral("urlshare/markdownCopy"), false);
            st.setValue(QStringLiteral("urlshare/keepOld"), false);
            st.setValue(QStringLiteral("urlshare/remember"), true);
            st.setValue(QStringLiteral("urlshare/expiryHours"), 24);
            st.setValue(QStringLiteral("urlshare/maxSizeMb"), 20);
            st.sync();
        }
        svc.reloadConfig();
        if (urlPanel)
            urlPanel->refreshFromSettings();

        const auto waitUntil = [&](auto pred, int ms = 5000)
        {
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < ms)
            {
                if (pred())
                    return true;
                app.processEvents();
                QThread::msleep(10);
            }
            return pred();
        };

        // 1) 入口：工具菜单「图片 URL…」+ Ctrl+Shift+U，右侧面板第 4 个页签
        QAction *urlAct = nullptr;
        for (QAction *a : w.findChildren<QAction *>())
        {
            if (a->text() == QStringLiteral("图片 URL…"))
            {
                urlAct = a;
                break;
            }
        }
        bool inTools = false;
        for (QAction *top : w.menuBar()->actions())
        {
            if (top->text() != QStringLiteral("工具") || !top->menu())
                continue;
            for (QAction *ia : top->menu()->actions())
                if (ia == urlAct)
                    inTools = true;
        }
        QLineEdit *input =
            urlPanel ? urlPanel->findChild<QLineEdit *>(QStringLiteral("urlInput")) : nullptr;
        QPushButton *loadBtn =
            urlPanel ? urlPanel->findChild<QPushButton *>(QStringLiteral("urlLoadBtn")) : nullptr;
        QLabel *hint =
            urlPanel ? urlPanel->findChild<QLabel *>(QStringLiteral("urlInputHint")) : nullptr;
        bool entryOk = false, activateReuseOk = false, navOk = false, navSwitchOk = false;
        bool navAlignOk = false;
        if (urlAct && urlPanel && dockTabs && input && loadBtn && hint && dock)
        {
            const int tabIdx = dockTabs->indexOf(urlPanel);
            const bool tabOk =
                tabIdx >= 0 && dockTabs->tabText(tabIdx) == QStringLiteral("图片 URL");
            dockTabs->setCurrentIndex(0);
            urlAct->trigger();
            for (int i = 0; i < 8; ++i)
                app.processEvents();
            entryOk = inTools && tabOk && dock->isVisible() && urlPanel->isVisible() &&
                      dockTabs->currentWidget() == urlPanel &&
                      urlAct->shortcut() == QKeySequence(QStringLiteral("Ctrl+Shift+U")) &&
                      (urlPanel->focusWidget() == input || input->hasFocus());

            // 顶部合并导航：四页签 + 关闭同处一行，没有单独的「信息」标题栏，页签条已隐藏
            QWidget *dockNav = w.findChild<QWidget *>(QStringLiteral("dockNav"));
            QList<QToolButton *> navBtns;
            if (dockNav)
                navBtns = dockNav->findChildren<QToolButton *>(QStringLiteral("dockNavBtn"));
            QStringList navTexts;
            for (QToolButton *b : navBtns)
                navTexts << b->text();
            navOk = dockNav && navBtns.size() == 4 &&
                    navTexts == QStringList({QStringLiteral("信息"), QStringLiteral("直方图"),
                                             QStringLiteral("AI"), QStringLiteral("图片 URL")}) &&
                    !dockTabs->tabBar()->isVisible() &&
                    dock->windowTitle() == QStringLiteral("工具面板") &&
                    w.findChild<QLabel *>(QStringLiteral("dockTitleText")) == nullptr;
            // 点导航切页：直方图（索引 1）→ 图片 URL（索引 3），选中态跟着走
            for (QToolButton *b : navBtns)
                if (b->text() == QStringLiteral("直方图"))
                    b->click();
            for (int i = 0; i < 4; ++i)
                app.processEvents();
            const bool histSwitch = dockTabs->currentIndex() == 1;
            for (QToolButton *b : navBtns)
                if (b->text() == QStringLiteral("图片 URL"))
                    b->click();
            for (int i = 0; i < 4; ++i)
                app.processEvents();
            bool urlBtnChecked = false;
            for (QToolButton *b : navBtns)
                if (b->text() == QStringLiteral("图片 URL"))
                    urlBtnChecked = b->isChecked();
            navSwitchOk = histSwitch && dockTabs->currentWidget() == urlPanel && urlBtnChecked;

            // 横向拉宽面板：四个导航按钮保持紧凑靠左（不被拉伸），关闭按钮固定右端
            if (dockNav && navBtns.size() == 4)
            {
                w.resizeDocks({dock}, {560}, Qt::Horizontal);
                for (int i = 0; i < 6; ++i)
                    app.processEvents();
                bool compact = true;
                int urlRight = 0;
                for (QToolButton *b : navBtns)
                {
                    if (b->width() > b->sizeHint().width() + 1)
                        compact = false;
                    if (b->text() == QStringLiteral("图片 URL"))
                        urlRight = b->mapTo(dockNav, QPoint(b->width(), 0)).x();
                }
                const int firstLeft = navBtns.first()->mapTo(dockNav, QPoint(0, 0)).x();
                auto *closeBtn = dockNav->findChild<QToolButton *>(QStringLiteral("dockBtn"));
                const int closeLeft = closeBtn ? closeBtn->mapTo(dockNav, QPoint(0, 0)).x() : 9999;
                navAlignOk = compact && firstLeft <= 8 && urlRight < dockNav->width() / 2 &&
                             closeLeft > dockNav->width() - 48;
                w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_dock_wide.png")));
                w.resizeDocks({dock}, {340}, Qt::Horizontal);
                for (int i = 0; i < 4; ++i)
                    app.processEvents();
            }

            // 第二次触发不关闭面板，只重新聚焦并把旧内容全选
            input->setText(QStringLiteral("https://example.com/keep.png"));
            app.processEvents();
            urlAct->trigger();
            for (int i = 0; i < 6; ++i)
                app.processEvents();
            activateReuseOk =
                dockTabs->currentWidget() == urlPanel && input->hasSelectedText() &&
                input->selectedText() == QStringLiteral("https://example.com/keep.png");
            input->clear();
            app.processEvents();
        }

        // 2) 空状态（单独构造一个没有当前图的面板）
        bool emptyOk = false;
        {
            UrlPanel lone;
            lone.resize(340, 560);
            lone.show();
            for (int i = 0; i < 8; ++i)
                app.processEvents();
            auto *empty = lone.findChild<QFrame *>(QStringLiteral("urlEmpty"));
            auto *scroll = lone.findChild<QScrollArea *>(QStringLiteral("urlScroll"));
            emptyOk = empty && empty->isVisible() && scroll && !scroll->isVisible();
            lone.grab().save(QDir(outDir).filePath(QStringLiteral("ui_url_empty.png")));
        }

        // 3) 输入校验：非 http(s) 禁用加载；Markdown 语法自动提取
        bool validateOk = false;
        if (input && loadBtn && hint)
        {
            input->setText(QStringLiteral("ftp://example.com/a.png"));
            app.processEvents();
            const bool ftpBlocked = !loadBtn->isEnabled() && hint->isVisible() &&
                                    hint->text().contains(QStringLiteral("仅支持 http / https"));
            input->setText(QStringLiteral("![x](https://example.com/pic.png)"));
            app.processEvents();
            const bool mdExtracted =
                loadBtn->isEnabled() &&
                input->text() == QStringLiteral("https://example.com/pic.png") &&
                hint->text().contains(QStringLiteral("提取"));
            input->setText(QStringLiteral("https://"));
            app.processEvents();
            const bool badBlocked = !loadBtn->isEnabled();
            input->clear();
            app.processEvents();
            validateOk = ftpBlocked && mdExtracted && badBlocked && !hint->isVisible();
        }

        // 4) 生成链接 → 复制（纯链接 / Markdown）→ 重新生成 → 撤销 → 再生成
        const QString canon = QFileInfo(image).canonicalFilePath();
        const QString key = QStringLiteral("local:") +
                            (canon.isEmpty() ? QFileInfo(image).absoluteFilePath() : canon);
        const bool rowOk = urlPanel && urlPanel->rowKeys().contains(key);

        const auto findRowPrimary = [&](const QString &text, QFrame **outRow) -> QPushButton *
        {
            if (!urlPanel)
                return nullptr;
            for (QFrame *f : urlPanel->findChildren<QFrame *>(QStringLiteral("urlRow")))
            {
                if (!f->isVisible())
                    continue;
                auto *b = f->findChild<QPushButton *>(QStringLiteral("urlRowPrimary"));
                if (b && b->isVisible() && (text.isEmpty() || b->text() == text))
                {
                    if (outRow)
                        *outRow = f;
                    return b;
                }
            }
            return nullptr;
        };
        const auto findConfirm = [&](QString *text, QPushButton **btnA) -> bool
        {
            if (!urlPanel)
                return false;
            for (QFrame *r : urlPanel->findChildren<QFrame *>(QStringLiteral("urlRow")))
            {
                if (!r->isVisible())
                    continue;
                auto *cf = r->findChild<QFrame *>(QStringLiteral("urlConfirm"));
                auto *ca = r->findChild<QPushButton *>(QStringLiteral("urlConfirmA"));
                if (cf && cf->isVisible() && ca && ca->isVisible())
                {
                    auto *ct = r->findChild<QLabel *>(QStringLiteral("urlConfirmText"));
                    if (text)
                        *text = ct ? ct->text() : QString();
                    if (btnA)
                        *btnA = ca;
                    return true;
                }
            }
            return false;
        };
        const auto rowStatusText = [&]() -> QString
        {
            if (!urlPanel)
                return QString();
            for (QFrame *f : urlPanel->findChildren<QFrame *>(QStringLiteral("urlRow")))
            {
                if (!f->isVisible())
                    continue;
                auto *c = f->findChild<QLabel *>(QStringLiteral("urlRowLine"));
                if (c && c->isVisible())
                    return c->text();
            }
            return QString();
        };

        bool genBusySeen = false, genOk = false, copyOk = false, copyMdOk = false;
        QString linkUrl, linkId;
        if (rowOk)
        {
            QFrame *f = nullptr;
            QPushButton *b = findRowPrimary(QStringLiteral("生成链接"), &f);
            if (b)
            {
                b->click();
                QElapsedTimer gt;
                gt.start();
                while (gt.elapsed() < 4000)
                {
                    app.processEvents();
                    QThread::msleep(5);
                    const QString stt = rowStatusText();
                    if (stt.contains(QStringLiteral("正在生成")) ||
                        stt.contains(QStringLiteral("正在移除")))
                        genBusySeen = true;
                    if (!svc.recordsForSource(key).isEmpty())
                        break;
                }
                for (int i = 0; i < 6; ++i)
                    app.processEvents();
                const auto recs = svc.recordsForSource(key);
                genOk = recs.size() == 1 &&
                        urlshare::ShareService::isActive(recs.first(), svc.nowMs()) &&
                        genBusySeen && svc.serverRunning() &&
                        recs.first()->url.startsWith(QStringLiteral("http://"));
                if (!recs.isEmpty())
                {
                    linkUrl = recs.first()->url;
                    linkId = recs.first()->id;
                }
            }
        }
        if (genOk)
        {
            QFrame *f = nullptr;
            QPushButton *b = findRowPrimary(QString(), &f);
            const bool statusValid = rowStatusText().contains(QStringLiteral("有效 · 剩"));
            if (b)
            {
                b->click();
                app.processEvents();
                const QString expectedCopy = urlshare::loadSettings().linkStyle == urlshare::LinkRaw
                                                 ? linkUrl + QStringLiteral("/raw")
                                                 : linkUrl;
                copyOk = QApplication::clipboard()->text() == expectedCopy && statusValid;
                // Markdown 复制格式（改设置后立即生效）
                {
                    QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
                    st.setValue(QStringLiteral("urlshare/markdownCopy"), true);
                    st.sync();
                }
                urlPanel->refreshFromSettings();
                b = findRowPrimary(QString(), &f);
                if (b)
                    b->click();
                app.processEvents();
                const QString md = QApplication::clipboard()->text();
                copyMdOk = md.startsWith(QStringLiteral("![")) && md.contains(expectedCopy) &&
                           md.endsWith(QStringLiteral("](%1)").arg(expectedCopy));
                {
                    QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
                    st.setValue(QStringLiteral("urlshare/markdownCopy"), false);
                    st.sync();
                }
                urlPanel->refreshFromSettings();
            }
        }

        // 5) 访客页 / 原始图 / 不存在 / 过期（服务端语义）
        const auto httpGet = [&](const QString &path, const QByteArray &accept, QByteArray *head,
                                 QByteArray *body) -> bool
        {
            *head = *body = QByteArray();
            QTcpSocket s;
            s.connectToHost(QHostAddress::LocalHost, quint16(svc.serverPort()));
            if (!s.waitForConnected(1500))
                return false;
            s.write("GET " + path.toUtf8() + " HTTP/1.1\r\nHost: 127.0.0.1\r\nAccept: " + accept +
                    "\r\nConnection: close\r\n\r\n");
            s.flush();
            QByteArray all;
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < 3000)
            {
                app.processEvents();
                if (s.state() == QAbstractSocket::UnconnectedState)
                {
                    all += s.readAll();
                    break;
                }
                if (s.waitForReadyRead(30))
                    all += s.readAll();
            }
            all += s.readAll();
            const int sep = all.indexOf("\r\n\r\n");
            if (sep < 0)
                return false;
            *head = all.left(sep);
            *body = all.mid(sep + 4);
            return true;
        };
        const auto statusOf = [](const QByteArray &head) { return head.mid(9, 3).toInt(); };

        bool viewerOk = false, rawOk = false, unknownOk = false, expiredOk = false;
        if (genOk)
        {
            QByteArray h, b;
            if (httpGet(QStringLiteral("/s/") + linkId, "text/html", &h, &b))
            {
                viewerOk = statusOf(h) == 200 &&
                           b.contains("<img src=\"/s/" + linkId.toLatin1() + "/raw\"") &&
                           b.contains("ImgLooking");
            }
            QByteArray h2, b2;
            if (httpGet(QStringLiteral("/s/") + linkId + QStringLiteral("/raw"), "image/*", &h2,
                        &b2))
            {
                rawOk = statusOf(h2) == 200 &&
                        urlshare::sniffMime(b2).startsWith(QStringLiteral("image/"));
            }
            QByteArray h3, b3;
            if (httpGet(QStringLiteral("/s/0123456789abcdef0123456789abcdef"), "text/html", &h3,
                        &b3))
            {
                unknownOk = statusOf(h3) == 404 && b3.contains("链接不存在");
            }
        }
        {
            QFile f(image);
            if (f.open(QIODevice::ReadOnly))
            {
                const QByteArray bytes = f.readAll();
                QString err;
                const qint64 past = svc.nowMs() - 5000;
                urlshare::ShareRecord *exp = svc.createLink(
                    bytes, QStringLiteral("local:__expired_test__"), QStringLiteral("expired.png"),
                    QImage(), 10, 10, QString(), QString(), &err, past);
                if (exp)
                {
                    QByteArray h, b;
                    if (httpGet(QStringLiteral("/s/") + exp->id, "text/html", &h, &b))
                        expiredOk = statusOf(h) == 410 && b.contains("链接已过期");
                    svc.dropRecordsForSource(QStringLiteral("local:__expired_test__"), false);
                }
            }
        }

        // 6) 重复生成（确认文案随 keepOld 变）→ 旧链接立即失效 → 撤销
        QPushButton *detailRegen =
            urlPanel ? urlPanel->findChild<QPushButton *>(QStringLiteral("urlDetailRegen"))
                     : nullptr;
        QPushButton *detailRevoke =
            urlPanel ? urlPanel->findChild<QPushButton *>(QStringLiteral("urlDetailRevoke"))
                     : nullptr;
        bool regenConfirmOk = false, regenOk = false, revokedByRegenOk = false;
        QString link2Url;
        if (genOk && detailRegen && detailRegen->isVisible())
        {
            detailRegen->click();
            for (int i = 0; i < 6; ++i)
                app.processEvents();
            QString ctext;
            QPushButton *ca = nullptr;
            const bool confirmShown = findConfirm(&ctext, &ca);
            regenConfirmOk = confirmShown && ctext.contains(QStringLiteral("立即失效"));
            if (ca)
            {
                ca->click();
                waitUntil(
                    [&]()
                    {
                        const auto rs = svc.recordsForSource(key);
                        return rs.size() >= 2 && rs.first()->id != linkId &&
                               urlshare::ShareService::isActive(rs.first(), svc.nowMs());
                    });
                for (int i = 0; i < 6; ++i)
                    app.processEvents();
                const auto rs = svc.recordsForSource(key);
                if (rs.size() >= 2)
                {
                    link2Url = rs.first()->url;
                    const urlshare::ShareRecord *oldRec = svc.record(linkId);
                    regenOk = regenConfirmOk && link2Url != linkUrl && oldRec && oldRec->revoked;
                }
                QByteArray h, b;
                if (httpGet(QStringLiteral("/s/") + linkId, "text/html", &h, &b))
                    revokedByRegenOk = statusOf(h) == 410 && b.contains("链接已失效");
            }
        }

        bool revokeConfirmOk = false, revokeOk = false;
        if (regenOk && detailRevoke && detailRevoke->isVisible())
        {
            detailRevoke->click();
            for (int i = 0; i < 6; ++i)
                app.processEvents();
            QString ctext;
            QPushButton *ca = nullptr;
            const bool confirmShown = findConfirm(&ctext, &ca);
            revokeConfirmOk = confirmShown && ctext.contains(QStringLiteral("无法恢复"));
            if (ca)
            {
                ca->click();
                waitUntil(
                    [&]()
                    {
                        const auto rs = svc.recordsForSource(key);
                        return !rs.isEmpty() && rs.first()->id != linkId && rs.first()->revoked;
                    });
                for (int i = 0; i < 6; ++i)
                    app.processEvents();
                const auto rs = svc.recordsForSource(key);
                bool allRevoked = false;
                QString newestId;
                for (const urlshare::ShareRecord *r : rs)
                    if (r->id != linkId)
                    {
                        newestId = r->id;
                        allRevoked = r->revoked;
                        break;
                    }
                bool gone = false;
                if (!newestId.isEmpty())
                {
                    QByteArray h, b;
                    if (httpGet(QStringLiteral("/s/") + newestId, "text/html", &h, &b))
                        gone = statusOf(h) == 410 && b.contains("链接已失效");
                }
                revokeOk = revokeConfirmOk && allRevoked && gone &&
                           rowStatusText().contains(QStringLiteral("已撤销"));
            }
        }

        bool regenAgainOk = false;
        QString link3Url, link3Id;
        if (revokeOk)
        {
            QFrame *f = nullptr;
            QPushButton *b = findRowPrimary(QStringLiteral("重新生成"), &f);
            if (b)
            {
                const QSet<QString> beforeIds = [&]()
                {
                    QSet<QString> ids;
                    for (const urlshare::ShareRecord *r : svc.recordsForSource(key))
                        ids.insert(r->id);
                    return ids;
                }();
                b->click();
                waitUntil(
                    [&]()
                    {
                        const auto rs = svc.recordsForSource(key);
                        return !rs.isEmpty() && !beforeIds.contains(rs.first()->id) &&
                               urlshare::ShareService::isActive(rs.first(), svc.nowMs());
                    });
                for (int i = 0; i < 6; ++i)
                    app.processEvents();
                const auto rs = svc.recordsForSource(key);
                if (!rs.isEmpty() && !beforeIds.contains(rs.first()->id) &&
                    urlshare::ShareService::isActive(rs.first(), svc.nowMs()))
                {
                    link3Url = rs.first()->url;
                    link3Id = rs.first()->id;
                    const qint64 remain = rs.first()->expiresAt - svc.nowMs();
                    regenAgainOk =
                        link3Url != linkUrl && link3Url != link2Url && remain > 23 * 3600 * 1000;
                }
            }
        }

        // 7) keepOldOnRegen=true：旧链接保留至过期（确认文案也随之变化）
        bool keepOldUiOk = false;
        if (regenAgainOk && detailRegen)
        {
            {
                QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
                st.setValue(QStringLiteral("urlshare/keepOld"), true);
                st.sync();
            }
            svc.reloadConfig();
            urlPanel->refreshFromSettings();
            detailRegen->click();
            for (int i = 0; i < 6; ++i)
                app.processEvents();
            QString ctext;
            QPushButton *ca = nullptr;
            const bool confirmShown = findConfirm(&ctext, &ca);
            const bool textOk = confirmShown && ctext.contains(QStringLiteral("旧链接仍可使用"));
            if (ca)
            {
                ca->click();
                waitUntil(
                    [&]()
                    {
                        const auto rs = svc.recordsForSource(key);
                        return rs.size() >= 2 && rs.first()->id != link3Id &&
                               urlshare::ShareService::isActive(rs.first(), svc.nowMs());
                    });
                for (int i = 0; i < 6; ++i)
                    app.processEvents();
                const int active = svc.activeCountForSource(key);
                const urlshare::ShareRecord *old3 = svc.record(link3Id);
                QByteArray h, b;
                const bool oldStillOpen =
                    httpGet(QStringLiteral("/s/") + link3Id, "text/html", &h, &b) &&
                    statusOf(h) == 200;
                keepOldUiOk = textOk && active == 2 && old3 && !old3->revoked && oldStillOpen;
            }
            {
                QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
                st.setValue(QStringLiteral("urlshare/keepOld"), false);
                st.sync();
            }
            svc.reloadConfig();
            urlPanel->refreshFromSettings();
        }

        // 8) 粘贴分享链接加载：列表出现「来自链接」行，主视图切到该图（不抢焦点路径已由
        //    viewTempImageRequested 的 startedFromPath 判定，这里验证正常加载）
        bool remoteLoadOk = false;
        if (regenAgainOk && input && loadBtn)
        {
            const QString loadUrl = link3Url;
            input->setText(loadUrl);
            app.processEvents();
            loadBtn->click();
            const QString norm = urlshare::checkUrlInput(loadUrl).normalized;
            const QString rkey = QStringLiteral("url:") + norm;
            const bool loaded = waitUntil(
                [&]()
                {
                    return urlPanel->rowKeys().contains(rkey) &&
                           w.windowTitle().contains(QStringLiteral("链接图片"));
                },
                8000);
            for (int i = 0; i < 10; ++i)
                app.processEvents();
            remoteLoadOk = loaded && canvas && !canvas->image().isNull() &&
                           w.windowTitle().contains(QStringLiteral("链接图片")) &&
                           urlPanel->rowKeys().contains(rkey);
            w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_url_panel.png")));
        }

        // 9) 选中带有效链接的本地图片行（主按钮为「复制」）→ 详情卡可见、图标复制生效；
        //    截图后再看 280px 窄宽度无横向滚动
        bool detailVisibleOk = false, detailCopyOk = false, narrowOk = false, listFitOk = false;
        bool dockBottomOk = false;
        bool fontOk = false;
        if (urlPanel && dock)
        {
            for (QFrame *f : urlPanel->findChildren<QFrame *>(QStringLiteral("urlRow")))
            {
                if (!f->isVisible())
                    continue;
                auto *pb = f->findChild<QPushButton *>(QStringLiteral("urlRowPrimary"));
                if (pb && pb->text() == QStringLiteral("复制"))
                {
                    QMouseEvent press(QEvent::MouseButtonPress, QPoint(5, 5),
                                      f->mapToGlobal(QPoint(5, 5)), Qt::LeftButton, Qt::LeftButton,
                                      Qt::NoModifier);
                    QApplication::sendEvent(f, &press);
                    break;
                }
            }
            for (int i = 0; i < 8; ++i)
                app.processEvents();
            auto *detail = urlPanel->findChild<QFrame *>(QStringLiteral("urlDetail"));
            auto *linkEdit = urlPanel->findChild<QLineEdit *>(QStringLiteral("urlLinkEdit"));
            auto *detailCopy =
                urlPanel ? urlPanel->findChild<QPushButton *>(QStringLiteral("urlDetailCopy"))
                         : nullptr;
            detailVisibleOk = detail && detail->isVisible() && linkEdit &&
                              linkEdit->text().startsWith(QStringLiteral("http://")) &&
                              detailCopy && detailCopy->isVisible();
            // 统一字号自检：URL 面板各角色落到统一阶梯（正文/元信息/详情说明 13、
            // 行名称 14、徽标 11、等宽 13、按钮 13），不再整段写死 11–12px
            {
                const style::Tokens &tk = theme::tokens();
                const auto visLabel = [&](const char *name) -> QLabel *
                {
                    for (QLabel *l : urlPanel->findChildren<QLabel *>(QLatin1String(name)))
                    {
                        if (l->isVisible())
                            return l;
                    }
                    return nullptr;
                };
                const auto px = [](const QWidget *wd)
                { return wd ? QFontInfo(wd->font()).pixelSize() : -1; };
                QLabel *listTitle = visLabel("urlListTitle");
                QLabel *rowName = visLabel("urlRowName");
                QLabel *badge = visLabel("urlBadge");
                QLabel *meta = visLabel("urlMeta");
                QLabel *line = visLabel("urlRowLine");
                QLabel *detailMeta = visLabel("urlDetailMeta");
                QPushButton *primary = nullptr;
                QPushButton *settingsBtn = nullptr;
                for (QPushButton *b :
                     urlPanel->findChildren<QPushButton *>(QStringLiteral("urlRowPrimary")))
                {
                    if (b->isVisible())
                    {
                        primary = b;
                        break;
                    }
                }
                for (QPushButton *b :
                     urlPanel->findChildren<QPushButton *>(QStringLiteral("urlSettingsBtn")))
                {
                    if (b->isVisible())
                    {
                        settingsBtn = b;
                        break;
                    }
                }
                fontOk = listTitle && rowName && badge && meta && line && detailMeta && primary &&
                         settingsBtn && px(listTitle) == tk.fontBody &&
                         px(rowName) == tk.fontItem && px(badge) == tk.fontHint &&
                         px(meta) == tk.fontBody && px(line) == tk.fontBody &&
                         px(detailMeta) == tk.fontBody && px(linkEdit) == tk.fontMono &&
                         px(primary) == tk.fontBody && px(settingsBtn) == tk.fontBody;
            }
            w.resizeDocks({dock}, {340}, Qt::Horizontal);
            for (int i = 0; i < 8; ++i)
                app.processEvents();
            if (auto *sc = urlPanel->findChild<QScrollArea *>(QStringLiteral("urlScroll")))
            {
                // 列表区填满列表头与详情卡之间的空间：高度不小于内容理想高度，
                // 内容少时也不出现纵向滚动条；底部紧邻详情卡（只隔 10px 间距）
                listFitOk = sc->verticalScrollBar()->maximum() == 0 &&
                            sc->height() >= sc->sizeHint().height();
                // 详情卡贴在面板底部、不与列表重叠；行高不被压扁（内容按真实宽度换行）
                bool rowsOk = true;
                for (QFrame *f : urlPanel->findChildren<QFrame *>(QStringLiteral("urlRow")))
                {
                    if (!f->isVisible())
                        continue;
                    if (f->height() + 1 < f->heightForWidth(f->width()))
                        rowsOk = false;
                }
                if (detail && detail->isVisible())
                {
                    const int bottomGap = urlPanel->height() - (detail->y() + detail->height());
                    const int listGap = detail->y() - (sc->y() + sc->height());
                    dockBottomOk = rowsOk && listGap >= 0 && listGap <= 14 && bottomGap >= 0 &&
                                   bottomGap <= 24;
                }
            }
            urlPanel->grab().save(QDir(outDir).filePath(QStringLiteral("ui_url_detail.png")));

            w.resizeDocks({dock}, {280}, Qt::Horizontal);
            for (int i = 0; i < 8; ++i)
                app.processEvents();
            auto *scroll = urlPanel->findChild<QScrollArea *>(QStringLiteral("urlScroll"));
            narrowOk =
                scroll && scroll->horizontalScrollBar()->maximum() == 0 && urlPanel->width() <= 320;
            urlPanel->grab().save(QDir(outDir).filePath(QStringLiteral("ui_url_narrow.png")));
            w.resizeDocks({dock}, {340}, Qt::Horizontal);
            for (int i = 0; i < 6; ++i)
                app.processEvents();

            // 地址框里的复制图标：写入剪贴板并切换为「已复制」提示
            if (detailVisibleOk)
            {
                QApplication::clipboard()->clear();
                detailCopy->click();
                for (int i = 0; i < 5; ++i)
                    app.processEvents();
                detailCopyOk = QApplication::clipboard()->text() == linkEdit->text() &&
                               detailCopy->toolTip() == QStringLiteral("已复制");
            }
        }

        // 还原 urlshare 设置到用例开始前的状态
        {
            QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
            st.setValue(QStringLiteral("urlshare/keepOld"), false);
            st.setValue(QStringLiteral("urlshare/markdownCopy"), false);
        }
        restoreUrlSettings();
        svc.reloadConfig();
        if (urlPanel)
            urlPanel->refreshFromSettings();

        const bool ok = entryOk && activateReuseOk && navOk && navSwitchOk && navAlignOk &&
                        emptyOk && validateOk && rowOk && genOk && genBusySeen && copyOk &&
                        copyMdOk && viewerOk && rawOk && unknownOk && expiredOk && regenOk &&
                        revokedByRegenOk && revokeOk && regenAgainOk && keepOldUiOk &&
                        remoteLoadOk && detailVisibleOk && detailCopyOk && narrowOk && listFitOk &&
                        dockBottomOk && fontOk;
        out << (ok ? "url panel ok" : "URL PANEL FAILED") << " entry=" << entryOk
            << " reuse=" << activateReuseOk << " nav=" << navOk << " navSwitch=" << navSwitchOk
            << " navAlign=" << navAlignOk << " empty=" << emptyOk << " validate=" << validateOk
            << " row=" << rowOk << " gen=" << genOk << " busy=" << genBusySeen << " copy=" << copyOk
            << " copyMd=" << copyMdOk << " viewer=" << viewerOk << " raw=" << rawOk
            << " unknown=" << unknownOk << " expired=" << expiredOk
            << " regenConfirm=" << regenConfirmOk << " regen=" << regenOk
            << " oldGone=" << revokedByRegenOk << " revokeConfirm=" << revokeConfirmOk
            << " revoke=" << revokeOk << " regenAgain=" << regenAgainOk
            << " keepOld=" << keepOldUiOk << " remoteLoad=" << remoteLoadOk
            << " detail=" << detailVisibleOk << " detailCopy=" << detailCopyOk
            << " narrow=" << narrowOk << " listFit=" << listFitOk << " dockBottom=" << dockBottomOk
            << " font=" << fontOk << " records=" << svc.records().size() << "\n";
        out.flush();
    }

    // 图片 URL 服务按需：手动开关 + 切走自动停 + 有活动链接保持 + 清理定时器按需
    {
        w.show();
        w.raise();
        for (int i = 0; i < 8; ++i)
            app.processEvents();
        auto *urlPanel = w.findChild<UrlPanel *>();
        auto *dockTabs = w.findChild<QTabWidget *>(QStringLiteral("dockTabs"));
        auto &svc = urlshare::ShareService::instance();
        const int urlTab = dockTabs && urlPanel ? dockTabs->indexOf(urlPanel) : -1;

        const auto timerActive = [&svc]()
        {
            for (QTimer *t : svc.findChildren<QTimer *>())
                if (t->isActive())
                    return true;
            return false;
        };

        bool toggleOk = false, manualStopOk = false, manualStartOk = false;
        bool manualRespectedOk = false, activeKeepsOk = false, timerOnDemandOk = false;

        svc.clearAllData(); // 清干净，保证无活动链接
        svc.reloadConfig();
        if (urlPanel)
            urlPanel->refreshFromSettings();
        for (int i = 0; i < 6; ++i)
            app.processEvents();

        if (dockTabs && urlTab >= 0)
        {
            dockTabs->setCurrentIndex(urlTab);
            urlPanel->activate(false);
            for (int i = 0; i < 6; ++i)
                app.processEvents();
            toggleOk = svc.serverRunning() && !timerActive(); // 无记录 → 清理闹钟停着

            // 设置页总开关关闭（无活动链接，不弹确认）
            svc.setServiceEnabled(false);
            svc.stopServer();
            for (int i = 0; i < 6; ++i)
                app.processEvents();
            manualStopOk = !svc.serverRunning() && !svc.serviceEnabled();

            // 关闭后，切走再切回也不自动启动
            dockTabs->setCurrentIndex(0);
            for (int i = 0; i < 4; ++i)
                app.processEvents();
            dockTabs->setCurrentIndex(urlTab);
            for (int i = 0; i < 6; ++i)
                app.processEvents();
            manualRespectedOk = !svc.serverRunning();

            // 重新开启总开关（恢复）
            svc.setServiceEnabled(true);
            svc.ensureServerStarted();
            for (int i = 0; i < 6; ++i)
                app.processEvents();
            manualStartOk = svc.serverRunning() && svc.serviceEnabled();

            // 造一条有效链接：切走时服务必须保持（否则链接失效）
            {
                QFile f(image);
                if (f.open(QIODevice::ReadOnly))
                {
                    const QByteArray bytes = f.readAll();
                    QString err;
                    urlshare::ShareRecord *r =
                        svc.createLink(bytes, QStringLiteral("local:__ondemand_test__"),
                                       QStringLiteral("ondemand.png"), QImage(), 10, 10, QString(),
                                       QString(), &err, svc.nowMs() + 3600 * 1000);
                    if (r)
                    {
                        timerOnDemandOk = timerActive(); // 有有效副本 → 清理闹钟运行
                        dockTabs->setCurrentIndex(0);
                        for (int i = 0; i < 6; ++i)
                            app.processEvents();
                        activeKeepsOk = svc.serverRunning();
                    }
                }
            }

            // 撤销后切走：无活动链接 → 自动停止
            svc.dropRecordsForSource(QStringLiteral("local:__ondemand_test__"), true);
            dockTabs->setCurrentIndex(urlTab);
            for (int i = 0; i < 4; ++i)
                app.processEvents();
            dockTabs->setCurrentIndex(0);
            for (int i = 0; i < 6; ++i)
                app.processEvents();
            const bool autoStopped = !svc.serverRunning();
            manualStopOk = manualStopOk && autoStopped;
            timerOnDemandOk = timerOnDemandOk && !timerActive();
        }

        // 设置页胶囊开关：存在且状态跟随配置
        bool switchOk = false;
        {
            SettingsDialog dlg(nullptr);
            if (auto *sw =
                    dlg.findChild<QAbstractButton *>(QStringLiteral("settingsUrlServiceSwitch")))
                switchOk = sw->isChecked() == svc.serviceEnabled();
        }

        const bool ok = toggleOk && manualStopOk && manualStartOk && manualRespectedOk &&
                        activeKeepsOk && timerOnDemandOk && switchOk;
        out << (ok ? "url on-demand ok" : "URL ON-DEMAND FAILED") << " toggle=" << toggleOk
            << " manualStop=" << manualStopOk << " manualStart=" << manualStartOk
            << " manualRespect=" << manualRespectedOk << " activeKeeps=" << activeKeepsOk
            << " timer=" << timerOnDemandOk << " switch=" << switchOk << "\n";
        out.flush();
    }

    // 服务关闭后，链接行不能仍显示「有效」误导；面板样式背景要真正绘制
    {
        w.show();
        w.raise();
        for (int i = 0; i < 6; ++i)
            app.processEvents();
        auto *urlPanel = w.findChild<UrlPanel *>();
        auto *dockTabs = w.findChild<QTabWidget *>(QStringLiteral("dockTabs"));
        auto &svc = urlshare::ShareService::instance();
        const int urlTab = dockTabs && urlPanel ? dockTabs->indexOf(urlPanel) : -1;
        bool staleOk = false, pausedOk = false, styledBgOk = false;
        if (urlPanel && dockTabs && urlTab >= 0)
        {
            svc.clearAllData();
            svc.setServiceEnabled(true);
            svc.ensureServerStarted();
            dockTabs->setCurrentIndex(urlTab);
            urlPanel->activate(false);
            for (int i = 0; i < 6; ++i)
                app.processEvents();
            styledBgOk = urlPanel->testAttribute(Qt::WA_StyledBackground);

            QFile f(image);
            if (f.open(QIODevice::ReadOnly))
            {
                QString err;
                svc.createLink(f.readAll(), QStringLiteral("local:__paused_test__"),
                               QStringLiteral("paused.png"), QImage(), 10, 10, QString(), QString(),
                               &err, svc.nowMs() + 3600 * 1000);
                const auto lineText = [&]() -> QString
                {
                    for (QLabel *l : urlPanel->findChildren<QLabel *>(QStringLiteral("urlRowLine")))
                        if (l->isVisible())
                            return l->text();
                    return QString();
                };
                for (int i = 0; i < 6; ++i)
                    app.processEvents();
                staleOk = svc.serverRunning() && lineText().contains(QStringLiteral("有效"));

                // 模拟用户在设置里关掉服务：状态应立即变成暂停，不再显示「有效」
                svc.stopServer();
                urlPanel->refreshFromSettings();
                for (int i = 0; i < 6; ++i)
                    app.processEvents();
                pausedOk = !svc.serverRunning() &&
                           lineText().contains(QStringLiteral("链接已暂停")) &&
                           !lineText().contains(QStringLiteral("有效"));
                svc.dropRecordsForSource(QStringLiteral("local:__paused_test__"), true);
            }
        }
        const bool ok = staleOk && pausedOk && styledBgOk;
        out << (ok ? "url paused status ok" : "URL PAUSED STATUS FAILED") << " active=" << staleOk
            << " paused=" << pausedOk << " bg=" << styledBgOk << "\n";
        out.flush();
    }

    // 四个停靠面板底色对齐：都开 WA_StyledBackground，避免漏出 QDockWidget 灰底
    {
        auto *info = w.findChild<InfoPanel *>();
        auto *hist = w.findChild<HistogramPanel *>();
        auto *ai = w.findChild<AiPanel *>();
        auto *url = w.findChild<UrlPanel *>();
        const auto styled = [](const QWidget *p)
        { return p && p->testAttribute(Qt::WA_StyledBackground); };
        const bool allStyled = styled(info) && styled(hist) && styled(ai) && styled(url);
        const bool objNames = info && info->objectName() == QStringLiteral("infoPanel") && hist &&
                              hist->objectName() == QStringLiteral("histPanel") && ai &&
                              ai->objectName() == QStringLiteral("aiPanel");
        out << (allStyled && objNames ? "panel backgrounds ok" : "PANEL BACKGROUNDS FAILED")
            << " info=" << styled(info) << " hist=" << styled(hist) << " ai=" << styled(ai)
            << " url=" << styled(url) << " names=" << objNames << "\n";
        out.flush();

        // 「设置」「加载」两个按钮同尺寸、左端对齐（各自行的最右列）
        auto *dockTabs = w.findChild<QTabWidget *>(QStringLiteral("dockTabs"));
        if (dockTabs && url)
            dockTabs->setCurrentIndex(dockTabs->indexOf(url));
        w.show();
        w.raise();
        for (int i = 0; i < 8; ++i)
            app.processEvents();
        QPushButton *setBtn =
            url ? url->findChild<QPushButton *>(QStringLiteral("urlSettingsBtn")) : nullptr;
        QPushButton *loadBtn =
            url ? url->findChild<QPushButton *>(QStringLiteral("urlLoadBtn")) : nullptr;
        QLineEdit *input = url ? url->findChild<QLineEdit *>(QStringLiteral("urlInput")) : nullptr;
        const bool sameSize = setBtn && loadBtn && setBtn->size() == loadBtn->size();
        const bool leftAligned =
            setBtn && loadBtn &&
            setBtn->mapToGlobal(QPoint(0, 0)).x() == loadBtn->mapToGlobal(QPoint(0, 0)).x();
        // 两个按钮与输入框三者等高，且高度已调低（≤ 32px，含边框）
        const bool sameHeight = setBtn && loadBtn && input &&
                                setBtn->height() == loadBtn->height() &&
                                input->height() == setBtn->height() && setBtn->height() <= 32;
        out << (sameSize && leftAligned && sameHeight ? "url action buttons ok"
                                                      : "URL ACTION BUTTONS FAILED")
            << " sameSize=" << sameSize << " aligned=" << leftAligned
            << " sameHeight=" << sameHeight << " set="
            << (setBtn ? QStringLiteral("%1x%2").arg(setBtn->width()).arg(setBtn->height())
                       : QStringLiteral("null"))
            << " load="
            << (loadBtn ? QStringLiteral("%1x%2").arg(loadBtn->width()).arg(loadBtn->height())
                        : QStringLiteral("null"))
            << " input="
            << (input ? QStringLiteral("%1x%2").arg(input->width()).arg(input->height())
                      : QStringLiteral("null"))
            << "\n";
        out.flush();
    }

    // AI 识图 / 翻译：状态、浮层卡、工作台（后端注入，不联网）
    {
        // 前面的托盘 / 退出用例可能把窗口藏起来了，这里先恢复可见再验可见性
        w.show();
        w.raise();
        for (int i = 0; i < 8; ++i)
            app.processEvents();

        auto *session = w.findChild<ai::Session *>();
        auto *card = w.findChild<AiResultCard *>();
        auto *panel = w.findChild<AiPanel *>();
        auto *dockTabs = w.findChild<QTabWidget *>(QStringLiteral("dockTabs"));
        auto *canvas = w.findChild<Canvas *>();

        bool ok = session && card && panel && dockTabs && canvas;
        const QSize canvasBefore = canvas ? canvas->size() : QSize();
        const bool cardHiddenAtStart = card && !card->isVisible();
        const bool aiTabOk = dockTabs && panel && dockTabs->indexOf(panel) >= 0;

        // 浮层尺寸设置：调大后卡片应立刻按新宽度 / 高度上限排版
        const int savedCardW = aicard::preferredWidth();
        const int savedCardH = aicard::preferredHeightPct();
        aicard::setPreferredSize(520, 74);

        ai::Session::Request last;
        ai::Callback pending;
        int calls = 0;
        if (session)
        {
            session->setBackend(
                [&](const ai::Session::Request &r, ai::Callback cb)
                {
                    last = r;
                    pending = cb;
                    ++calls;
                });
        }

        // 1) 触发识图：卡片出现，画布尺寸不变（这是方案 E 的核心承诺）
        const QImage img = canvas ? canvas->image() : QImage();
        const QString key = ai::Session::imageKey(QStringLiteral("test.png"), img);
        if (session)
        {
            session->setCurrentImage(img, key, QStringLiteral("test.png"));
            session->runOcr(img, key, QStringLiteral("test.png"));
            card->present();
        }
        for (int i = 0; i < 6; ++i)
            app.processEvents();
        const bool cardShown = card && card->isVisible();
        const bool cardWidthOk = card && card->width() == 520;

        // 滚轮停在浮层上时不能穿透到画布（画布滚轮 = 缩放图片）
        const double scaleBefore = canvas ? canvas->scale() : 0.0;
        if (card)
        {
            const QPoint cp = card->rect().center();
            QWheelEvent wheel(QPointF(cp), QPointF(card->mapToGlobal(cp)), QPoint(),
                              QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase,
                              false);
            QApplication::sendEvent(card, &wheel);
            for (int i = 0; i < 3; ++i)
                app.processEvents();
        }
        const bool wheelNoZoom = canvas && qFuzzyIsNull(canvas->scale() - scaleBefore);
        const bool canvasIntact = canvas && canvas->size() == canvasBefore;
        const bool running = session && session->busy() && calls == 1;
        bool cancelVisible = false;
        for (QPushButton *b : card->findChildren<QPushButton *>())
            if (b->text() == QStringLiteral("取消") && b->isVisible())
                cancelVisible = true;

        // 2) 成功：原文进 session，卡片正文同步
        if (pending)
            pending(true, QStringLiteral("HELLO 123"));
        for (int i = 0; i < 6; ++i)
            app.processEvents();
        const bool gotSource = session && session->sourceText() == QStringLiteral("HELLO 123");
        QLabel *cardTitle =
            card ? card->findChild<QLabel *>(QStringLiteral("aiCardTitle")) : nullptr;
        const bool titleShowsFile =
            cardTitle && cardTitle->text().contains(QStringLiteral("test.png"));
        // 2b) 高度设置对短文本也必须生效：旧实现只把百分比当上限，
        //     短结果的 sizeHint 顶不到上限，滑杆看起来失灵
        const int heightAt74 = card ? card->height() : 0;
        aicard::setPreferredSize(520, 85);
        if (card)
            card->applyLayoutSettings();
        for (int i = 0; i < 6; ++i)
            app.processEvents();
        const bool cardHeightOk = card && card->height() >= heightAt74 + 20;
        const int heightAt85 = card ? card->height() : 0;
        aicard::setPreferredSize(520, 74);
        if (card)
            card->applyLayoutSettings();
        for (int i = 0; i < 6; ++i)
            app.processEvents();

        if (card)
            w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_ai_card.png")));

        // 3) 失败保留上次结果
        if (session)
        {
            session->runOcr(img, key, QStringLiteral("test.png"));
            if (pending)
                pending(false, QStringLiteral("网络抖动"));
        }
        const bool keptOnFailure = session &&
                                   session->sourceText() == QStringLiteral("HELLO 123") &&
                                   session->state() == ai::Session::State::Failed;

        // 4) 翻译不覆盖原文；5) 重试基于原文而不是译文
        if (session)
        {
            session->runTranslate();
            if (pending)
                pending(true, QStringLiteral("你好 123"));
        }
        const bool transSeparate = session &&
                                   session->sourceText() == QStringLiteral("HELLO 123") &&
                                   session->translatedText() == QStringLiteral("你好 123");

        // 4b) 翻译结果在浮层里只呈现译文：正文里不能再出现「【原文】/【译文】」标签
        auto *cardBody = card ? card->findChild<QPlainTextEdit *>() : nullptr;
        const QString cardBodyText = cardBody ? cardBody->toPlainText() : QString();
        const bool cardOnlyTrans = cardBodyText == QStringLiteral("你好 123");

        if (session)
        {
            session->retryOcr(QStringLiteral("第二行数字有误"));
            const bool prevIsSource = last.previous == QStringLiteral("HELLO 123") &&
                                      last.correction == QStringLiteral("第二行数字有误");
            if (pending)
                pending(true, QStringLiteral("HELLO 124"));
            const bool retried = prevIsSource &&
                                 session->sourceText() == QStringLiteral("HELLO 124") &&
                                 !session->hasTranslation();
            ok = ok && retried;
        }

        // 6) 取消后迟到的回调被丢弃
        bool cancelOk = false;
        if (session)
        {
            session->runOcr(img, key, QStringLiteral("test.png"));
            ai::Callback stale = pending;
            session->cancel();
            if (stale)
                stale(true, QStringLiteral("迟到的结果"));
            cancelOk = !session->busy() && session->sourceText() == QStringLiteral("HELLO 124");
        }

        // 7) 切图：结果转为「属于另一张图」，卡片给出归属提示
        QLabel *badge = card ? card->findChild<QLabel *>(QStringLiteral("aiCardBadge")) : nullptr;
        bool ownerHint = false;
        if (session)
        {
            QImage other(48, 48, QImage::Format_RGB32);
            other.fill(Qt::red);
            session->setCurrentImage(other,
                                     ai::Session::imageKey(QStringLiteral("other.png"), other),
                                     QStringLiteral("other.png"));
            card->present();
            for (int i = 0; i < 6; ++i)
                app.processEvents();
            ownerHint = badge && badge->isVisible() && !session->belongsToCurrent();
            if (card)
                w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_ai_owner.png")));
        }

        // 8) 拖动标题行：卡片位移应严格等于鼠标位移（不偏移、不跳）
        bool dragOk = false;
        if (card && card->isVisible())
        {
            QWidget *head = card->findChild<QWidget *>(QStringLiteral("aiCardHead"));
            if (head)
            {
                const QPoint before = card->pos();
                const QPoint g0 = head->mapToGlobal(QPoint(12, 12));
                QMouseEvent press(QEvent::MouseButtonPress, QPoint(12, 12), g0, Qt::LeftButton,
                                  Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(head, &press);
                const QPoint delta(-80, -60);
                const QPoint g1 = g0 + delta;
                QMouseEvent move(QEvent::MouseMove, QPoint(12, 12), g1, Qt::NoButton,
                                 Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(head, &move);
                QMouseEvent release(QEvent::MouseButtonRelease, QPoint(12, 12), g1, Qt::LeftButton,
                                    Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(head, &release);
                for (int i = 0; i < 4; ++i)
                    app.processEvents();
                dragOk = card->pos() == before + delta;
            }
        }

        // 9) Esc 收卡片
        bool escClosed = false;
        if (card && card->isVisible())
        {
            QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
            QApplication::sendEvent(&w, &esc);
            for (int i = 0; i < 4; ++i)
                app.processEvents();
            escClosed = !card->isVisible();
        }

        // 9) 点卡片上的「展开」→ 右侧工作台 AI Tab（验证按钮真的连着）
        bool expandOk = false;
        if (card && dockTabs && panel)
        {
            for (QPushButton *b : card->findChildren<QPushButton *>())
            {
                if (b->text() != QStringLiteral("展开"))
                    continue;
                b->click();
                break;
            }
            for (int i = 0; i < 8; ++i)
                app.processEvents();
            expandOk = dockTabs->currentWidget() == panel;
            w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_ai_panel.png")));
        }

        // 10) 工作台已打开时再出结果，只能更新工作台，不能再叠一层浮层卡
        bool noDup = false, cardWhenClosed = false;
        if (card && panel && dockTabs)
        {
            card->dismiss();
            bool invoked =
                QMetaObject::invokeMethod(&w, "showAiResultSurface", Qt::DirectConnection);
            for (int i = 0; i < 4; ++i)
                app.processEvents();
            noDup = invoked && !card->isVisible();

            // 反过来：工作台不在前台（切到信息页）时仍用浮层卡
            dockTabs->setCurrentIndex(0);
            card->dismiss();
            invoked = QMetaObject::invokeMethod(&w, "showAiResultSurface", Qt::DirectConnection);
            for (int i = 0; i < 4; ++i)
                app.processEvents();
            cardWhenClosed = invoked && card->isVisible();
            card->dismiss();
            dockTabs->setCurrentWidget(panel);
        }

        // 11) 浮出 / 停靠回侧栏
        bool floatOk = false, dockBack = false;
        if (panel)
        {
            for (QPushButton *b : panel->findChildren<QPushButton *>())
                if (b->text() == QStringLiteral("浮出"))
                    b->click();
            for (int i = 0; i < 8; ++i)
                app.processEvents();
            QWidget *win = panel->window();
            floatOk = win && win != &w && win->isVisible();
            if (floatOk)
                win->grab().save(QDir(outDir).filePath(QStringLiteral("ui_ai_float.png")));
            if (floatOk)
                win->close();
            for (int i = 0; i < 8; ++i)
                app.processEvents();
            dockBack = dockTabs->indexOf(panel) >= 0 && dockTabs->currentWidget() == panel;
        }

        if (session)
            session->setBackend({});
        aicard::setPreferredSize(savedCardW, savedCardH); // 还原用户设置

        ok = ok && cardHiddenAtStart && aiTabOk && cardShown && cardWidthOk && cardHeightOk &&
             wheelNoZoom && canvasIntact && running && cancelVisible && gotSource &&
             titleShowsFile && keptOnFailure && transSeparate && cardOnlyTrans && cancelOk &&
             ownerHint && dragOk && escClosed && expandOk && noDup && cardWhenClosed && floatOk &&
             dockBack;

        out << (ok ? "ai card+workbench ok" : "AI CARD FAILED") << " hidden=" << cardHiddenAtStart
            << " tab=" << aiTabOk << " shown=" << cardShown << " width=" << cardWidthOk
            << " cardH74=" << heightAt74 << " cardH85=" << heightAt85
            << " heightGrows=" << cardHeightOk << " wheelNoZoom=" << wheelNoZoom
            << " canvasIntact=" << canvasIntact << " busy=" << running
            << " cancelBtn=" << cancelVisible << " source=" << gotSource
            << " title=" << titleShowsFile << " kept=" << keptOnFailure
            << " trans=" << transSeparate << " cardOnlyTrans=" << cardOnlyTrans
            << " cancel=" << cancelOk << " owner=" << ownerHint << " drag=" << dragOk
            << " esc=" << escClosed << " expand=" << expandOk << " noDup=" << noDup
            << " cardWhenClosed=" << cardWhenClosed << " float=" << floatOk
            << " dockBack=" << dockBack << " calls=" << calls << "\n";
        out.flush();
    }

    // 工具栏图标对照图：原样放 3 倍，方便人工核对「格式转换 / 局域网传图」
    // 这类小图标在 20px 下是否真能分辨
    if (auto *bar = w.findChild<QToolBar *>())
    {
        bar->grab()
            .scaled(bar->width() * 3, bar->height() * 3, Qt::IgnoreAspectRatio,
                    Qt::FastTransformation)
            .save(QDir(outDir).filePath(QStringLiteral("ui_toolbar_x3.png")));
    }

    // 递归打开文件夹：扫描规则、上限、设置页/菜单双向同步、会话列表与重名显示
    {
        QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
        const QVariant recBackup = st.value(QStringLiteral("folder/recursive"));
        const QVariant maxBackup = st.value(QStringLiteral("folder/maxImages"));
        const QVariant dirBackup = st.value(QStringLiteral("last/dir"));
        st.remove(QStringLiteral("folder/recursive"));
        st.remove(QStringLiteral("folder/maxImages"));

        const QString root = QDir(outDir).filePath(QStringLiteral("rec_folder_test"));
        QDir(root).removeRecursively();
        const QStringList subDirs = {
            root,
            QDir(root).filePath(QStringLiteral("sub")),
            QDir(root).filePath(QStringLiteral("sub/deep")),
            QDir(root).filePath(QStringLiteral(".git")),
            QDir(root).filePath(QStringLiteral("node_modules")),
        };
        for (const QString &d : subDirs)
            QDir().mkpath(d);
        const QStringList copies = {
            QDir(root).filePath(QStringLiteral("a.png")),
            QDir(root).filePath(QStringLiteral("sub/a.png")),
            QDir(root).filePath(QStringLiteral("sub/b.png")),
            QDir(root).filePath(QStringLiteral("sub/deep/c.png")),
            QDir(root).filePath(QStringLiteral(".git/skip.png")),
            QDir(root).filePath(QStringLiteral("node_modules/skip.png")),
            QDir(root).filePath(QStringLiteral("sub/notes.txt")),
        };
        for (const QString &dst : copies)
        {
            if (!dst.endsWith(QLatin1String(".txt")))
                QFile::copy(image, dst);
            else
            {
                QFile f(dst);
                f.open(QIODevice::WriteOnly);
                f.write("not an image");
            }
        }

        int dirCount = 0;
        bool truncated = true;
        const QStringList all = listImagesRecursive(root, 0, &dirCount, &truncated);
        const bool scanOk = all.size() == 4 && dirCount == 3 && !truncated &&
                            all.at(0).endsWith(QLatin1String("/a.png")) &&
                            all.at(1).endsWith(QLatin1String("/sub/a.png")) &&
                            all.at(2).endsWith(QLatin1String("/sub/b.png")) &&
                            all.at(3).endsWith(QLatin1String("/sub/deep/c.png"));
        int cappedDirs = 0;
        bool cappedTrunc = false;
        const QStringList capped = listImagesRecursive(root, 2, &cappedDirs, &cappedTrunc);
        const bool capOk = capped.size() == 2 && cappedTrunc;
        const bool singleLayerOk = listImages(root).size() == 1;

        // 「包含子文件夹」已从文件菜单移除，只保留在设置页
        bool menuHasRecursive = false;
        QMenu *fileMenu = nullptr;
        for (QMenu *m : w.menuBar()->findChildren<QMenu *>())
        {
            if (m->title() == QStringLiteral("文件"))
                fileMenu = m;
        }
        if (fileMenu)
        {
            for (QAction *a : fileMenu->actions())
                if (a->text() == QStringLiteral("包含子文件夹"))
                    menuHasRecursive = true;
        }
        const bool menuClean = !menuHasRecursive;
        const bool defaultOff = !st.value(QStringLiteral("folder/recursive"), false).toBool();

        SettingsDialog dlg(nullptr);
        auto *chk = dlg.findChild<QCheckBox *>(QStringLiteral("settingsRecursiveFolder"));
        auto *spin = dlg.findChild<QSpinBox *>(QStringLiteral("settingsFolderMaxImages"));
        const bool uiOk = chk && spin && !chk->isChecked() && spin->value() == 5000;
        if (uiOk)
        {
            chk->setChecked(true);
            spin->setValue(0);
            for (int i = 0; i < 4; ++i)
                app.processEvents();
        }
        const bool uiSyncOk = uiOk && spin->text().contains(QStringLiteral("不设上限"));

        // 设置页勾选 → 设置落盘；设置页重新打开时读回同一状态
        st.setValue(QStringLiteral("folder/recursive"), true);
        for (int i = 0; i < 4; ++i)
            app.processEvents();
        SettingsDialog dlg2(nullptr);
        auto *chk2 = dlg2.findChild<QCheckBox *>(QStringLiteral("settingsRecursiveFolder"));
        const bool syncOk =
            st.value(QStringLiteral("folder/recursive")).toBool() && chk2 && chk2->isChecked();

        // 主窗口：递归打开 → 4 张；重名显示带相对子目录；切到子目录图后列表不缩水
        w.show();
        w.openPath(root);
        for (int i = 0; i < 8; ++i)
            app.processEvents();
        auto *film = w.findChild<FilmStrip *>();
        QStringList underRoot;
        QString dupName;
        if (film)
        {
            for (int i = 0; i < film->count(); ++i)
            {
                const QString p = film->item(i)->data(Qt::UserRole).toString();
                if (p.startsWith(root))
                {
                    underRoot << p;
                    if (p.endsWith(QLatin1String("/sub/a.png")))
                        dupName = film->item(i)->text();
                }
            }
        }
        const bool openRecursiveOk = underRoot.size() == 4 &&
                                     dupName.contains(QStringLiteral("sub/a.png")) &&
                                     st.value(QStringLiteral("last/dir")).toString() == root;
        QString bPath = QDir(root).filePath(QStringLiteral("sub/b.png"));
        if (film)
        {
            for (int i = 0; i < film->count(); ++i)
                if (film->item(i)->data(Qt::UserRole).toString() == bPath)
                {
                    film->setCurrentRow(i);
                    break;
                }
        }
        for (int i = 0; i < 6; ++i)
            app.processEvents();
        int stillUnderRoot = 0;
        if (film)
            for (int i = 0; i < film->count(); ++i)
                if (film->item(i)->data(Qt::UserRole).toString().startsWith(root))
                    stillUnderRoot++;
        const bool noShrinkOk = stillUnderRoot == 4;

        // 关闭递归后打开同一文件夹：只看当前层 1 张
        st.setValue(QStringLiteral("folder/recursive"), false);
        w.openPath(root);
        for (int i = 0; i < 8; ++i)
            app.processEvents();
        int flatCount = 0;
        if (film)
            for (int i = 0; i < film->count(); ++i)
                if (film->item(i)->data(Qt::UserRole).toString().startsWith(root))
                    flatCount++;
        const bool flatOk = flatCount == 1;

        const bool ok = scanOk && capOk && singleLayerOk && menuClean && defaultOff && uiSyncOk &&
                        syncOk && openRecursiveOk && noShrinkOk && flatOk;
        out << (ok ? "recursive folder ok" : "RECURSIVE FOLDER FAILED") << " scan=" << scanOk
            << " cap=" << capOk << " flatScan=" << singleLayerOk << " menuClean=" << menuClean
            << " defaultOff=" << defaultOff << " uiSync=" << uiSyncOk << " settingsSync=" << syncOk
            << " open=" << openRecursiveOk << " noShrink=" << noShrinkOk << " flat=" << flatOk
            << "\n";
        out.flush();

        QDir(root).removeRecursively();
        if (recBackup.isValid())
            st.setValue(QStringLiteral("folder/recursive"), recBackup);
        else
            st.remove(QStringLiteral("folder/recursive"));
        if (maxBackup.isValid())
            st.setValue(QStringLiteral("folder/maxImages"), maxBackup);
        else
            st.remove(QStringLiteral("folder/maxImages"));
        if (dirBackup.isValid())
            st.setValue(QStringLiteral("last/dir"), dirBackup);
        else
            st.remove(QStringLiteral("last/dir"));
    }

    // 整个文件夹分享：按相对路径直读原图 / 查看页 / 目录页 / 白名单与撤销 / 设置与面板联动
    {
        QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
        const QVariant shareModeBackup = st.value(QStringLiteral("urlshare/shareMode"));
        const QVariant linkStyleBackup = st.value(QStringLiteral("urlshare/linkStyle"));
        const QVariant svcBackup = st.value(QStringLiteral("urlshare/serviceEnabled"));
        const QVariant firstConfirmBackup = st.value(QStringLiteral("urlshare/firstConfirmDone"));
        const QVariant rememberBackup = st.value(QStringLiteral("urlshare/remember"));
        const QVariant portBackup = st.value(QStringLiteral("urlshare/port"));
        const QVariant publicBaseBackup = st.value(QStringLiteral("urlshare/publicBase"));
        st.setValue(QStringLiteral("urlshare/shareMode"), urlshare::ShareFolder);
        st.setValue(QStringLiteral("urlshare/linkStyle"), urlshare::LinkRaw);
        st.setValue(QStringLiteral("urlshare/serviceEnabled"), true);
        st.setValue(QStringLiteral("urlshare/firstConfirmDone"), true);
        st.setValue(QStringLiteral("urlshare/remember"), true);
        st.remove(QStringLiteral("urlshare/publicBase"));
        st.sync();

        const QString root = QDir(outDir).filePath(QStringLiteral("folder_share_test"));
        QDir(root).removeRecursively();
        QDir().mkpath(QDir(root).filePath(QStringLiteral("sub")));
        const QString img = QStringLiteral("F:/code/ImgLooking/resources/check.png");
        const QStringList rels = {QStringLiteral("a.png"), QStringLiteral("sub/b.png"),
                                  QStringLiteral("\u4e2d\u6587.png")};
        for (const QString &rel : rels)
        {
            QFile::copy(img, QDir(root).filePath(rel));
            if (rel == QLatin1String("a.png"))
            {
                QFile f(QDir(root).filePath(QStringLiteral("secret.txt")));
                f.open(QIODevice::WriteOnly);
                f.write("secret");
            }
        }
        const QStringList whiteList = {QStringLiteral("a.png"), QStringLiteral("sub/b.png"),
                                       QStringLiteral("\u4e2d\u6587.png")};

        auto &svc = urlshare::ShareService::instance();
        svc.reloadConfig();
        QString err;
        // 先造一份旧文件夹分享：直链目录页与图片都不应再混入它
        const QString oldRoot = QDir(outDir).filePath(QStringLiteral("folder_share_old"));
        QDir(oldRoot).removeRecursively();
        QDir().mkpath(oldRoot);
        QFile::copy(img, QDir(oldRoot).filePath(QStringLiteral("old_only.png")));
        urlshare::FolderShare *oldFs =
            svc.createFolderShare(oldRoot, {QStringLiteral("old_only.png")}, &err);
        urlshare::FolderShare *fs = svc.createFolderShare(root, whiteList, &err);
        const bool created = fs && err.isEmpty() && svc.serverRunning() && fs->relPaths.size() == 3;

        const auto httpGet = [&](const QString &path, int *code, QByteArray *body,
                                 QByteArray *ctype, QByteArray *respHead = nullptr) -> bool
        {
            QTcpSocket sock;
            sock.connectToHost(QHostAddress::LocalHost, svc.serverPort());
            if (!sock.waitForConnected(2000))
                return false;
            sock.write(("GET " + path.toUtf8() +
                        " HTTP/1.1\r\nHost: localhost\r\n"
                        "Connection: close\r\n\r\n"));
            sock.flush();
            QByteArray all;
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < 3000)
            {
                app.processEvents();
                if (sock.state() == QAbstractSocket::UnconnectedState)
                {
                    all += sock.readAll();
                    break;
                }
                if (sock.waitForReadyRead(30))
                    all += sock.readAll();
            }
            all += sock.readAll();
            const int sep = all.indexOf("\r\n\r\n");
            if (sep < 0)
                return false;
            const QByteArray head = all.left(sep);
            if (respHead)
                *respHead = head;
            const QList<QByteArray> lines = head.split('\n');
            *code = lines.isEmpty() ? 0 : lines.first().split(' ').value(1).toInt();
            for (const QByteArray &ln : lines)
            {
                if (ln.toLower().startsWith("content-type:"))
                    *ctype = ln.mid(13).trimmed();
            }
            *body = all.mid(sep + 4);
            return true;
        };
        int code = 0;
        QByteArray body, ctype;
        const QString token = fs ? fs->token : QString();
        const bool rawRoot =
            fs && httpGet(QStringLiteral("/f/%1/raw/a.png").arg(token), &code, &body, &ctype) &&
            code == 200 && ctype.startsWith("image/") && body.startsWith("\x89PNG");
        const bool rawSub =
            fs && httpGet(QStringLiteral("/f/%1/raw/sub/b.png").arg(token), &code, &body, &ctype) &&
            code == 200 && ctype.startsWith("image/") && body.startsWith("\x89PNG");
        const bool rawCn = fs &&
                           httpGet(QStringLiteral("/f/%1/raw/%E4%B8%AD%E6%96%87.png").arg(token),
                                   &code, &body, &ctype) &&
                           code == 200 && ctype.startsWith("image/") && body.startsWith("\x89PNG");
        const bool viewPage =
            fs && httpGet(QStringLiteral("/f/%1/view/a.png").arg(token), &code, &body, &ctype) &&
            code == 200 && ctype.startsWith("text/html") &&
            body.contains(QStringLiteral("/f/%1/raw/a.png").arg(token).toUtf8());
        const bool indexPage = fs &&
                               httpGet(QStringLiteral("/f/%1/").arg(token), &code, &body, &ctype) &&
                               code == 200 && ctype.startsWith("text/html") &&
                               body.contains("sub/b.png") && body.contains("a.png");
        const bool traversalBlocked =
            fs &&
            httpGet(QStringLiteral("/f/%1/raw/../secret.txt").arg(token), &code, &body, &ctype) &&
            (code == 404 || code == 400);
        const bool missingBlocked =
            fs && httpGet(QStringLiteral("/f/%1/raw/nope.png").arg(token), &code, &body, &ctype) &&
            code == 404;
        const bool notListedBlocked =
            fs &&
            httpGet(QStringLiteral("/f/%1/raw/secret.txt").arg(token), &code, &body, &ctype) &&
            code == 404;

        // 直链模式：无令牌的 /<相对路径> 与 / 目录页，且响应头不含 CSP sandbox（避免图片偏左）
        QByteArray imgHead;
        const bool directRoot =
            fs && httpGet(QStringLiteral("/a.png"), &code, &body, &ctype, &imgHead) &&
            code == 200 && ctype.startsWith("image/") && body.startsWith("\x89PNG") &&
            !imgHead.toLower().contains("content-security-policy");
        const bool directSub = fs && httpGet(QStringLiteral("/sub/b.png"), &code, &body, &ctype) &&
                               code == 200 && ctype.startsWith("image/") &&
                               body.startsWith("\x89PNG");
        const bool directCn =
            fs && httpGet(QStringLiteral("/%E4%B8%AD%E6%96%87.png"), &code, &body, &ctype) &&
            code == 200 && ctype.startsWith("image/") && body.startsWith("\x89PNG");
        QByteArray directIndexBody, viewIndexBody;
        const bool directIndex =
            fs && httpGet(QStringLiteral("/"), &code, &directIndexBody, &ctype) && code == 200 &&
            ctype.startsWith("text/html") && directIndexBody.contains("href=\"/a.png\"") &&
            directIndexBody.contains("href=\"/sub/b.png\"") &&
            directIndexBody.contains("\u76f4\u94fe\u6a21\u5f0f") &&
            !directIndexBody.contains("/f/") && !directIndexBody.contains("old_only.png");
        const bool oldExcluded =
            oldFs && httpGet(QStringLiteral("/old_only.png"), &code, &body, &ctype) && code == 404;
        const bool viewIndex =
            fs && httpGet(QStringLiteral("/f/%1/").arg(token), &code, &viewIndexBody, &ctype) &&
            code == 200 && ctype.startsWith("text/html") &&
            viewIndexBody.contains(QStringLiteral("/f/%1/view/a.png").arg(token).toUtf8()) &&
            viewIndexBody.contains("\u67e5\u770b\u6a21\u5f0f") && viewIndexBody != directIndexBody;
        const bool directTraversal =
            fs && httpGet(QStringLiteral("/../secret.txt"), &code, &body, &ctype) && code == 404 &&
            httpGet(QStringLiteral("/secret.txt"), &code, &body, &ctype) && code == 404;

        // 设置页新控件存在且保存生效
        SettingsDialog dlg(nullptr);
        auto *shareFolder = dlg.findChild<QRadioButton *>(QStringLiteral("settingsUrlShareFolder"));
        auto *sharePer = dlg.findChild<QRadioButton *>(QStringLiteral("settingsUrlSharePerImage"));
        auto *linkRaw = dlg.findChild<QRadioButton *>(QStringLiteral("settingsUrlLinkRaw"));
        auto *linkViewer = dlg.findChild<QRadioButton *>(QStringLiteral("settingsUrlLinkViewer"));
        const bool settingsUi = shareFolder && sharePer && linkRaw && linkViewer &&
                                shareFolder->isChecked() && linkRaw->isChecked();
        if (settingsUi)
        {
            linkViewer->click();
            for (int i = 0; i < 4; ++i)
                app.processEvents();
        }
        const bool settingsSaved = urlshare::loadSettings().linkStyle == urlshare::LinkViewer;

        // 面板卡片：生成 / 直链 / 查看页 / 复制 / 撤销
        auto *urlPanel = w.findChild<UrlPanel *>();
        bool cardOk = false, genOk = false, copyOk = false, styleOk = false, revokeOk = false;
        bool indexUrlOk = false, compactCard = false;
        QLabel *hintLbl = nullptr;
        if (urlPanel && fs)
        {
            urlPanel->setFolderContext(root, whiteList);
            for (int i = 0; i < 4; ++i)
                app.processEvents();
            auto *card = urlPanel->findChild<QFrame *>(QStringLiteral("urlFolderCard"));
            cardOk = card && !card->isHidden();
            auto *titleLbl =
                card ? card->findChild<QLabel *>(QStringLiteral("urlFolderTitle")) : nullptr;
            auto *metaLbl =
                card ? card->findChild<QLabel *>(QStringLiteral("urlFolderMeta")) : nullptr;
            hintLbl = card ? card->findChild<QLabel *>(QStringLiteral("urlDetailMeta")) : nullptr;
            compactCard =
                titleLbl && metaLbl && hintLbl && titleLbl->wordWrap() &&
                !titleLbl->text().contains(QStringLiteral("剩")) &&
                metaLbl->text().contains(QStringLiteral("张")) &&
                hintLbl->text() ==
                    QStringLiteral("\u67e5\u770b\u6a21\u5f0f \u00b7 \u5e26\u4ee4\u724c") &&
                !hintLbl->toolTip().isEmpty();
            auto *genBtn = urlPanel->findChild<QPushButton *>(QStringLiteral("urlFolderGenBtn"));
            auto *edit = urlPanel->findChild<QLineEdit *>(QStringLiteral("urlFolderEdit"));
            auto *copyBtn = urlPanel->findChild<QPushButton *>(QStringLiteral("urlFolderCopy"));
            auto *revokeBtn =
                urlPanel->findChild<QPushButton *>(QStringLiteral("urlFolderRevokeBtn"));
            if (genBtn && edit && copyBtn && revokeBtn)
            {
                genBtn->click();
                for (int i = 0; i < 6; ++i)
                    app.processEvents();
                const urlshare::FolderShare *current = nullptr;
                for (urlshare::FolderShare *c : svc.folderShares())
                    if (urlshare::ShareService::isActiveFolder(c, svc.nowMs()))
                    {
                        current = c;
                        break;
                    }
                genOk = current && current->token != fs->token &&
                        edit->text().contains(QStringLiteral("/f/") + current->token +
                                              QStringLiteral("/view/"));
                indexUrlOk =
                    current && urlPanel->folderIndexUrl() == svc.folderIndexUrlFor(current->token);
                QApplication::clipboard()->clear();
                copyBtn->click();
                copyOk = QApplication::clipboard()->text() == edit->text() &&
                         edit->text().startsWith(QStringLiteral("http://"));
                // 切回直链模式：地址应变成无令牌的 <基地址>/a.png，目录页变为 <基地址>/
                urlshare::Settings us = urlshare::loadSettings();
                us.linkStyle = urlshare::LinkRaw;
                urlshare::saveSettings(us);
                urlPanel->refreshFromSettings();
                styleOk = current &&
                          edit->text() == svc.folderDirectIndexUrl() + QStringLiteral("a.png") &&
                          !edit->text().contains(QStringLiteral("/f/"));
                compactCard =
                    compactCard && hintLbl &&
                    hintLbl->text() ==
                        QStringLiteral("\u76f4\u94fe\u6a21\u5f0f \u00b7 \u65e0\u4ee4\u724c") &&
                    hintLbl->toolTip().contains(QStringLiteral("\u76ee\u5f55\u9875"));
                if (QTabWidget *tabs = w.findChild<QTabWidget *>(QStringLiteral("dockTabs")))
                    tabs->setCurrentWidget(urlPanel);
                for (int i = 0; i < 4; ++i)
                    app.processEvents();
                w.grab().save(QDir(outDir).filePath(QStringLiteral("ui_url_panel_generated.png")));
                indexUrlOk = indexUrlOk && current &&
                             urlPanel->folderIndexUrl() == svc.folderDirectIndexUrl() &&
                             urlPanel->folderIndexUrl() != svc.folderIndexUrlFor(current->token);
                revokeBtn->click();
                for (int i = 0; i < 4; ++i)
                    app.processEvents();
                revokeOk = !revokeBtn->isVisible();
            }
        }
        // 撤销后应返回 410
        const bool revoked410 =
            fs && httpGet(QStringLiteral("/f/%1/raw/a.png").arg(token), &code, &body, &ctype) &&
            code == 410;
        const bool directRevoked404 =
            fs && httpGet(QStringLiteral("/a.png"), &code, &body, &ctype) && code == 404;
        const bool oldStillBlocked =
            oldFs && httpGet(QStringLiteral("/old_only.png"), &code, &body, &ctype) && code == 404;

        const bool ok = created && rawRoot && rawSub && rawCn && viewPage && indexPage &&
                        traversalBlocked && missingBlocked && notListedBlocked && directRoot &&
                        directSub && directCn && directIndex && viewIndex && directTraversal &&
                        oldExcluded && settingsUi && settingsSaved && cardOk && compactCard &&
                        genOk && copyOk && styleOk && indexUrlOk && revokeOk && revoked410 &&
                        directRevoked404 && oldStillBlocked;
        out << (ok ? "folder url share ok" : "FOLDER URL SHARE FAILED") << " created=" << created
            << " rawRoot=" << rawRoot << " rawSub=" << rawSub << " rawCn=" << rawCn
            << " view=" << viewPage << " index=" << indexPage << " traverse=" << traversalBlocked
            << " missing=" << missingBlocked << " notListed=" << notListedBlocked
            << " directRoot=" << directRoot << " directSub=" << directSub
            << " directCn=" << directCn << " directIndex=" << directIndex
            << " viewIndex=" << viewIndex << " directTraverse=" << directTraversal
            << " oldExcluded=" << oldExcluded << " settingsUi=" << settingsUi
            << " settingsSaved=" << settingsSaved << " card=" << cardOk
            << " compact=" << compactCard << " gen=" << genOk << " copy=" << copyOk
            << " style=" << styleOk << " indexUrl=" << indexUrlOk << " revoke=" << revokeOk
            << " revoked410=" << revoked410 << " direct404=" << directRevoked404
            << " old404=" << oldStillBlocked << "\n";
        out.flush();

        QDir(root).removeRecursively();
        QDir(oldRoot).removeRecursively();
        auto restore = [&](const QString &key, const QVariant &v)
        {
            if (v.isValid())
                st.setValue(key, v);
            else
                st.remove(key);
        };
        restore(QStringLiteral("urlshare/shareMode"), shareModeBackup);
        restore(QStringLiteral("urlshare/linkStyle"), linkStyleBackup);
        restore(QStringLiteral("urlshare/serviceEnabled"), svcBackup);
        restore(QStringLiteral("urlshare/firstConfirmDone"), firstConfirmBackup);
        restore(QStringLiteral("urlshare/remember"), rememberBackup);
        restore(QStringLiteral("urlshare/port"), portBackup);
        restore(QStringLiteral("urlshare/publicBase"), publicBaseBackup);
        if (urlPanel)
            urlPanel->refreshFromSettings();
        svc.reloadConfig();
    }

    out << "done\n";
    // 托盘场景下 w.close() 已经验证过叉号行为（藏起来），这里再点一下反而会重新藏，
    // 所以只在没有托盘的平台用按钮关闭
    if (closeBtn && !trayRan)
        closeBtn->click();
    return 0;
}
