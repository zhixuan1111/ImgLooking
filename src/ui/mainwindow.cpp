#include "mainwindow.h"

#include "canvas.h"
#include "dialogs/convertdialog.h"
#include "dialogs/framelessdialog.h"
#include "dialogs/lantoast.h"
#include "dialogs/lantransferdialog.h"
#include "dialogs/screenshot.h"
#include "dialogs/settingsdialog.h"
#include "dialogs/yuvdialog.h"
#include "dialogs/binviewerdialog.h"
#include "filmstrip.h"
#include "icons.h"
#include "imageloader.h"
#include "panels.h"
#include "theme.h"
#include "widgets/airesultcard.h"
#include "widgets/urlpanel.h"

#include "core/ai.h"
#include "core/ai_session.h"
#include "core/clipboard.h"
#include "core/lanshare/service.h"
#include "core/mermaid.h"
#include "core/version.h"
#include "core/yuv.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QCloseEvent>
#include <QDialog>
#include <QDockWidget>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHash>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMimeData>
#include <QMoveEvent>
#include <QMovie>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QScreen>
#include <QSplitter>
#include <QStatusBar>
#include <QSystemTrayIcon>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QWindow>
#include <QUrl>
#include <QVBoxLayout>
#include <QSignalBlocker>
#include <QProcess>
#include <QStandardPaths>

#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string>
#endif

namespace
{

#ifdef Q_OS_WIN
// 边缘命中 → Qt 边（供光标与拖拽共用）
static Qt::Edges resizeEdgesFromHit(int hit)
{
    switch (hit)
    {
    case HTLEFT:
        return Qt::LeftEdge;
    case HTRIGHT:
        return Qt::RightEdge;
    case HTTOP:
        return Qt::TopEdge;
    case HTBOTTOM:
        return Qt::BottomEdge;
    case HTTOPLEFT:
        return Qt::TopEdge | Qt::LeftEdge;
    case HTTOPRIGHT:
        return Qt::TopEdge | Qt::RightEdge;
    case HTBOTTOMLEFT:
        return Qt::BottomEdge | Qt::LeftEdge;
    case HTBOTTOMRIGHT:
        return Qt::BottomEdge | Qt::RightEdge;
    default:
        return {};
    }
}

// 边缘命中 → 系统拉伸光标资源（当前工程是 ANSI 构建，IDC_* 为 MAKEINTRESOURCEA）
static LPCSTR resizeCursorId(WPARAM hit)
{
    const Qt::Edges e = resizeEdgesFromHit(static_cast<int>(hit));
    if (e == (Qt::LeftEdge | Qt::TopEdge) || e == (Qt::RightEdge | Qt::BottomEdge))
        return IDC_SIZENWSE;
    if (e == (Qt::RightEdge | Qt::TopEdge) || e == (Qt::LeftEdge | Qt::BottomEdge))
        return IDC_SIZENESW;
    if (e == Qt::LeftEdge || e == Qt::RightEdge)
        return IDC_SIZEWE;
    if (e == Qt::TopEdge || e == Qt::BottomEdge)
        return IDC_SIZENS;
    return nullptr;
}

// Qt 在窗口过程内部消费 WM_SETCURSOR，按鼠标下的控件光标（画布 OpenHand、
// 按钮 PointingHand）设置光标，QWidget::nativeEvent 和 QAbstractNativeEventFilter
// 都收不到该消息。所以在 Qt 窗口过程前挂一层子类，边缘命中时直接给出系统拉伸光标。
QHash<HWND, WNDPROC> &mainWindowWndProcs()
{
    static QHash<HWND, WNDPROC> map;
    return map;
}

QHash<HWND, MainWindow *> &mainWindowInstances()
{
    static QHash<HWND, MainWindow *> map;
    return map;
}

static LRESULT CALLBACK mainWindowSubProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_SETCURSOR)
    {
        if (LPCSTR id = resizeCursorId(LOWORD(lParam)))
        {
            ::SetCursor(::LoadCursorA(nullptr, id));
            return TRUE; // 不再交给 Qt：否则会被控件光标覆盖
        }
    }
    // WM_NCHITTEST 交还边缘命中后，按下会变成 WM_NCLBUTTONDOWN，
    // Qt 的 MouseButtonPress → startSystemResize 路径收不到；这里直接触发。
    if (msg == WM_NCLBUTTONDOWN && resizeEdgesFromHit(static_cast<int>(wParam)) != Qt::Edges())
    {
        if (MainWindow *w = mainWindowInstances().value(hwnd))
        {
            w->startResizeFromNcHit(static_cast<int>(wParam));
            return 0;
        }
    }
    WNDPROC orig = mainWindowWndProcs().value(hwnd, nullptr);
    if (msg == WM_NCDESTROY)
    {
        if (orig)
            ::SetWindowLongPtr(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(orig));
        mainWindowWndProcs().remove(hwnd);
        mainWindowInstances().remove(hwnd);
    }
    return orig ? ::CallWindowProc(orig, hwnd, msg, wParam, lParam)
                : ::DefWindowProc(hwnd, msg, wParam, lParam);
}
#endif

QString humanSize(qint64 bytes)
{
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    if (bytes < qint64(1024) * 1024 * 1024)
        return QStringLiteral("%1 MB").arg(bytes / 1024.0 / 1024.0, 0, 'f', 2);
    return QStringLiteral("%1 GB").arg(bytes / 1024.0 / 1024.0 / 1024.0, 0, 'f', 2);
}

// 当前文件所在文件夹的名字：窗口标题 / 状态栏用它区分多个窗口
QString folderLabelFor(const QString &path)
{
    const QFileInfo fi(path);
    const QDir dir = fi.isDir() ? QDir(fi.absoluteFilePath()) : fi.dir();
    QString name = dir.dirName();
    if (name.isEmpty())
    { // 根目录（C:/ 之类）没有 dirName，退回完整路径
        name = QDir::toNativeSeparators(dir.absolutePath());
        while (name.size() > 1 &&
               (name.endsWith(QLatin1Char('/')) || name.endsWith(QLatin1Char('\\'))))
            name.chop(1);
    }
    return name;
}

// 悬停像素的 YUV 值（BT.601 Limited，视频标准）
struct YuvPixel
{
    int y, u, v;
};

YuvPixel rgbToYuv601Limited(const QColor &c)
{
    const double r = c.redF(), g = c.greenF(), b = c.blueF();
    const int y = qRound(16 + 65.481 * r + 128.553 * g + 24.966 * b);
    const int u = qRound(128 - 37.797 * r - 74.203 * g + 112.0 * b);
    const int v = qRound(128 + 112.0 * r - 93.786 * g - 18.214 * b);
    return {qBound(16, y, 235), qBound(16, u, 240), qBound(16, v, 240)};
}

// 当前文档是纯矢量源（Mermaid 源码 / SVG 文本）时，导出 SVG 应该复制矢量，
// 而不是把画布上的位图塞进 SVG（那等于把线稿变成图片，放大就糊）
bool copyVectorSource(const QString &src, const QString &dst, QString *error)
{
    QString vectorFile;
    if (mermaid::isMermaidPath(src))
    {
        if (!mermaid::renderVector(src, &vectorFile, error))
            return false;
    }
    else if (QFileInfo(src).suffix().compare(QLatin1String("svg"), Qt::CaseInsensitive) == 0)
    {
        vectorFile = src;
    }
    else
    {
        if (error)
            *error = QStringLiteral("源文件不是矢量图");
        return false;
    }
    QFile::remove(dst);
    if (!QFile::copy(vectorFile, dst))
    {
        if (error)
            *error = QStringLiteral("无法写入目标文件");
        return false;
    }
    return true;
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent), m_settings(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"))
{
    setWindowIcon(QIcon(QStringLiteral(":/app.ico")));
    setWindowTitle(QStringLiteral("ImgLooking"));
    resize(1220, 800);
    setAcceptDrops(true);
    setAttribute(Qt::WA_DeleteOnClose, false);
    setupFramelessChrome();

    m_canvas = new Canvas(this);
    m_film = new FilmStrip(this);
    // 缩略图条高度可拖拽调节：上下限给足余量，QSplitter 的分隔条负责拖动
    m_film->setMinimumHeight(72);
    m_film->setMaximumHeight(360);

    m_splitter = new QSplitter(Qt::Vertical, this);
    m_splitter->addWidget(m_canvas);
    m_splitter->addWidget(m_film);
    m_splitter->setStretchFactor(0, 1);
    m_splitter->setStretchFactor(1, 0);
    m_splitter->setCollapsible(0, false);
    m_splitter->setCollapsible(1, false); // 缩略图条不能被拖没
    m_splitter->setSizes({680, 112});
    setCentralWidget(m_splitter);

    // AI 识图 / 翻译：一份状态源 + 两个视图（画布浮层卡 / 右侧工作台）。
    // 浮层卡是画布的子控件，不参与布局，出现与消失都不会改变画布几何
    m_aiSession = new ai::Session(this);
    m_aiCard = new AiResultCard(m_aiSession, m_canvas);
    connect(m_aiCard, &AiResultCard::expandRequested, this,
            [this]()
            {
                showAiPanel();
                m_aiCard->dismiss();
            });
    connect(m_aiCard, &AiResultCard::settingsRequested, this, &MainWindow::showSettings);
    connect(m_aiSession, &ai::Session::notice, this,
            [this](const QString &text, int timeout) { showStatus(text, timeout); });

    createActions();
    createMenus();
    makeWindowButtons(); // 窗口按钮放菜单栏右端（窗口右上角）
    createToolBar();
    createDocks();
    createStatusBar();
    setupTray();     // 托盘要在界面就绪后建，构造末尾的几何恢复才不会把它带偏
    setupLanShare(); // 局域网传图：连服务信号（面板与提示条懒创建）

    connect(m_canvas, &Canvas::zoomChanged, this, &MainWindow::onZoomChanged);
    connect(m_canvas, &Canvas::navRequested, this,
            [this](int delta)
            {
                if (delta < 0)
                    prevImage();
                else
                    nextImage();
            });
    connect(m_canvas, &Canvas::pixelHovered, this, &MainWindow::onPixelHovered);
    connect(m_canvas, &Canvas::relativeHovered, this, &MainWindow::onRelativeHovered);
    connect(m_canvas, &Canvas::pixelPicked, this, &MainWindow::onPixelPicked);
    connect(m_film, &FilmStrip::fileActivated, this, &MainWindow::onFilmActivated);
    connect(m_canvas, &Canvas::contextMenuRequested, this, &MainWindow::showCanvasMenu);
    connect(m_film, &FilmStrip::itemContextMenuRequested, this, &MainWindow::showFilmMenu);
    connect(theme::notifier(), &theme::Notifier::changed, m_canvas,
            [this]() { m_canvas->update(); });
    // 深色画布下 mermaid 自动改用 dark 主题（默认主题的深灰文字/连线看不清）
    mermaid::setDarkTheme(theme::mode() == theme::Mode::Dark);
    connect(theme::notifier(), &theme::Notifier::changed, this,
            [this]() { mermaid::setDarkTheme(theme::mode() == theme::Mode::Dark); });
    connect(ImageLoader::instance(), &ImageLoader::finished, this, &MainWindow::onLoadFinished);

    // 启动后台清理：只删 3 天前的粘贴残留。窗口显示 3 秒后才执行，
    // 遍历一次临时目录是毫秒级操作，启动路径上零开销
    QTimer::singleShot(3000, this, [] { clipboard::cleanupTempFiles(3); });

    m_lastDir = m_settings.value(QStringLiteral("last/dir")).toString();
    m_folderMaxImages = m_settings.value(QStringLiteral("folder/maxImages"), 5000).toInt();
    rebuildRecentMenu();

    const QByteArray geo = m_settings.value(QStringLiteral("window/geometry")).toByteArray();
    if (!geo.isEmpty())
        restoreGeometry(geo);
    const QByteArray state = m_settings.value(QStringLiteral("window/state")).toByteArray();
    if (!state.isEmpty())
        restoreState(state);
    // 恢复上次拖拽出的缩略图条高度（窗口布局完成后再设，QSplitter 才接受）
    const int filmH = m_settings.value(QStringLiteral("ui/filmHeight"), 112).toInt();
    if (filmH >= 72 && filmH <= 360)
    {
        QTimer::singleShot(0, this,
                           [this, filmH]
                           {
                               const int total = qMax(200, m_splitter->height());
                               m_splitter->setSizes({qMax(120, total - filmH), filmH});
                           });
    }
    // restoreGeometry 会留下脏的窗口状态缓存，导致无边框窗口第一次
    // showMaximized() 无效；这里显式归零一次。Qt 5.15 实测有效。
    setWindowState(Qt::WindowNoState);

    // 恢复工具栏 / 缩略图条的显示状态
    m_actBar->setChecked(m_settings.value(QStringLiteral("ui/toolbar"), true).toBool());
    m_toolBar->setVisible(m_actBar->isChecked());
    m_actFilmBar->setChecked(m_settings.value(QStringLiteral("ui/filmstrip"), true).toBool());
    m_film->setVisible(m_actFilmBar->isChecked());

    // 恢复上次的置顶状态（窗口还没显示，原生设置不会有闪烁）
    if (m_settings.value(QStringLiteral("ui/alwaysOnTop"), false).toBool())
    {
        m_alwaysOnTop = true;
        applyTopMost(true);
        if (m_actPin)
        {
            QSignalBlocker blocker(m_actPin);
            m_actPin->setChecked(true);
        }
        if (m_btnPin)
        {
            QSignalBlocker blocker(m_btnPin);
            m_btnPin->setChecked(true);
        }
    }

    // 恢复上次 YUV 参数，作为下次的默认值
    if (m_settings.contains(QStringLiteral("yuv/fmt")))
    {
        m_yuvSpec.width = m_settings.value(QStringLiteral("yuv/w"), 1920).toInt();
        m_yuvSpec.height = m_settings.value(QStringLiteral("yuv/h"), 1080).toInt();
        m_yuvSpec.fmt =
            m_settings.value(QStringLiteral("yuv/fmt"), QStringLiteral("I420")).toString();
        m_yuvSpec.matrix =
            m_settings.value(QStringLiteral("yuv/matrix"), QStringLiteral("auto")).toString();
        m_yuvSpec.fullRange = m_settings.value(QStringLiteral("yuv/range"), 0).toInt() == 1;
        m_yuvSpec.isRgb = m_settings.value(QStringLiteral("yuv/isRgb"), 0).toInt() == 1;
        m_hasYuvSpec = true;
    }

    refreshActions();
    showStatus(QStringLiteral("就绪"), 2500);
}

MainWindow::~MainWindow()
{
    stopMovie();
}

void MainWindow::createActions()
{
    auto mk = [this](const QString &text, const QString &icon, const QKeySequence &key,
                     void (MainWindow::*slot)(), const QString &statusTip = QString())
    {
        auto *a = new QAction(icons::get(icon), text, this);
        a->setProperty("iconName", icon);
        if (!key.isEmpty())
            a->setShortcut(key);
        if (!statusTip.isEmpty())
            a->setStatusTip(statusTip);
        connect(a, &QAction::triggered, this, slot);
        return a;
    };

    m_actPrev = mk(QStringLiteral("上一张"), QStringLiteral("prev"), QKeySequence(Qt::Key_Left),
                   &MainWindow::prevImage);
    m_actNext = mk(QStringLiteral("下一张"), QStringLiteral("next"), QKeySequence(Qt::Key_Right),
                   &MainWindow::nextImage);
    m_actFit = mk(QStringLiteral("适应窗口"), QStringLiteral("fit"), QKeySequence(Qt::Key_0),
                  &MainWindow::fitImage);
    m_actActual = mk(QStringLiteral("实际大小"), QStringLiteral("actual"), QKeySequence(Qt::Key_1),
                     &MainWindow::actualSize);
    m_actZoomIn = new QAction(icons::get(QStringLiteral("zoom_in")), QStringLiteral("放大"), this);
    m_actZoomIn->setProperty("iconName", QStringLiteral("zoom_in"));
    m_actZoomIn->setShortcut(QKeySequence(QStringLiteral("Ctrl+=")));
    connect(m_actZoomIn, &QAction::triggered, this, [this]() { m_canvas->zoomBy(1.25); });

    m_actZoomOut =
        new QAction(icons::get(QStringLiteral("zoom_out")), QStringLiteral("缩小"), this);
    m_actZoomOut->setProperty("iconName", QStringLiteral("zoom_out"));
    m_actZoomOut->setShortcut(QKeySequence(QStringLiteral("Ctrl+-")));
    connect(m_actZoomOut, &QAction::triggered, this, [this]() { m_canvas->zoomBy(0.8); });

    m_actFullScreen = mk(QStringLiteral("全屏"), QStringLiteral("fullscreen"),
                         QKeySequence(Qt::Key_F11), &MainWindow::toggleFullScreen);
    // 窗口置顶：窗口级开关，和全屏同类，放在工具栏最右端（远离关闭按钮，防误点）
    m_actPin = new QAction(icons::get(QStringLiteral("pin")), QStringLiteral("窗口置顶"), this);
    m_actPin->setProperty("iconName", QStringLiteral("pin"));
    m_actPin->setCheckable(true);
    m_actPin->setToolTip(QStringLiteral("窗口置顶：始终显示在其他窗口前面"));
    m_actPin->setStatusTip(QStringLiteral("让窗口始终显示在最前面"));
    m_actPin->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+P")));
    connect(m_actPin, &QAction::toggled, this, &MainWindow::setAlwaysOnTop);

    // 工具栏 / 缩略图条：可折叠，状态记忆在 QSettings
    m_actBar = new QAction(QStringLiteral("显示工具栏"), this);
    m_actBar->setCheckable(true);
    m_actBar->setChecked(true);
    m_actBar->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+T")));
    m_actBar->setStatusTip(QStringLiteral("显示 / 隐藏顶部工具栏（Ctrl+Shift+T）"));
    connect(m_actBar, &QAction::toggled, this,
            [this](bool on)
            {
                m_toolBar->setVisible(on);
                m_settings.setValue(QStringLiteral("ui/toolbar"), on);
            });

    m_actFilmBar = new QAction(QStringLiteral("显示缩略图条"), this);
    m_actFilmBar->setCheckable(true);
    m_actFilmBar->setChecked(true);
    m_actFilmBar->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+F")));
    m_actFilmBar->setStatusTip(QStringLiteral("显示 / 隐藏底部缩略图条（Ctrl+Shift+F）"));
    connect(m_actFilmBar, &QAction::toggled, this,
            [this](bool on)
            {
                m_film->setVisible(on);
                m_settings.setValue(QStringLiteral("ui/filmstrip"), on);
            });
    m_actRotL = mk(QStringLiteral("逆时针旋转"), QStringLiteral("rotate_left"),
                   QKeySequence(Qt::Key_L), &MainWindow::rotateLeft);
    m_actRotR = mk(QStringLiteral("顺时针旋转"), QStringLiteral("rotate_right"),
                   QKeySequence(Qt::Key_R), &MainWindow::rotateRight);
    m_actFlipH = mk(QStringLiteral("水平翻转"), QStringLiteral("flip_h"), QKeySequence(Qt::Key_H),
                    &MainWindow::flipHorizontal);
    m_actFlipV = mk(QStringLiteral("垂直翻转"), QStringLiteral("flip_v"), QKeySequence(Qt::Key_V),
                    &MainWindow::flipVertical);
    m_actSave = mk(QStringLiteral("保存为…"), QStringLiteral("save"), QKeySequence::Save,
                   &MainWindow::saveAs);
    m_actCopy = mk(QStringLiteral("复制图像"), QStringLiteral("save"), QKeySequence::Copy,
                   &MainWindow::copyImage);
    // 粘贴：剪贴板里是一段 Mermaid / SVG 代码（或一张图）时，直接当临时图显示，
    // 看完可另存为 / 格式转换。Ctrl+V 是系统惯例，不用记新快捷键
    m_actPaste =
        new QAction(icons::get(QStringLiteral("paste")), QStringLiteral("粘贴为图片"), this);
    m_actPaste->setProperty("iconName", QStringLiteral("paste"));
    m_actPaste->setShortcut(QKeySequence::Paste);
    m_actPaste->setStatusTip(QStringLiteral(
        "把剪贴板里的 Mermaid / SVG 代码（或图片）显示出来，可直接另存为或格式转换"));
    connect(m_actPaste, &QAction::triggered, this, &MainWindow::pasteFromClipboard);

    // 移除当前粘贴的临时图：Delete 快捷键只在画布 / 缩略图条聚焦时生效，
    // 且仅当当前图来自剪贴板临时目录（refreshActions 里控制 enabled），
    // 浏览真实文件时按 Delete 不会误删任何东西
    m_actRemove = new QAction(QStringLiteral("移除此临时图"), this);
    m_actRemove->setShortcut(QKeySequence(Qt::Key_Delete));
    m_actRemove->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_actRemove->setStatusTip(QStringLiteral("删除这张粘贴出来的临时文件，并跳到相邻的图"));
    m_actRemove->setEnabled(false);
    connect(m_actRemove, &QAction::triggered, this, &MainWindow::removePasteImage);
    m_canvas->addAction(m_actRemove);
    m_film->addAction(m_actRemove);

    // 「移除」：只从本次会话的图片列表里拿掉，文件留在磁盘上（右键菜单）
    m_actRemoveFromView = new QAction(QStringLiteral("移除"), this);
    m_actRemoveFromView->setStatusTip(QStringLiteral("从缩略图列表移除当前图片，不删除文件"));
    m_actRemoveFromView->setEnabled(false);
    connect(m_actRemoveFromView, &QAction::triggered, this, &MainWindow::removeFromView);

    // 「删除」：把当前图的磁盘文件删掉，带二次确认（右键菜单）
    m_actDeleteFile = new QAction(QStringLiteral("删除"), this);
    m_actDeleteFile->setStatusTip(QStringLiteral("删除磁盘上的文件（不可恢复）"));
    m_actDeleteFile->setEnabled(false);
    connect(m_actDeleteFile, &QAction::triggered, this, &MainWindow::deleteFromDisk);

    // 在资源管理器中定位当前文件；临时图也会打开它的临时目录
    m_actReveal = new QAction(icons::get(QStringLiteral("folder")),
                              QStringLiteral("在资源管理器中显示"), this);
    m_actReveal->setProperty("iconName", QStringLiteral("folder"));
    m_actReveal->setStatusTip(QStringLiteral("打开文件所在文件夹并选中该文件"));
    m_actReveal->setEnabled(false);
    connect(m_actReveal, &QAction::triggered, this, &MainWindow::revealInExplorer);
    m_actConvert = mk(QStringLiteral("格式转换…"), QStringLiteral("convert"),
                      QKeySequence(QStringLiteral("Ctrl+T")), &MainWindow::showConvert);
    m_actHex = mk(QStringLiteral("二进制查看…"), QStringLiteral("binary"),
                  QKeySequence(QStringLiteral("Ctrl+Shift+H")), &MainWindow::openHexViewer);
    m_actHex->setEnabled(false);

    // AI 识图 / 翻译：工具栏按钮 + 「AI 处理」菜单 + 画布右键共用
    // （Ctrl+Shift+T 已被「显示工具栏」占用，翻译用 M）
    m_actOcr = mk(QStringLiteral("识别文字"), QStringLiteral("ai"),
                  QKeySequence(QStringLiteral("Ctrl+Shift+R")), &MainWindow::runAiOcr,
                  QStringLiteral("用大模型识别当前图片中的文字，结果显示在右侧 AI 面板"));
    m_actTranslate = mk(QStringLiteral("翻译"), QStringLiteral("ai"),
                        QKeySequence(QStringLiteral("Ctrl+Shift+M")), &MainWindow::runAiTranslate,
                        QStringLiteral("翻译当前图片的文字（已有识别结果直接翻，否则先识别）"));
    m_actOcr->setEnabled(false);
    m_actTranslate->setEnabled(false);
    m_actSettings = mk(QStringLiteral("设置"), QStringLiteral("settings"),
                       QKeySequence(QStringLiteral("Ctrl+,")), &MainWindow::showSettings,
                       QStringLiteral("大模型、外观与窗口、文件关联的分类设置"));

    m_actPicker = new QAction(icons::get(QStringLiteral("picker")), QStringLiteral("取色器"), this);
    m_actPicker->setProperty("iconName", QStringLiteral("picker"));
    m_actPicker->setCheckable(true);
    m_actPicker->setShortcut(QKeySequence(Qt::Key_P));
    connect(m_actPicker, &QAction::toggled, this, &MainWindow::togglePicker);

    m_actGrid = new QAction(icons::get(QStringLiteral("grid")), QStringLiteral("像素网格"), this);
    m_actGrid->setProperty("iconName", QStringLiteral("grid"));
    m_actGrid->setCheckable(true);
    m_actGrid->setShortcut(QKeySequence(Qt::Key_G));
    connect(m_actGrid, &QAction::toggled, this, &MainWindow::toggleGrid);

    m_actPlay = new QAction(icons::get(QStringLiteral("play")), QStringLiteral("播放/暂停"), this);
    m_actPlay->setProperty("iconName", QStringLiteral("play"));
    m_actPlay->setShortcut(QKeySequence(Qt::Key_Space));
    connect(m_actPlay, &QAction::triggered, this, &MainWindow::togglePlay);
}

void MainWindow::createMenus()
{
    m_menuBar = menuBar();
    QMenu *file = menuBar()->addMenu(QStringLiteral("文件"));
    auto *open = new QAction(icons::get(QStringLiteral("folder")), QStringLiteral("打开…"), this);
    open->setProperty("iconName", QStringLiteral("folder"));
    open->setShortcut(QKeySequence::Open);
    connect(open, &QAction::triggered, this, &MainWindow::openFileDialog);
    file->addAction(open);

    auto *openDir = new QAction(QStringLiteral("打开文件夹…"), this);
    openDir->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+O")));
    connect(openDir, &QAction::triggered, this, &MainWindow::openFolderDialog);
    file->addAction(openDir);

    file->addAction(m_actPaste);

    // 默认单实例（重复启动会把请求转给已有窗口）；并排比对时用这个刻意多开
    auto *openNew = new QAction(QStringLiteral("在新窗口打开"), this);
    openNew->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+N")));
    openNew->setStatusTip(QStringLiteral("另起一个窗口打开当前文件夹，用于并排比图"));
    connect(openNew, &QAction::triggered, this, &MainWindow::openInNewWindow);
    file->addAction(openNew);

    m_recentMenu = file->addMenu(QStringLiteral("最近打开"));
    file->addSeparator();
    // 裸数据没有文件头，宽高/格式填错了只能靠这个入口改回来
    m_actYuv = new QAction(QStringLiteral("重置参数…"), this);
    m_actYuv->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+Y")));
    m_actYuv->setStatusTip(QStringLiteral("修改当前裸数据文件的宽高与像素格式，按新参数重新解码"));
    m_actYuv->setEnabled(false);
    connect(m_actYuv, &QAction::triggered, this, &MainWindow::changeYuvSpec);
    file->addAction(m_actYuv);
    file->addSeparator();
    file->addAction(m_actSave);
    file->addAction(m_actCopy);
    file->addAction(m_actReveal);
    file->addSeparator();
    // 桌面背景：放在“文件”里，和“另存为/复制”同属“把当前图输出到别处”
    m_actWallpaper =
        new QAction(icons::get(QStringLiteral("wallpaper")), QStringLiteral("设为桌面背景"), this);
    m_actWallpaper->setProperty("iconName", QStringLiteral("wallpaper"));
    m_actWallpaper->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+W")));
    connect(m_actWallpaper, &QAction::triggered, this, &MainWindow::setAsWallpaper);
    file->addAction(m_actWallpaper);

    m_actWallRestore = new QAction(QStringLiteral("还原桌面背景"), this);
    m_actWallRestore->setEnabled(false);
    connect(m_actWallRestore, &QAction::triggered, this, &MainWindow::restoreWallpaper);
    file->addAction(m_actWallRestore);

    file->addSeparator();
    // 文件关联不再单列入口：设置窗口里有统一一页（避免两处入口）
    // 关闭当前文件/文件夹，回到未打开任何图片的初始状态
    m_actClose = new QAction(QStringLiteral("关闭"), this);
    m_actClose->setShortcut(QKeySequence(QStringLiteral("Ctrl+W")));
    m_actClose->setEnabled(false);
    connect(m_actClose, &QAction::triggered, this, &MainWindow::closeFile);
    file->addAction(m_actClose);

    file->addSeparator();
    // 注意：点叉只是收进托盘，这里必须真的结束进程，否则「退出」会变成藏起来
    m_actQuit = new QAction(QStringLiteral("退出"), this);
    m_actQuit->setShortcut(QKeySequence(QStringLiteral("Ctrl+Q")));
    m_actQuit->setStatusTip(QStringLiteral("彻底退出 ImgLooking（点窗口的叉只会收进系统托盘）"));
    connect(m_actQuit, &QAction::triggered, this, &MainWindow::quitApplication);
    file->addAction(m_actQuit);

    QMenu *view = menuBar()->addMenu(QStringLiteral("查看"));
    m_viewMenu = view;
    view->addAction(m_actPrev);
    view->addAction(m_actNext);
    view->addSeparator();
    view->addAction(m_actFit);
    view->addAction(m_actActual);
    view->addAction(m_actZoomIn);
    view->addAction(m_actZoomOut);
    view->addSeparator();
    view->addAction(m_actBar);
    view->addAction(m_actFilmBar);
    view->addSeparator();
    view->addAction(m_actFullScreen);
    view->addAction(m_actPin);

    QMenu *image = menuBar()->addMenu(QStringLiteral("图像"));
    image->addAction(m_actRotL);
    image->addAction(m_actRotR);
    image->addSeparator();
    image->addAction(m_actFlipH);
    image->addAction(m_actFlipV);

    QMenu *tools = menuBar()->addMenu(QStringLiteral("工具"));
    tools->addAction(m_actPicker);
    tools->addAction(m_actGrid);
    tools->addAction(m_actPlay);
    tools->addSeparator();
    tools->addAction(m_actConvert);
    tools->addAction(m_actHex);
    auto *capture =
        new QAction(icons::get(QStringLiteral("camera")), QStringLiteral("区域截图"), this);
    capture->setProperty("iconName", QStringLiteral("camera"));
    capture->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+A")));
    connect(capture, &QAction::triggered, this, &MainWindow::startCapture);
    tools->addAction(capture);
    tools->addSeparator();
    // AI 处理子菜单：顶部菜单与画布右键共用同一组动作
    m_aiMenu = new QMenu(QStringLiteral("AI 处理"), this);
    m_aiMenu->addAction(m_actOcr);
    m_aiMenu->addAction(m_actTranslate);
    tools->addMenu(m_aiMenu);
    tools->addSeparator();
    m_actLan = new QAction(icons::get(QStringLiteral("lan")), QStringLiteral("局域网传图…"), this);
    m_actLan->setProperty("iconName", QStringLiteral("lan"));
    m_actLan->setStatusTip(QStringLiteral("在同一局域网内收发图片"));
    connect(m_actLan, &QAction::triggered, this, &MainWindow::showLanTransfer);
    tools->addAction(m_actLan);

    // 图片 URL：粘贴 URL 加载 / 把当前图片生成可分享链接，右侧面板承载
    m_actUrl =
        new QAction(icons::get(QStringLiteral("imageurl")), QStringLiteral("图片 URL…"), this);
    m_actUrl->setProperty("iconName", QStringLiteral("imageurl"));
    m_actUrl->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+U")));
    m_actUrl->setStatusTip(QStringLiteral("粘贴图片 URL 加载，或把当前图片生成为可分享链接"));
    connect(m_actUrl, &QAction::triggered, this, &MainWindow::showUrlPanel);
    tools->addAction(m_actUrl);

    // 设置：直接作为菜单栏上的一个动作，单击一次即打开设置窗口
    //（用 QMenu 包一层会变成「先展开菜单，再点菜单项」的两次点击）
    menuBar()->addAction(m_actSettings);
    // 去掉图标：QMenuBar 对带图标的动作只画齿轮，文字「设置」会消失；
    // 顶部一排本来就是纯文字，保持一致更好找。
    // 注意必须连 iconName 属性一起清掉：refreshIcons() 切皮肤时按这个属性
    // 重建图标，只清 icon 会在换肤后又把齿轮画回来（文字被顶掉）。
    m_actSettings->setIcon(QIcon());
    m_actSettings->setProperty("iconName", QVariant());

    QMenu *help = menuBar()->addMenu(QStringLiteral("帮助"));
    auto *keys = new QAction(QStringLiteral("快捷键列表"), this);
    keys->setShortcut(QKeySequence(Qt::Key_F1));
    connect(keys, &QAction::triggered, this, &MainWindow::showShortcuts);
    help->addAction(keys);
    auto *about = new QAction(icons::get(QStringLiteral("info")), QStringLiteral("关于"), this);
    about->setProperty("iconName", QStringLiteral("info"));
    connect(about, &QAction::triggered, this, &MainWindow::showAbout);
    help->addAction(about);

    // Qt 5.15 样式化 QMenu 的宽度计算不计入图标列偏移（实测差 ~8px），
    // 含图标的菜单里最长的纯文字项会和右侧快捷键叠字。给含图标的菜单
    // 垫一点最小宽度兜底，以后文案再变长也不会叠。
    for (QAction *top : menuBar()->actions())
    {
        if (QMenu *m = top->menu())
        {
            widenMenu(m);
            for (QMenu *sub : m->findChildren<QMenu *>())
                widenMenu(sub);
        }
    }
}

// Qt 5.15 样式化 QMenu 的宽度计算不计入图标列偏移（实测差 ~8px），
// 含图标的菜单里最长的纯文字项会和右侧快捷键叠字（如「移除此临时图 Del」）。
// 统一给含图标的菜单垫最小宽度兜底；右键菜单、托盘菜单也走这里。
void MainWindow::widenMenu(QMenu *menu)
{
    for (QAction *a : menu->actions())
    {
        if (!a->icon().isNull())
        {
            menu->setMinimumWidth(menu->sizeHint().width() + 20);
            return;
        }
    }
}

void MainWindow::createToolBar()
{
    auto *bar = addToolBar(QStringLiteral("主工具栏"));
    m_toolBar = bar;
    bar->setMovable(false);
    bar->setIconSize(QSize(20, 20));
    bar->setToolButtonStyle(Qt::ToolButtonIconOnly);

    auto *open = new QAction(icons::get(QStringLiteral("folder")), QStringLiteral("打开"), this);
    open->setProperty("iconName", QStringLiteral("folder"));
    connect(open, &QAction::triggered, this, &MainWindow::openFileDialog);
    auto *capture =
        new QAction(icons::get(QStringLiteral("camera")), QStringLiteral("区域截图"), this);
    capture->setProperty("iconName", QStringLiteral("camera"));
    capture->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+A")));
    connect(capture, &QAction::triggered, this, &MainWindow::startCapture);

    // 按顶部菜单分类归组；设置 → 外观与窗口里可逐个显示/隐藏
    m_toolbarBtns.reserve(24); // 扩容会丢结构里 QString 的 COW 引用，先预留满
    m_toolbarBtns.append(
        {open, QStringLiteral("open"), QStringLiteral("打开"), QStringLiteral("文件")});
    m_toolbarBtns.append({m_actPaste, QStringLiteral("paste"), QStringLiteral("粘贴为图片"),
                          QStringLiteral("文件")});
    m_toolbarBtns.append(
        {m_actPrev, QStringLiteral("prev"), QStringLiteral("上一张"), QStringLiteral("查看")});
    m_toolbarBtns.append(
        {m_actNext, QStringLiteral("next"), QStringLiteral("下一张"), QStringLiteral("查看")});
    m_toolbarBtns.append(
        {m_actFit, QStringLiteral("fit"), QStringLiteral("适应窗口"), QStringLiteral("查看")});
    m_toolbarBtns.append({m_actActual, QStringLiteral("actual"), QStringLiteral("原始大小"),
                          QStringLiteral("查看")});
    m_toolbarBtns.append(
        {m_actZoomIn, QStringLiteral("zoomin"), QStringLiteral("放大"), QStringLiteral("查看")});
    m_toolbarBtns.append(
        {m_actZoomOut, QStringLiteral("zoomout"), QStringLiteral("缩小"), QStringLiteral("查看")});
    m_toolbarBtns.append(
        {m_actRotL, QStringLiteral("rotl"), QStringLiteral("逆时针旋转"), QStringLiteral("图像")});
    m_toolbarBtns.append(
        {m_actRotR, QStringLiteral("rotr"), QStringLiteral("顺时针旋转"), QStringLiteral("图像")});
    m_toolbarBtns.append(
        {m_actFlipH, QStringLiteral("fliph"), QStringLiteral("水平翻转"), QStringLiteral("图像")});
    m_toolbarBtns.append(
        {m_actFlipV, QStringLiteral("flipv"), QStringLiteral("垂直翻转"), QStringLiteral("图像")});
    m_toolbarBtns.append(
        {m_actPicker, QStringLiteral("picker"), QStringLiteral("取色器"), QStringLiteral("工具")});
    m_toolbarBtns.append(
        {m_actGrid, QStringLiteral("grid"), QStringLiteral("像素网格"), QStringLiteral("工具")});
    m_toolbarBtns.append({m_actConvert, QStringLiteral("convert"), QStringLiteral("格式转换"),
                          QStringLiteral("工具")});
    m_toolbarBtns.append(
        {m_actOcr, QStringLiteral("ocr"), QStringLiteral("AI 识图"), QStringLiteral("工具")});
    m_toolbarBtns.append(
        {capture, QStringLiteral("capture"), QStringLiteral("区域截图"), QStringLiteral("工具")});
    m_toolbarBtns.append(
        {m_actHex, QStringLiteral("hex"), QStringLiteral("二进制查看"), QStringLiteral("工具")});
    m_toolbarBtns.append(
        {m_actLan, QStringLiteral("lan"), QStringLiteral("局域网传图"), QStringLiteral("工具")});
    m_toolbarBtns.append({m_actFullScreen, QStringLiteral("fullscreen"), QStringLiteral("全屏"),
                          QStringLiteral("查看")});

    rebuildToolBar();
}

// 按 QSettings 里每个按钮的可见性重建工具栏；不同分类之间画分隔线，
// 与顶部菜单（文件 / 查看 / 图像 / 工具）的分组一一对应
void MainWindow::rebuildToolBar()
{
    if (!m_toolBar)
        return;
    m_toolBar->clear();

    QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
    QString lastCat;
    for (const ToolBtn &b : m_toolbarBtns)
    {
        const bool visible = st.value(QStringLiteral("toolbar/btn/%1").arg(b.id), true).toBool();
        if (!visible)
            continue;
        if (!lastCat.isEmpty() && lastCat != b.cat)
            m_toolBar->addSeparator();
        m_toolBar->addAction(b.act);
        lastCat = b.cat;
    }
}

void MainWindow::createDocks()
{
    m_dock = new QDockWidget(QStringLiteral("工具面板"), this);
    m_dock->setObjectName(QStringLiteral("infoDock"));
    m_dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    m_dock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable |
                        QDockWidget::DockWidgetClosable);
    // 拖出主窗口变成浮动窗口时不要系统边框（否则会出现白色原生窗口框）。
    // 拖动/缩放在 makeDockTitleBar + eventFilter 里自绘处理。
    m_dock->setWindowFlags(m_dock->windowFlags() | Qt::FramelessWindowHint);
    connect(m_dock, &QDockWidget::topLevelChanged, this,
            [this](bool floating)
            {
                if (floating)
                {
                    // Qt 浮动时会重设 Qt::Tool 标志，这里把无边框补回去；
                    // setWindowFlags 会让可见窗口隐藏，随后 show() 恢复
                    m_dock->setWindowFlags(Qt::Tool | Qt::FramelessWindowHint);
                    m_dock->show();
                }
            });

    makeDockTitleBar();

    m_dockTabs = new QTabWidget(m_dock);
    m_dockTabs->setObjectName(QStringLiteral("dockTabs"));
    m_dockTabs->setDocumentMode(true);
    m_dockTabs->tabBar()->hide(); // 四个页签已合并进顶部导航，不再单独占一行
    m_info = new InfoPanel(m_dockTabs);
    m_hist = new HistogramPanel(m_dockTabs);
    m_ai = new AiPanel(m_aiSession, m_dockTabs);
    m_urlPanel = new UrlPanel(m_dockTabs);
    m_dockTabs->addTab(m_info, QStringLiteral("信息"));
    m_dockTabs->addTab(m_hist, QStringLiteral("直方图"));
    m_dockTabs->addTab(m_ai, QStringLiteral("AI"));
    m_dockTabs->addTab(m_urlPanel, QStringLiteral("图片 URL"));
    m_dock->setWidget(m_dockTabs);
    rebuildDockNav();
    connect(m_dockTabs, &QTabWidget::currentChanged, this,
            [this](int idx)
            {
                syncDockNav();
                if (!m_urlPanel)
                    return;
                // 图片 URL 页切走：没有有效链接就自动停掉本机分享端口；切回再自动开
                if (m_dockTabs->widget(idx) == m_urlPanel)
                    m_urlPanel->activate(false);
                else
                    m_urlPanel->deactivate();
            });
    connect(m_dock, &QDockWidget::visibilityChanged, this,
            [this](bool visible)
            {
                if (!m_urlPanel || !m_dockTabs)
                    return;
                if (!visible)
                    m_urlPanel->deactivate();
                else if (m_dockTabs->currentWidget() == m_urlPanel)
                    m_urlPanel->activate(false);
            });
    m_dock->setMinimumWidth(280);
    m_dock->setMinimumHeight(180);
    addDockWidget(Qt::RightDockWidgetArea, m_dock);
    resizeDocks({m_dock}, {340}, Qt::Horizontal);

    // AI 工作台的「设置…」与「浮出」
    connect(m_ai, &AiPanel::settingsRequested, this,
            [this]() { openSettings(PageModel); }); // 面板里的「设置…」直奔大模型页
    connect(m_ai, &AiPanel::floatRequested, this, &MainWindow::floatAiPanel);

    // 图片 URL 面板：加载的临时图并入当前会话（与粘贴图共用缩略图条/删除逻辑），
    // 「设置…」直达设置窗口的「图片 URL」页，提示转给状态栏
    connect(m_urlPanel, &UrlPanel::settingsRequested, this,
            [this]() { openSettings(PageUrlShare); });
    connect(m_urlPanel, &UrlPanel::openImageFileRequested, this, &MainWindow::openFileDialog);
    connect(m_urlPanel, &UrlPanel::openLocalImageRequested, this, &MainWindow::openPath);
    connect(m_urlPanel, &UrlPanel::viewTempImageRequested, this, &MainWindow::openUrlTempImage);
    connect(m_urlPanel, &UrlPanel::forgetTempImageRequested, this, &MainWindow::forgetUrlTempImage);
    connect(m_urlPanel, &UrlPanel::statusMessage, this,
            [this](const QString &text) { showStatus(text, 4000); });

    // 面板被关掉后可以从「查看」菜单再打开（Ctrl+I）
    if (m_viewMenu)
    {
        QAction *toggle = m_dock->toggleViewAction();
        toggle->setText(QStringLiteral("工具面板"));
        toggle->setShortcut(QKeySequence(QStringLiteral("Ctrl+I")));
        // 不再单列「AI 结果工作台」：它打开的就是这个面板的 AI 页，
        // 与上面的开关重复（AI 页本身可从面板 Tab 切过去）
        m_viewMenu->addAction(toggle);
    }
}

void MainWindow::createStatusBar()
{
    m_statusBar = statusBar();
    m_statusBar->setFixedHeight(28);
    statusBar()->layout()->setContentsMargins(0, 0, 0, 0);
    statusBar()->layout()->setSpacing(0);

    m_fileLabel = new QLabel(this);
    m_fileLabel->setProperty("dim", true);
    m_fileLabel->setStyleSheet(QStringLiteral("padding-left:6px;"));
    statusBar()->addWidget(m_fileLabel, 1);

    // 相对坐标：把图像宽、高视为 1，鼠标位置按比例显示——
    // 量比例、对齐构图时比像素坐标更直观
    m_relLabel = new QLabel(this);
    m_relLabel->setProperty("dim", true);
    m_relLabel->setMinimumWidth(120);
    m_relLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_relLabel->setStyleSheet(QStringLiteral("padding-right:10px;"));
    m_relLabel->setToolTip(QStringLiteral("相对坐标：图像宽、高归一化为 1，格式 0.xxx, 0.yyy"));
    statusBar()->addPermanentWidget(m_relLabel);

    m_pixelLabel = new QLabel(this);
    m_pixelLabel->setProperty("dim", true);
    m_pixelLabel->setStyleSheet(QStringLiteral("padding-right:10px;"));
    m_pixelLabel->setMinimumWidth(360);
    m_pixelLabel->setToolTip(QStringLiteral("Y/U/V 按 BT.601 Limited（16-235 / 16-240）换算"));
    statusBar()->addPermanentWidget(m_pixelLabel);

    // 会话内序号：当前这张在已打开图片列表里的位置（12 / 348）
    m_indexLabel = new QLabel(this);
    m_indexLabel->setObjectName(QStringLiteral("statusIndex"));
    m_indexLabel->setProperty("dim", true);
    m_indexLabel->setMinimumWidth(76);
    m_indexLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_indexLabel->setStyleSheet(QStringLiteral("padding-right:10px;"));
    m_indexLabel->setToolTip(QStringLiteral("当前图片在本次会话图片列表中的位置"));
    m_indexLabel->hide();
    statusBar()->addPermanentWidget(m_indexLabel);

    m_zoomLabel = new QLabel(QStringLiteral("100%"), this);
    m_zoomLabel->setMinimumWidth(58);
    m_zoomLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_zoomLabel->setStyleSheet(QStringLiteral("padding-right:8px;"));
    statusBar()->addPermanentWidget(m_zoomLabel);
}

// ---------------------------------------------------------------------------
// 系统托盘：点叉常驻、右键菜单彻底退出
// ---------------------------------------------------------------------------

void MainWindow::setupTray()
{
    // 托盘不可用（远程会话、某些精简桌面、测试用的离屏平台）就退回「点叉即退出」，
    // 否则窗口会藏起来却找不回来
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return;

    m_tray = new QSystemTrayIcon(windowIcon(), this);
    m_tray->setToolTip(QStringLiteral("ImgLooking"));

    m_trayMenu = new QMenu(this);
    m_actTrayShow = m_trayMenu->addAction(QStringLiteral("显示主窗口"));
    connect(m_actTrayShow, &QAction::triggered, this, &MainWindow::showFromTray);
    m_trayMenu->addSeparator();

    // 点叉行为已归入「设置 → 行为」；托盘右键只留常用三项
    auto *settingsAct = m_trayMenu->addAction(QStringLiteral("设置"));
    connect(settingsAct, &QAction::triggered, this, &MainWindow::showSettings);
    m_trayMenu->addSeparator();

    auto *quit = m_trayMenu->addAction(QStringLiteral("彻底退出"));
    connect(quit, &QAction::triggered, this, &MainWindow::quitApplication);
    // 不用 setContextMenu：Windows 上那会走原生 TrackPopupMenu，Qt 侧拿不到
    // 它的弹窗句柄，窗口最小化/移动时没法主动收掉，菜单会孤零零留在屏幕上。
    // 改成右键时自己 popup，普通 QWidget 弹窗，moveEvent / changeEvent 能关
    connect(m_tray, &QSystemTrayIcon::activated, this,
            [this](QSystemTrayIcon::ActivationReason reason)
            {
                // 左键单击 / 双击都当「把窗口叫回来」；右键弹自绘菜单
                if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
                    showFromTray();
                else if (reason == QSystemTrayIcon::Context)
                    m_trayMenu->popup(QCursor::pos());
            });
    // 第一次收进托盘时的气泡提示，点一下就回来
    connect(m_tray, &QSystemTrayIcon::messageClicked, this, &MainWindow::showFromTray);

    m_tray->show();
}

bool MainWindow::closeToTray() const
{
    return m_tray && m_tray->isVisible() &&
           m_settings.value(QStringLiteral("ui/closeToTray"), true).toBool();
}

void MainWindow::applyAutoStart(bool on)
{
    m_settings.setValue(QStringLiteral("behavior/autoStart"), on);
#ifdef Q_OS_WIN
    QSettings run(
        QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
        QSettings::NativeFormat);
    const QString key = QStringLiteral("ImgLooking");
    if (on)
    {
        const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
        run.setValue(key, QStringLiteral("\"%1\"").arg(exe));
    }
    else
        run.remove(key);
    run.sync();
#endif
    showStatus(on ? QStringLiteral("已开启开机自启动") : QStringLiteral("已关闭开机自启动"), 2500);
}

void MainWindow::showFromTray()
{
    if (isMinimized())
        showNormal();
    if (!isVisible())
        show();
    raise();
    activateWindow();
    QApplication::alert(this, 800); // 后台进程抢不到前台时闪一下任务栏
}

void MainWindow::quitApplication()
{
    m_forceQuit = true;
    if (m_tray)
        m_tray->hide(); // 图标先消失，别让用户以为还活着
    close();            // 走正常关闭：保存窗口几何、停动画
    qApp->quit();       // 兜底（万一 close 被别的逻辑吞掉）
}

// ---------------------------------------------------------------------------
// 打开与加载
// ---------------------------------------------------------------------------

void MainWindow::openPath(const QString &path)
{
    const QFileInfo fi(path);
    if (fi.isDir())
    {
        const bool recursive = m_settings.value(QStringLiteral("folder/recursive"), false).toBool();
        m_folderRoot = recursive ? fi.absoluteFilePath() : QString();
        int dirCount = 0;
        bool truncated = false;
        const QStringList files = scanFolderImages(recursive ? m_folderRoot : fi.absoluteFilePath(),
                                                   &dirCount, &truncated);
        if (files.isEmpty())
        {
            m_folderRoot.clear();
            showStatus(recursive ? QStringLiteral("该文件夹及其子文件夹里没有支持的图片")
                                 : QStringLiteral("该文件夹里没有支持的图片"),
                       4000);
            return;
        }
        m_files = files;
        loadFile(files.first(), true);
        QString msg = QStringLiteral("已加载 %1 张").arg(files.size());
        if (recursive && dirCount > 1)
            msg += QStringLiteral(" · 来自 %1 个子文件夹").arg(dirCount);
        if (truncated)
            msg += QStringLiteral(" · 已达上限，仅显示前 %1 张").arg(m_folderMaxImages);
        showStatus(msg, 5000);
        return;
    }
    m_folderRoot.clear(); // 打开单张图片时回到「只看同目录」的邻居列表
    loadFile(fi.absoluteFilePath(), true);
}

void MainWindow::openFileDialog()
{
    const QString filter =
        QStringLiteral("图片 (*.jpg *.jpeg *.png *.gif *.webp *.bmp *.tif *.tiff *.ico *.svg *.ppm "
                       "*.heic *.heif *.hif);;"
                       "裸数据/YUV (*.yuv *.y4m *.raw *.i420 *.nv12 *.yuyv *.uyvy *.yuv420p);;"
                       "裸 RGB (*.rgb *.rgba *.bgr *.bgra *.argb *.abgr "
                       "*.rgb565 *.bgr565 *.rgb555 *.bgr555);;"
                       "H.264/H.265 I 帧 (*.264 *.265 *.h264 *.h265 *.hevc *.iframe);;"
                       "Mermaid 图 (*.mmd *.mermaid);;"
                       "所有文件 (*.*)");
    const QString path =
        QFileDialog::getOpenFileName(this, QStringLiteral("打开图片"), m_lastDir, filter);
    if (!path.isEmpty())
        openPath(path);
}

void MainWindow::openFolderDialog()
{
    const QString dir =
        QFileDialog::getExistingDirectory(this, QStringLiteral("打开文件夹"), m_lastDir);
    if (!dir.isEmpty())
        openPath(dir);
}

// 剪贴板 → 临时图：Mermaid 源码交给内置渲染库、SVG 源码直接走 SVG 管线、
// 纯图片直接落成 PNG。落成文件后走正常打开流程，于是「保存为 / 格式转换 /
// 缩放旋转 / 像素信息」全部照常可用，不用为粘贴单独做一套文档模型。
//
// 每张粘贴按内容哈希单独落一个文件，并累积进 m_pasteFiles —— 于是可以连续粘贴
// 多段代码，在缩略图条里来回切换；同一段代码重复粘贴只会选中已有的那张。
void MainWindow::pasteFromClipboard()
{
    QClipboard *cb = QApplication::clipboard();
    const QString text = cb->text();
    const clipboard::Kind kind = clipboard::detect(text);

    QString suffix;
    QString label;
    QByteArray payload;
    if (kind == clipboard::Kind::Mermaid)
    {
        // 内置渲染库没加载就先说清楚，别让用户对着"打开失败"猜
        if (!mermaid::canRender())
        {
            msgbox::warning(this, QStringLiteral("无法渲染 Mermaid 图"),
                            QStringLiteral("内置 Mermaid 渲染库未加载：安装目录里缺少 "
                                           "<code>merman_ffi.dll</code>。<br><br>"
                                           "请重新解压完整的程序包后再试；不需要安装 Node.js "
                                           "或浏览器。"));
            return;
        }
        const QString type = clipboard::mermaidType(text);
        suffix = QStringLiteral("mmd");
        payload = clipboard::stripFences(text).toUtf8();
        label = type.isEmpty() ? QStringLiteral("Mermaid") : QStringLiteral("Mermaid %1").arg(type);
    }
    else if (kind == clipboard::Kind::Svg)
    {
        suffix = QStringLiteral("svg");
        payload = clipboard::stripFences(text).toUtf8();
        label = QStringLiteral("SVG");
    }
    else
    {
        // 不是代码就看剪贴板里有没有位图（截图、网页图片复制后都是这条路径）
        const QImage img = cb->image();
        if (img.isNull())
        {
            showStatus(QStringLiteral("剪贴板里没有 Mermaid / SVG 代码，也没有图片"), 5000);
            return;
        }
        QBuffer buffer(&payload);
        buffer.open(QIODevice::WriteOnly);
        img.save(&buffer, "PNG");
        buffer.close();
        suffix = QStringLiteral("png");
        label = QStringLiteral("图片");
    }

    QString path;
    QString error;
    if (!clipboard::writeTemp(payload, clipboard::tempFileName(payload, suffix), &path, &error))
    {
        showStatus(QStringLiteral("粘贴失败：%1").arg(error), 6000);
        return;
    }

    if (!m_pasteFiles.contains(path))
        m_pasteFiles.append(path);
    m_pasteLabels.insert(path, label);
    // 只留最近 20 张：逐出即删盘，临时目录不再无限膨胀
    // （文件按内容哈希命名，同一段内容再粘贴时会按需重写，删除无损）
    while (m_pasteFiles.size() > 20)
    {
        const QString evicted = m_pasteFiles.takeFirst();
        m_pasteLabels.remove(evicted);
        m_files.removeAll(evicted);
        if (evicted != path && evicted != m_currentPath)
            QFile::remove(evicted);
    }
    // 粘贴图并入当前会话列表（追加而不是替换）：本地文件与粘贴图共存于缩略图条
    if (!m_files.contains(path))
        m_files.append(path);
    refreshPasteGroup(path);
    loadFile(path, false);

    showStatus(QStringLiteral("已显示 %1 · 共 %2 张粘贴，可用「保存为…」或「格式转换…」导出")
                   .arg(pasteLabelFor(path))
                   .arg(m_pasteFiles.size()),
               6000);
}

// 粘贴图的显示名映射：缩略图条上别显示哈希文件名；多张时带序号（「2 · SVG」）
QHash<QString, QString> MainWindow::pasteDisplayNames() const
{
    QHash<QString, QString> names;
    for (int i = 0; i < m_pasteFiles.size(); ++i)
    {
        const QString base = m_pasteLabels.value(m_pasteFiles.at(i));
        names.insert(m_pasteFiles.at(i), m_pasteFiles.size() > 1
                                             ? QStringLiteral("%1 · %2").arg(i + 1).arg(base)
                                             : base);
    }
    return names;
}

// 按当前会话模式扫描图片：m_folderRoot 非空表示本次来自「打开文件夹（含子文件夹）」，
// 后续无论翻到哪一级子目录、或重扫列表，都仍以同一个根目录为准，列表不会缩水。
QStringList MainWindow::scanFolderImages(const QString &anchorPath, int *dirCount,
                                         bool *truncated) const
{
    if (dirCount)
        *dirCount = 0;
    if (truncated)
        *truncated = false;
    if (!m_folderRoot.isEmpty())
        return listImagesRecursive(m_folderRoot, m_folderMaxImages, dirCount, truncated);
    const QFileInfo fi(anchorPath);
    const QStringList files =
        listImages(fi.isDir() ? QDir(anchorPath).absolutePath() : fi.absolutePath());
    if (dirCount)
        *dirCount = files.isEmpty() ? 0 : 1;
    return files;
}

// 缩略图显示名：粘贴名优先；递归列表里重名的本地文件加相对子目录前缀以免混淆
QHash<QString, QString> MainWindow::displayNamesFor(const QStringList &files) const
{
    QHash<QString, QString> names = pasteDisplayNames();
    if (m_folderRoot.isEmpty())
        return names;
    QHash<QString, int> baseCount;
    for (const QString &p : files)
    {
        if (names.contains(p))
            continue;
        baseCount[QFileInfo(p).fileName()]++;
    }
    const QString rootAbs = QDir::cleanPath(m_folderRoot);
    for (const QString &p : files)
    {
        if (names.contains(p))
            continue;
        const QFileInfo fi(p);
        const QString base = fi.fileName();
        if (baseCount.value(base) > 1)
        {
            const QString dir = QDir::cleanPath(fi.absolutePath());
            QString rel = dir.startsWith(rootAbs + QLatin1Char('/')) ? dir.mid(rootAbs.size() + 1)
                                                                     : fi.dir().dirName();
            if (rel.isEmpty())
                rel = QLatin1String(".");
            names.insert(p, QStringLiteral("%1/%2").arg(rel, base));
        }
    }
    return names;
}

void MainWindow::syncUrlPanelFolder()
{
    if (!m_urlPanel)
        return;
    if (m_currentPath.isEmpty() || !QFileInfo::exists(m_currentPath))
    {
        m_urlPanel->setFolderContext(QString(), QStringList());
        return;
    }
    const QString root =
        m_folderRoot.isEmpty() ? QFileInfo(m_currentPath).absolutePath() : m_folderRoot;
    const QDir rootDir(root);
    QStringList rels;
    for (const QString &p : m_files)
    {
        QString rel = rootDir.relativeFilePath(p).replace(QLatin1Char('\\'), QLatin1Char('/'));
        while (rel.startsWith(QLatin1Char('/')))
            rel.remove(0, 1);
        if (rel.isEmpty() || rel.startsWith(QLatin1String("..")) || QDir::isAbsolutePath(rel))
            continue;
        rels.append(rel);
    }
    m_urlPanel->setFolderContext(root, rels);
}

// 重建缩略图条显示：列表就是 m_files（粘贴图已并入其中，不再单独重建列表），
// 显示名从 m_pasteLabels 派生，本地文件用真实文件名
void MainWindow::refreshPasteGroup(const QString &selectPath)
{
    m_film->setDisplayNames(displayNamesFor(m_files));
    m_film->setFiles(m_files, selectPath);
}

void MainWindow::removePasteImage()
{
    const QString path = m_currentPath;
    // 双保险：入口的显示与快捷键已经挡过一次，执行前再确认一次，
    // 任何真实文件都不可能走到 QFile::remove 这一步
    if (path.isEmpty() || !clipboard::isTempPath(path))
        return;

    const int idx = m_files.indexOf(path);
    m_pendingLoad = 0; // 后台加载回调里 path 不匹配会自动作废
    stopMovie();

    m_pasteFiles.removeAll(path);
    m_pasteLabels.remove(path);
    m_files.removeAll(path);
    const bool removedFromDisk = QFile::remove(path);

    if (m_files.isEmpty())
    {
        // 列表空了（没有任何本地文件与粘贴图）：回到空状态
        closeFile();
        showStatus(removedFromDisk ? QStringLiteral("已移除临时图")
                                   : QStringLiteral("已从列表移除（文件删除失败）"),
                   4000);
        return;
    }

    // 跳到相邻图：优先同位置的后一张，没有就取最后一张
    // （列表里本地文件与粘贴图共存，相邻的可能任一者都正常）
    const QString next = idx < m_files.size() ? m_files.at(idx) : m_files.last();
    refreshPasteGroup(next);
    loadFile(next, false);
    showStatus(removedFromDisk
                   ? QStringLiteral("已移除临时图 · 剩 %1 张粘贴").arg(m_pasteFiles.size())
                   : QStringLiteral("已从列表移除（文件删除失败）"),
               4000);
}

// 从会话列表（m_files / 缩略图条）拿掉一张图并跳到相邻图；
// deleteFromDisk 为 true 时先删磁盘文件（调用方负责二次确认）
void MainWindow::removeFromSession(const QString &path, bool deleteFromDisk)
{
    if (path.isEmpty() || m_files.indexOf(path) < 0)
        return;

    bool removedFromDisk = true;
    if (deleteFromDisk)
    {
        removedFromDisk = QFile::remove(path);
        if (!removedFromDisk)
        {
            // 删除失败（多半是文件被别的程序占用）：列表原样保留
            showStatus(QStringLiteral("文件删除失败（可能被其他程序占用）"), 5000);
            return;
        }
    }

    const int idx = m_files.indexOf(path);
    m_pendingLoad = 0; // 后台加载回调里 path 不匹配会自动作废
    stopMovie();

    m_files.removeAll(path);
    if (clipboard::isTempPath(path))
    {
        m_pasteFiles.removeAll(path);
        m_pasteLabels.remove(path);
    }

    const QString done = deleteFromDisk
                             ? QStringLiteral("已删除 %1").arg(QFileInfo(path).fileName())
                             : QStringLiteral("已从列表移除 %1").arg(QFileInfo(path).fileName());

    if (m_files.isEmpty())
    {
        closeFile();
        showStatus(done, 3000);
        return;
    }

    // 跳到相邻图：优先原位置上的后一张，没有就取最后一张
    const QString next = idx < m_files.size() ? m_files.at(idx) : m_files.last();
    if (m_pasteFiles.isEmpty())
        m_film->setFiles(m_files, next); // 没有粘贴图了，显示名用真实文件名
    else
        refreshPasteGroup(next);
    loadFile(next, false);
    showStatus(done, 3000);
}

// 「移除」：只从本次会话列表里拿掉，文件留在磁盘上。
// 临时粘贴图不走这里（「移除此临时图」连临时文件一起删）
void MainWindow::removeFromView()
{
    const QString path = m_currentPath;
    if (path.isEmpty() || clipboard::isTempPath(path))
        return;
    removeFromSession(path, false);
}

// 「删除」：磁盘文件真的删掉，先弹二次确认
void MainWindow::deleteFromDisk()
{
    const QString path = m_currentPath;
    if (path.isEmpty() || clipboard::isTempPath(path))
        return;
    const bool yes =
        msgbox::confirm(this, QStringLiteral("删除文件"),
                        QStringLiteral("确定要把 <b>%1</b> 从磁盘上删除吗？<br>此操作不可恢复。")
                            .arg(QFileInfo(path).fileName().toHtmlEscaped()));
    if (!yes)
        return;
    removeFromSession(path, true);
}

void MainWindow::revealInExplorer()
{
    if (m_currentPath.isEmpty())
        return;
    // /select, 与路径拼成一个参数传给 explorer，路径含空格也安全
    QProcess::startDetached(QStringLiteral("explorer.exe"),
                            {QStringLiteral("/select,") + QDir::toNativeSeparators(m_currentPath)});
}

// ---------------------------------------------------------------------------
// 右键菜单：画布上作用于当前图，缩略图条上作用于被右键的那张。
// ---------------------------------------------------------------------------
// 局域网传图（docs/lan-transfer-design.md）
// ---------------------------------------------------------------------------

void MainWindow::setupLanShare()
{
    auto *svc = LanShareService::instance();

    // 请求到达：面板开着 → 面板内卡片；否则右下角提示条（带倒计时进度条）
    connect(
        svc, &LanShareService::requestArrived, this,
        [this](const QString &token, const QString &peer,
               const QVector<lanshare::IncomingFile> &files, qint64 total)
        {
            if (m_lanDialog && m_lanDialog->isVisible())
            {
                m_lanDialog->showRequest(token, peer, files, total);
                return;
            }
            m_lanToken = token;
            m_lanPeer = peer;
            m_lanTotal = total;
            m_lanFileNames.clear();
            for (const auto &f : files)
                m_lanFileNames << f.name;
            if (!m_lanToast)
            {
                m_lanToast = new LanToast(nullptr);
                connect(m_lanToast, &LanToast::accepted, this,
                        [this]()
                        {
                            LanShareService::instance()->acceptRequest(m_lanToken);
                            showStatus(QStringLiteral("已接收来自 %1 的图片").arg(m_lanPeer), 4000);
                            // 直接跳到传图面板的接收进度，让用户看到传输过程
                            showLanTransfer();
                            if (m_lanDialog)
                                m_lanDialog->showReceiveProgress(m_lanToken, m_lanPeer,
                                                                 m_lanFileNames.size(), m_lanTotal);
                        });
                connect(m_lanToast, &LanToast::inspectRequested, this,
                        [this]()
                        {
                            const qint64 leftMs =
                                m_lanToast->remainingMs(); // 剩余时间带到面板，不重置
                            m_lanToast->dismiss();
                            showLanTransfer();
                            if (m_lanDialog && !m_lanToken.isEmpty())
                                m_lanDialog->showRequestPending(m_lanToken, m_lanPeer,
                                                                m_lanFileNames, m_lanTotal, leftMs);
                        });
                connect(m_lanToast, &LanToast::autoRejected, this,
                        [this]()
                        {
                            LanShareService::instance()->rejectRequest(m_lanToken);
                            m_lanToken.clear();
                            showStatus(QStringLiteral("已自动拒绝对 %1 的接收请求").arg(m_lanPeer),
                                       4000);
                        });
            }
            m_lanToast->present(peer, files.size(), total);
        });

    // 接收完成：自动打开第一张 + 状态栏提示（错误文案具体化）
    connect(svc, &LanShareService::receiveFinished, this,
            [this](const QString &, int count, const QString &error, const QStringList &saved)
            {
                if (error.isEmpty() && count == 0 && saved.isEmpty())
                    return; // 拒绝请求也会走到这里（0 张），不当作接收完成
                if (error.isEmpty())
                {
                    showStatus(
                        QStringLiteral("已接收 %1 张图片，保存到 %2")
                            .arg(count)
                            .arg(QDir::toNativeSeparators(LanShareService::instance()->saveDir())),
                        8000);
                    if (!saved.isEmpty())
                        openPath(saved.first());
                }
                else
                {
                    showStatus(QStringLiteral("接收失败：%1").arg(error), 8000);
                }
            });

    // 发送结果：状态栏提示（拒绝原因由 sender 映射成友好文案后统一走这里）
    connect(svc, &LanShareService::sendFinished, this,
            [this](int count, const QString &error)
            {
                if (error.isEmpty())
                    showStatus(QStringLiteral("已发送 %1 个文件").arg(count), 6000);
                else
                    showStatus(QStringLiteral("发送失败：%1").arg(error), 8000);
            });
}

void MainWindow::showLanTransfer()
{
    LanShareService::instance()->ensureStarted(); // 打开面板即开始发现设备
    if (!m_lanDialog)
    {
        // 挂在主窗口下：非模态但归属同一任务卡，不在任务栏多出一项
        m_lanDialog = new LanTransferDialog(this);
        connect(m_lanDialog, &LanTransferDialog::currentImageRequested, this,
                [this]()
                {
                    // 无条件回填：没有当前图就清空，防双击设备时发出上一次残留的选择
                    m_lanDialog->setPendingFiles(
                        m_currentPath.isEmpty() ? QStringList() : QStringList{m_currentPath});
                });
        connect(m_lanDialog, &LanTransferDialog::openImagesRequested, this,
                [this]()
                {
                    m_lanDialog->setPendingFiles(m_files); // 当前打开的全部图片
                });
        connect(m_lanDialog, &LanTransferDialog::notice, this,
                [this](const QString &text, int timeout) { showStatus(text, timeout); });
    }
    m_lanDialog->setOpenImageCount(m_files.size());
    m_lanDialog->show();
    m_lanDialog->raise();
    m_lanDialog->activateWindow();
}

// ---------------------------------------------------------------------------
// AI 识图 / 翻译 + 分类设置窗口
// ---------------------------------------------------------------------------

QString MainWindow::currentDisplayName() const
{
    const QString base = QFileInfo(m_currentPath).fileName();
    return m_pasteLabels.value(m_currentPath, base);
}

void MainWindow::showAiPanel()
{
    // 工作台可能正在独立窗口里，也可能被「查看」菜单关掉过：两种都恢复
    if (m_aiFloat && m_aiFloat->isVisible())
    {
        m_aiFloat->raise();
        m_aiFloat->activateWindow();
        return;
    }
    if (m_dock && m_dockTabs && m_ai)
    {
        m_dock->show();
        m_dock->raise();
        m_dockTabs->setCurrentWidget(m_ai);
        syncDockNav();
    }
}

void MainWindow::showUrlPanel()
{
    if (!m_dock || !m_dockTabs || !m_urlPanel)
        return;
    m_dock->show();
    m_dock->raise();
    m_dockTabs->setCurrentWidget(m_urlPanel);
    syncDockNav();
    m_urlPanel->activate(true);
}

// 图片 URL 面板加载完的临时图：并入当前会话列表并显示到主视图。
// 与剪贴板粘贴图走同一套「临时文件」路径，缩小 / 旋转 / 保存为 / 删除都照常可用。
void MainWindow::openUrlTempImage(const QString &path, const QString &label)
{
    if (path.isEmpty() || !QFileInfo::exists(path))
        return;
    const bool wasCurrent = (path == m_currentPath);

    if (!m_pasteFiles.contains(path))
        m_pasteFiles.append(path);
    m_pasteLabels.insert(path, label.isEmpty() ? QStringLiteral("链接图片") : label);
    // 与剪贴板粘贴组同一条上限：只留最近 20 张，逐出即删盘
    while (m_pasteFiles.size() > 20)
    {
        const QString evicted = m_pasteFiles.takeFirst();
        if (evicted == path || evicted == m_currentPath)
            continue;
        m_pasteLabels.remove(evicted);
        m_files.removeAll(evicted);
        QFile::remove(evicted);
    }
    if (!m_files.contains(path))
        m_files.append(path);
    refreshPasteGroup(path);
    if (!wasCurrent || !m_loaded.ok)
        loadFile(path, false);
}

// 图片 URL 面板移除了某张链接图：从会话列表与磁盘清掉它的临时文件
void MainWindow::forgetUrlTempImage(const QString &path)
{
    if (path.isEmpty())
        return;
    m_pasteFiles.removeAll(path);
    m_pasteLabels.remove(path);
    m_files.removeAll(path);
    if (path != m_currentPath)
    {
        QFile::remove(path);
        if (m_currentPath.isEmpty())
            refreshPasteGroup(QString());
        else if (m_files.contains(m_currentPath))
            refreshPasteGroup(m_currentPath);
    }
}

bool MainWindow::aiWorkbenchVisible() const
{
    if (m_aiFloat && m_aiFloat->isVisible())
        return true;
    return m_dock && m_dock->isVisible() && m_dockTabs && m_ai &&
           m_dockTabs->currentWidget() == m_ai;
}

void MainWindow::floatAiPanel()
{
    if (!m_ai || !m_dockTabs)
        return;
    if (!m_aiFloat)
    {
        m_aiFloat = new FramelessDialog(this);
        m_aiFloat->setModal(false); // 看图时还要能继续翻页
        m_aiFloat->setTitleText(QStringLiteral("AI 结果"));
        m_aiFloat->bodyLayout()->setContentsMargins(0, 0, 0, 0);
        m_aiFloat->resize(620, 560);

        auto *dockBtn = new QToolButton(m_aiFloat);
        dockBtn->setText(QStringLiteral("停靠回侧栏"));
        dockBtn->setToolTip(QStringLiteral("把 AI 工作台放回右侧面板"));
        dockBtn->setAutoRaise(true);
        dockBtn->setFocusPolicy(Qt::NoFocus);
        // 插在关闭按钮左边（标题行末尾是关闭按钮）
        QHBoxLayout *titleRow = m_aiFloat->titleLayout();
        titleRow->insertWidget(qMax(0, titleRow->count() - 1), dockBtn);
        connect(dockBtn, &QToolButton::clicked, m_aiFloat, &QDialog::close);
        connect(m_aiFloat, &QDialog::finished, this, &MainWindow::dockAiPanel);
    }

    m_ai->setFloating(true);
    const int idx = m_dockTabs->indexOf(m_ai);
    if (idx >= 0)
        m_dockTabs->removeTab(idx);
    m_aiFloat->bodyLayout()->addWidget(m_ai, 1);
    m_ai->show(); // removeTab 会把页面藏起来，重新挂到窗口上要显式显示

    // 贴主窗口右侧出现，避免挡住画布中心
    const QRect g = frameGeometry();
    m_aiFloat->move(g.right() - m_aiFloat->width() - 24, g.top() + 80);
    syncDockNav();
    m_aiFloat->show();
    m_aiFloat->raise();
    m_aiFloat->activateWindow();
}

void MainWindow::dockAiPanel()
{
    if (!m_ai || !m_dockTabs)
        return;
    if (m_dockTabs->indexOf(m_ai) < 0)
        m_dockTabs->addTab(m_ai, QStringLiteral("AI"));
    m_dockTabs->setCurrentWidget(m_ai);
    m_ai->show();
    m_ai->setFloating(false);
    if (m_dock)
        m_dock->show();
    syncDockNav();
}

void MainWindow::keyPressEvent(QKeyEvent *event)
{
    // Esc 先收结果卡；再与右上角「叉号」一致（按「行为」设置收进托盘或退出）
    if (event->key() == Qt::Key_Escape)
    {
        if (m_aiCard && m_aiCard->isOpen())
        {
            m_aiCard->dismiss();
        }
        else
        {
            close(); // 与 m_btnClose->clicked → QWidget::close 走同一条 closeEvent
        }
        event->accept();
        return;
    }
    QMainWindow::keyPressEvent(event);
}

void MainWindow::syncAiImage()
{
    const QImage img = m_canvas->image();
    if (img.isNull())
        return;
    m_aiSession->setCurrentImage(img, ai::Session::imageKey(m_currentPath, img),
                                 currentDisplayName());
}

void MainWindow::runAiOcr()
{
    if (m_canvas->image().isNull())
    {
        showStatus(QStringLiteral("当前没有图片，无法识别"), 5000);
        return;
    }
    if (!ai::loadConfig().configured())
    {
        showStatus(QStringLiteral("先用「设置 → 大模型」配置接口地址 / 模型 / Key"), 8000);
        openSettings(PageModel); // 直接落在大模型页，省一次点击
        return;
    }
    const QImage img = m_canvas->image();
    m_aiSession->runOcr(img, ai::Session::imageKey(m_currentPath, img), currentDisplayName());
    showAiResultSurface();
}

void MainWindow::runAiTranslate()
{
    if (m_canvas->image().isNull())
    {
        showStatus(QStringLiteral("当前没有图片，无法翻译"), 5000);
        return;
    }
    if (!ai::loadConfig().configured())
    {
        showStatus(QStringLiteral("先用「设置 → 大模型」配置接口地址 / 模型 / Key"), 8000);
        openSettings(PageModel); // 直接落在大模型页，省一次点击
        return;
    }
    const QImage img = m_canvas->image();
    const QString key = ai::Session::imageKey(m_currentPath, img);
    // 有本图的原文就直接翻；否则先识别再自动接翻译
    if (m_aiSession->hasSource() && m_aiSession->belongsToCurrent())
        m_aiSession->runTranslate();
    else
        m_aiSession->runOcrThenTranslate(img, key, currentDisplayName());
    // 关键：工作台已打开时只更新工作台，不能再弹内部浮层卡（否则两层重复显示）
    showAiResultSurface();
}

void MainWindow::showAiResultSurface()
{
    if (!m_aiCard)
        return;
    if (aiWorkbenchVisible())
    {
        // 已有工作面：把结果交给它。浮出窗口只提到前面，不抢焦点
        if (m_aiFloat && m_aiFloat->isVisible())
            m_aiFloat->raise();
        else if (m_dock)
            m_dock->raise();
        return;
    }
    m_aiCard->present();
}

void MainWindow::showSettings()
{
    openSettings(PageBehavior);
}

void MainWindow::openSettings(int page)
{
    SettingsDialog dlg(this);
    dlg.setAppearanceState(
        m_actBar && m_actBar->isChecked(), m_actFilmBar && m_actFilmBar->isChecked(),
        m_actPin && m_actPin->isChecked(),
        m_settings.value(QStringLiteral("ui/closeToTray"), true).toBool(),
        m_settings.value(QStringLiteral("folder/recursive"), false).toBool(), m_folderMaxImages);
    // 工具栏按钮清单交给设置页（id / 名称 / 分类按下标对应）
    QStringList tbIds, tbLabels, tbCats;
    for (const ToolBtn &b : m_toolbarBtns)
    {
        tbIds << b.id;
        tbLabels << b.label;
        tbCats << b.cat;
    }
    dlg.setToolbarButtons(tbIds, tbLabels, tbCats);
    // 外观即改即生效：同步到对应菜单动作（动作的 toggled 处理负责落盘）
    connect(&dlg, &SettingsDialog::themeRequested, this, &MainWindow::applyTheme);
    connect(&dlg, &SettingsDialog::toolbarRequested, m_actBar, &QAction::setChecked);
    connect(&dlg, &SettingsDialog::filmstripRequested, m_actFilmBar, &QAction::setChecked);
    connect(&dlg, &SettingsDialog::pinRequested, m_actPin, &QAction::setChecked);
    connect(&dlg, &SettingsDialog::closeToTrayRequested, this,
            [this](bool on)
            {
                m_settings.setValue(QStringLiteral("ui/closeToTray"), on);
                showStatus(on ? QStringLiteral("点叉将收进系统托盘，用托盘菜单「彻底退出」结束程序")
                              : QStringLiteral("点叉将直接退出程序"),
                           5000);
            });
    connect(&dlg, &SettingsDialog::autoStartRequested, this, &MainWindow::applyAutoStart);
    connect(&dlg, &SettingsDialog::recursiveFolderRequested, this,
            [this](bool on)
            {
                m_settings.setValue(QStringLiteral("folder/recursive"), on);
                showStatus(on ? QStringLiteral("已开启：打开文件夹时包含子文件夹")
                              : QStringLiteral("已关闭：打开文件夹只看当前层"),
                           2500);
            });
    connect(&dlg, &SettingsDialog::folderMaxImagesRequested, this,
            [this](int limit)
            {
                m_folderMaxImages = limit;
                m_settings.setValue(QStringLiteral("folder/maxImages"), limit);
            });
    // 工具栏按钮勾选变化：按新可见性重建
    connect(&dlg, &SettingsDialog::toolbarLayoutChanged, this, &MainWindow::rebuildToolBar);
    // 浮层宽 / 高调整：浮层卡立即按新尺寸重排（不用等下一张图）
    if (m_aiCard)
        connect(&dlg, &SettingsDialog::aiCardLayoutChanged, m_aiCard,
                &AiResultCard::applyLayoutSettings);
    dlg.showPage(page);
    dlg.exec();
    // 设置页里的图片 URL 选项即改即生效；关闭窗口后让面板按最新配置重算状态
    if (m_urlPanel)
        m_urlPanel->refreshFromSettings();
}

// 「移除此临时图」只对剪贴板临时文件出现；真实文件换成「在资源管理器中显示」
// ---------------------------------------------------------------------------

void MainWindow::showCanvasMenu(const QPoint &globalPos)
{
    QMenu menu(this);
    if (m_canvas->hasImage())
    {
        menu.addAction(m_actCopy);
        menu.addAction(m_actSave);
        menu.addAction(m_actConvert);
        menu.addAction(m_actYuv);
        menu.addAction(m_actHex);
        menu.addMenu(m_aiMenu);
        menu.addSeparator();
        // 缩放与旋转是看图高频操作，右键直达比翻顶部菜单顺手
        menu.addAction(m_actFit);
        menu.addAction(m_actActual);
        menu.addAction(m_actRotL);
        menu.addAction(m_actRotR);
        menu.addSeparator();
        if (clipboard::isTempPath(m_currentPath))
            menu.addAction(m_actRemove);
        else
        {
            menu.addAction(m_actRemoveFromView);
            menu.addAction(m_actDeleteFile);
            menu.addAction(m_actReveal);
        }
        menu.addSeparator();
        menu.addAction(m_actClose);
        menu.addSeparator();
    }
    menu.addAction(m_actPaste);
    widenMenu(&menu);
    menu.exec(globalPos);
}

void MainWindow::showFilmMenu(const QPoint &globalPos, const QString &path)
{
    if (path.isEmpty())
        return;
    // 菜单动作作用于被右键的那张：不是当前图就先切过去
    if (path != m_currentPath)
        loadFile(path, false);

    QMenu menu(this);
    menu.addAction(m_actCopy);
    menu.addAction(m_actSave);
    menu.addSeparator();
    menu.addAction(m_actHex);
    if (clipboard::isTempPath(path))
        menu.addAction(m_actRemove);
    else
    {
        menu.addAction(m_actRemoveFromView);
        menu.addAction(m_actDeleteFile);
        menu.addAction(m_actReveal);
    }
    widenMenu(&menu);
    menu.exec(globalPos);
}

QString MainWindow::pasteLabelFor(const QString &path) const
{
    const QString base = m_pasteLabels.value(path);
    if (base.isEmpty())
        return QString();
    const int total = m_pasteFiles.size();
    const int index = m_pasteFiles.indexOf(path);
    if (total <= 1 || index < 0)
        return QStringLiteral("剪贴板 · %1").arg(base);
    return QStringLiteral("剪贴板 %1/%2 · %3").arg(index + 1).arg(total).arg(base);
}

// 刻意多开：拉起一个带 --new-instance 的进程，让新窗口打开同一个文件夹
void MainWindow::openInNewWindow()
{
    QString dir;
    if (!m_currentPath.isEmpty())
    {
        const QFileInfo fi(m_currentPath);
        dir = fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath();
    }
    if (dir.isEmpty())
        dir = m_lastDir;
    if (dir.isEmpty())
    {
        dir = QFileDialog::getExistingDirectory(this, QStringLiteral("在新窗口中打开"), m_lastDir);
        if (dir.isEmpty())
            return;
    }
    const QStringList args{QStringLiteral("--new-instance"), dir};
    if (!QProcess::startDetached(QCoreApplication::applicationFilePath(), args))
        msgbox::warning(this, QStringLiteral("在新窗口中打开"),
                        QStringLiteral("无法启动新的窗口。"));
}

// 另一个进程把打开请求转了过来：先把自己叫到前台，再加载
void MainWindow::activateFromOtherInstance(const QString &path)
{
    // 正在显示参数对话框之类的模态框时，新图会被压在底下，看起来像没反应；
    // 这些对话框都只是“确认参数”，直接取消（等同用户点「取消」）
    while (QWidget *modal = QApplication::activeModalWidget())
    {
        auto *dlg = qobject_cast<QDialog *>(modal);
        if (!dlg)
            break;
        dlg->reject();
    }

    if (isMinimized())
        showNormal();
    if (!isVisible())
        show(); // 可能正收在托盘里
    raise();
    activateWindow();
    QApplication::alert(this, 1200); // 前台锁定拿不到焦点时闪任务栏

    if (path.isEmpty())
    {
        showStatus(QStringLiteral("已有一个 ImgLooking 在运行"), 3000);
        return;
    }
    openPath(path);
    showStatus(QStringLiteral("已切换到 %1").arg(QDir::toNativeSeparators(path)), 4000);
}

bool MainWindow::needsYuvSpec(const QString &path)
{
    if (path.isEmpty() || !yuv::isYuvPath(path))
        return false;
    // .y4m 的文件头里带了尺寸和格式，不需要用户填
    return QFileInfo(path).suffix().compare(QStringLiteral("y4m"), Qt::CaseInsensitive) != 0;
}

void MainWindow::saveYuvSpec()
{
    m_settings.setValue(QStringLiteral("yuv/w"), m_yuvSpec.width);
    m_settings.setValue(QStringLiteral("yuv/h"), m_yuvSpec.height);
    m_settings.setValue(QStringLiteral("yuv/fmt"), m_yuvSpec.fmt);
    m_settings.setValue(QStringLiteral("yuv/matrix"), m_yuvSpec.matrix);
    m_settings.setValue(QStringLiteral("yuv/range"), m_yuvSpec.fullRange ? 1 : 0);
    m_settings.setValue(QStringLiteral("yuv/isRgb"), m_yuvSpec.isRgb ? 1 : 0);
}

bool MainWindow::resolveYuvSpec(const QString &path, YuvSpec *spec)
{
    // 用户刚在「重置参数」里改完，直接用新参数解，别再弹框问一遍
    if (m_forceYuvSpec && m_hasYuvSpec)
    {
        *spec = m_yuvSpec;
        return true;
    }

    // 按扩展名预判：.rgb/.rgba/.bgra/.rgb565… 直接进入 RGB 模式，不用用户手动切。
    // 注意不能用 rgbFormatKeys()（那是 RGB888 这类大写 key，不含小写扩展名）。
    const QString suffix = QFileInfo(path).suffix().toLower();
    const bool extIsRgb = yuv::isRgbExtension(suffix);

    // 文件大小能被每帧字节数整除，就沿用上次填的参数。
    // 但 YUV 和 RGB 是两套算法，上次填的是 RGB 参数就不能套到 .yuv 上（反之亦然）；
    // .raw 无从判断，两种都试。
    if (m_hasYuvSpec && (suffix == QLatin1String("raw") || m_yuvSpec.isRgb == extIsRgb))
    {
        // 裸 RGB 的每像素字节数由格式决定，和 YUV 的 frameSize 不是一套算法
        const qint64 fs = m_yuvSpec.isRgb ? qint64(m_yuvSpec.width) * m_yuvSpec.height *
                                                yuv::rgbFormat(m_yuvSpec.fmt).bytesPerPixel
                                          : yuv::frameSize(m_yuvSpec.width, m_yuvSpec.height,
                                                           yuv::format(m_yuvSpec.fmt));
        const qint64 size = yuv::fileByteSize(path);
        if (fs > 0 && size >= fs && size % fs == 0)
        {
            *spec = m_yuvSpec;
            spec->frame = 0;
            return true;
        }
    }

    YuvSpec defaults = m_yuvSpec;
    if (!m_hasYuvSpec)
    {
        defaults.width = 1920;
        defaults.height = 1080;
        defaults.fmt = QStringLiteral("I420");
        defaults.matrix = QStringLiteral("auto");
    }
    if (extIsRgb || suffix == QLatin1String("raw"))
    {
        defaults.isRgb = true;
        if (suffix != QLatin1String("raw") && (!m_hasYuvSpec || !m_yuvSpec.isRgb))
        {
            defaults.fmt = yuv::rgbFormat(suffix).key;
        }
    }
    else
    {
        defaults.isRgb = false;
    }
    YuvOpenDialog dlg(path, defaults, this);
    if (dlg.exec() != QDialog::Accepted)
        return false;

    *spec = dlg.spec();
    m_yuvSpec = *spec;
    m_hasYuvSpec = true;
    saveYuvSpec();
    return true;
}

// 「文件 → 重置参数」：裸数据没有文件头，第一次填错了
// 就没机会改，这里把当前参数回填进对话框，确认后按新参数重新解码。
void MainWindow::changeYuvSpec()
{
    if (!needsYuvSpec(m_currentPath))
    {
        showStatus(QStringLiteral("当前文件不是裸数据，不需要设置宽高参数"), 3000);
        return;
    }

    YuvSpec current = (m_loaded.isYuv && m_loaded.spec.width > 0) ? m_loaded.spec : m_yuvSpec;
    YuvOpenDialog dlg(m_currentPath, current, this);
    if (dlg.exec() != QDialog::Accepted)
        return;

    m_yuvSpec = dlg.spec();
    m_hasYuvSpec = true;
    saveYuvSpec();
    // 不清 m_yuvPromptedPath：万一是大图走后台解码、新参数又不对，
    // 失败回调里不能再弹一次提示，否则会和这里的对话框互相触发成死循环

    m_forceYuvSpec = true;
    loadFile(m_currentPath, false);
    m_forceYuvSpec = false;

    if (m_pendingLoad != 0)
    {
        showStatus(QStringLiteral("正在按新参数重新解码…"));
    }
    else if (m_loaded.ok)
    {
        const YuvSpec &s = m_loaded.spec;
        const QString fmt = s.isRgb ? yuv::rgbFormat(s.fmt).label : yuv::format(s.fmt).label;
        showStatus(QStringLiteral("已按 %1 × %2 · %3 重新解码").arg(s.width).arg(s.height).arg(fmt),
                   4000);
    }
}

// 裸数据解码失败时给一个就地改参数的入口（同一次打开只问一遍，避免反复打断）
bool MainWindow::promptYuvFix()
{
    if (!needsYuvSpec(m_currentPath) || m_yuvPromptedPath == m_currentPath)
        return false;

    const qint64 size = yuv::fileByteSize(m_currentPath);
    QString frameInfo;
    qint64 frameBytes = 0;
    if (m_hasYuvSpec && m_yuvSpec.width > 0 && m_yuvSpec.height > 0)
    {
        frameBytes = m_yuvSpec.isRgb ? qint64(m_yuvSpec.width) * m_yuvSpec.height *
                                           yuv::rgbFormat(m_yuvSpec.fmt).bytesPerPixel
                                     : yuv::frameSize(m_yuvSpec.width, m_yuvSpec.height,
                                                      yuv::format(m_yuvSpec.fmt));
        if (frameBytes > 0)
        {
            frameInfo = QStringLiteral("按当前参数一帧需要 %1 字节").arg(frameBytes);
            if (size > 0 && size % frameBytes != 0)
                frameInfo += QStringLiteral("，与文件大小 %1 字节除不尽").arg(size);
        }
    }
    if (frameInfo.isEmpty())
        frameInfo = QStringLiteral("文件大小 %1 字节").arg(size);

    const bool yes = msgbox::confirm(
        this, QStringLiteral("裸数据参数可能不对"),
        QStringLiteral("这个文件是 <b>%1</b>，没有文件头，宽高和格式全靠手动填写。<br><br>"
                       "当前解码失败：%2<br>%3<br><br>"
                       "要不要重新填写 YUV / RAW 参数？")
            .arg(QFileInfo(m_currentPath).fileName().toHtmlEscaped(),
                 m_loaded.error.toHtmlEscaped(), frameInfo.toHtmlEscaped()));
    // 只在用户点了"确定"后记住：同一个文件重试失败时不再弹第二次，避免反复打断
    if (yes)
        m_yuvPromptedPath = m_currentPath;
    return yes;
}

void MainWindow::loadFile(const QString &path, bool rescan)
{
    QApplication::setOverrideCursor(Qt::BusyCursor);

    YuvSpec spec;
    bool hasSpec = false;
    if (yuv::isYuvPath(path) &&
        QFileInfo(path).suffix().compare(QStringLiteral("y4m"), Qt::CaseInsensitive) != 0)
    {
        QApplication::restoreOverrideCursor();
        if (!resolveYuvSpec(path, &spec))
            return;
        QApplication::setOverrideCursor(Qt::BusyCursor);
        hasSpec = true;
    }

    stopMovie();
    m_lastCapture = QImage();
    m_currentPath = path;
    if (!clipboard::isTempPath(path))
    {
        // 换成普通文件了，标题回到「文件夹 / 文件」；粘贴组**保留**在缩略图条
        // 尾部（只换显示名映射：本地文件用文件名，粘贴图继续用「N · 类型」）
        m_film->setDisplayNames(pasteDisplayNames());
    }

    if (rescan)
    {
        QStringList files = scanFolderImages(path);
        if (!files.contains(path))
            files << path;
        // 打开本地文件不清掉粘贴组：把会话里还没显示的临时图追加到列表尾部
        for (const QString &t : m_pasteFiles)
            if (!files.contains(t))
                files << t;
        m_files = files;
        m_film->setDisplayNames(displayNamesFor(m_files));
        m_film->setFiles(m_files, path);
    }
    else
    {
        m_film->setCurrentPath(path);
    }

    // 粘贴出来的临时文件不记成「上次打开的目录」，否则下次打开对话框会落到 temp；
    // 递归打开时记根目录，避免下次对话框落到某个子文件夹里
    if (!clipboard::isTempPath(path))
        m_settings.setValue(QStringLiteral("last/dir"),
                            m_folderRoot.isEmpty() ? QFileInfo(path).absolutePath() : m_folderRoot);
    QApplication::restoreOverrideCursor();

    // 估算像素数决定走同步还是后台：小图同步解可以少一次事件循环往返，
    // 大图（几千万像素）解码要几百毫秒，放后台才能不卡界面。
    qint64 pixels = 0;
    if (hasSpec)
    {
        pixels = qint64(spec.width) * spec.height;
    }
    else if (!yuv::isYuvPath(path))
    {
        QImageReader probe(path); // 只读文件头，不触发解码
        const QSize sz = probe.size();
        if (sz.isValid())
            pixels = qint64(sz.width()) * sz.height();
    }

    // Mermaid 要先跑外部渲染器（几秒），同步解会把界面整个冻住，一律放后台
    const bool slow = mermaid::isMermaidPath(path);
    if (pixels > 4000000 || slow)
    {
        m_pendingLoad = ImageLoader::instance()->request(path, spec, hasSpec);
        m_canvas->setLoading(true);
        showStatus(slow ? QStringLiteral("正在渲染 Mermaid 图 …（首次较慢，之后会走缓存）")
                        : QStringLiteral("正在加载 %1 …").arg(QFileInfo(path).fileName()));
        return;
    }

    m_pendingLoad = 0;
    applyLoaded(loadImage(path, hasSpec ? &spec : nullptr, true));
}

void MainWindow::applyLoaded(const LoadedImage &loaded)
{
    m_loaded = loaded;
    m_canvas->setLoading(false);
    if (!m_loaded.ok)
    {
        if (mermaid::isMermaidPath(m_currentPath) && !mermaid::canRender())
        {
            msgbox::warning(this, QStringLiteral("无法渲染 Mermaid 图"),
                            QStringLiteral("内置 Mermaid 渲染库未加载：安装目录里缺少 "
                                           "<code>merman_ffi.dll</code>。<br><br>"
                                           "请重新解压完整的程序包后再试；不需要安装 Node.js "
                                           "或浏览器。"));
            showStatus(QStringLiteral("内置 Mermaid 渲染库未加载，无法显示该文件"), 8000);
        }
        else if (m_loaded.error.contains(QStringLiteral("HEIF 图像扩展")))
        {
            msgbox::warning(this, QStringLiteral("缺少 HEIF 解码组件"),
                            QStringLiteral("本机没有可用的 HEIF/HEIC 解码器。<br><br>"
                                           "在 Microsoft Store 搜索并安装免费应用：<br>"
                                           "· <b>HEIF 图像扩展</b>（解码必需）<br>"
                                           "· <b>HEVC 视频扩展</b>（部分 HEIC 还需要它）<br><br>"
                                           "装完直接重新打开文件即可，无需重启本程序。<br>"
                                           "其他格式（JPEG / PNG / WebP / SVG 等）不受影响。"));
            showStatus(QStringLiteral("缺少系统 HEIF 解码组件，无法打开该文件"), 8000);
        }
        else
        {
            showStatus(QStringLiteral("打开失败：%1").arg(m_loaded.error), 8000);
        }
        // 裸数据解不出来多半是宽高/格式填错了，直接给一个就地修改的入口
        if (m_urlPanel)
            m_urlPanel->setCurrentImage(QString(), QString(), QImage(), 0, 0, 0);
        if (promptYuvFix())
        {
            QTimer::singleShot(0, this, [this]() { changeYuvSpec(); });
        }
        refreshActions();
        emit imageLoaded(m_currentPath);
        return;
    }

    if (m_loaded.animated)
    {
        m_movie = new QMovie(m_currentPath, QByteArray(), this);
        m_movie->setCacheMode(QMovie::CacheAll);
        if (m_movie->isValid())
        {
            m_canvas->setMovie(m_movie, true); // 切图保留缩放
        }
        else
        {
            delete m_movie;
            m_movie = nullptr;
            m_canvas->setImage(m_loaded.image, true);
        }
    }
    else
    {
        m_canvas->setImage(m_loaded.image, true);
    }

    if (m_loaded.isYuv)
        m_film->setYuvSpec(m_loaded.spec, true);
    else
        m_film->setYuvSpec(YuvSpec(), false);
    m_yuvPromptedPath.clear(); // 这次解成功了，下次再失败可以重新提示

    m_info->setLoaded(m_loaded);
    m_hist->setHistogram(m_loaded.histogram);
    // 主图已经解出来了，胶片条里当前这张不必再解一遍
    m_film->provideThumb(m_currentPath,
                         m_loaded.thumbnail.isNull() ? m_loaded.image : m_loaded.thumbnail);

    updateTitle();
    updateRecent(m_currentPath);
    refreshActions();
    syncAiImage(); // 换图后 AI 会话跟着换「当前图」，旧结果转为「属于另一张图」
    if (m_urlPanel)
    {
        syncUrlPanelFolder();
        m_urlPanel->setCurrentImage(m_currentPath, currentDisplayName(),
                                    m_loaded.thumbnail.isNull() ? m_loaded.image
                                                                : m_loaded.thumbnail,
                                    m_loaded.width, m_loaded.height, m_loaded.fileSize);
    }
    emit imageLoaded(m_currentPath);
}

void MainWindow::onLoadFinished(quint64 id, const QString &path, const LoadedImage &loaded)
{
    if (id != m_pendingLoad || path != m_currentPath)
        return; // 已经切到别的图了，这份结果作废
    m_pendingLoad = 0;
    applyLoaded(loaded);
}

void MainWindow::stopMovie()
{
    if (!m_movie)
        return;
    m_movie->stop();
    m_movie->deleteLater();
    m_movie = nullptr;
}

void MainWindow::reload()
{
    if (!m_currentPath.isEmpty())
        loadFile(m_currentPath, false);
}

void MainWindow::closeFile()
{
    if (m_currentPath.isEmpty() && !m_canvas->hasImage())
        return;

    m_pendingLoad = 0; // 后台加载回调里 path 不匹配会自动作废
    stopMovie();
    m_canvas->clear();
    m_canvas->setLoading(false);

    m_currentPath.clear();
    m_files.clear();
    m_pasteFiles.clear(); // 关闭即清空这次会话的粘贴组，下次粘贴从 1 开始
    m_pasteLabels.clear();
    m_loaded = LoadedImage();
    m_lastCapture = QImage();
    m_hasYuvSpec = false;
    m_yuvSpec = YuvSpec();
    m_yuvPromptedPath.clear();

    m_film->setFiles(QStringList(), QString());
    m_film->setYuvSpec(YuvSpec(), false);
    m_info->clear();
    m_hist->setHistogram(QVector<int>());
    if (m_urlPanel)
    {
        m_urlPanel->setFolderContext(QString(), QStringList());
        m_urlPanel->setCurrentImage(QString(), QString(), QImage(), 0, 0, 0);
    }

    updateTitle();
    refreshActions();
    showStatus(QStringLiteral("已关闭当前文件"), 2000);
}

void MainWindow::navigate(int step)
{
    if (m_files.isEmpty())
        return;
    int idx = m_files.indexOf(m_currentPath);
    if (idx < 0)
        idx = 0;
    const int next = idx + step;
    if (next < 0 || next >= m_files.size())
    {
        showStatus(step > 0 ? QStringLiteral("已经是最后一张") : QStringLiteral("已经是第一张"),
                   1500);
        return;
    }
    loadFile(m_files.at(next), false);
}

void MainWindow::prevImage()
{
    navigate(-1);
}

void MainWindow::nextImage()
{
    navigate(1);
}

void MainWindow::onFilmActivated(const QString &path)
{
    if (path != m_currentPath)
        loadFile(path, false);
}

// ---------------------------------------------------------------------------
// 视图操作
// ---------------------------------------------------------------------------

void MainWindow::fitImage()
{
    m_canvas->fit();
}

void MainWindow::actualSize()
{
    m_canvas->actualSize();
}

void MainWindow::toggleFullScreen()
{
    if (isFullScreen())
        showNormal();
    else
        showFullScreen();
    m_actFullScreen->setChecked(isFullScreen());
}

void MainWindow::applyTopMost(bool on)
{
#ifdef Q_OS_WIN
    // 用原生 SetWindowPos 只调整窗口的 z 序，不销毁/重建窗口，
    // 所以不会像 setWindowFlag 那样整窗闪一下。
    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (!hwnd)
        return;
    SetWindowPos(hwnd, on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
#else
    // 非 Windows：只能走窗口标志（会有一次重建）
    if (((windowFlags() & Qt::WindowStaysOnTopHint) != 0) != on)
    {
        const bool wasMax = isMaximized();
        const bool wasFull = isFullScreen();
        setWindowFlag(Qt::WindowStaysOnTopHint, on);
        if (wasFull)
            showFullScreen();
        else if (wasMax)
            showMaximized();
        else
            show();
    }
#endif
}

void MainWindow::setAlwaysOnTop(bool on)
{
    // 按钮 / 菜单 / 状态三者互相同步，用 QSignalBlocker 避免来回触发
    auto syncUi = [this](bool v)
    {
        if (m_btnPin)
        {
            if (m_btnPin->isChecked() != v)
            {
                QSignalBlocker blocker(m_btnPin);
                m_btnPin->setChecked(v);
            }
            m_btnPin->setIcon(
                icons::pixmap(QStringLiteral("pin"), 14, v ? theme::accent() : theme::text()));
        }
        if (m_actPin && m_actPin->isChecked() != v)
        {
            QSignalBlocker blocker(m_actPin);
            m_actPin->setChecked(v);
        }
    };
    if (m_alwaysOnTop == on)
    {
        syncUi(on);
        return;
    }
    m_alwaysOnTop = on;
    applyTopMost(on);
    syncUi(on);
    m_settings.setValue(QStringLiteral("ui/alwaysOnTop"), on);
    showStatus(on ? QStringLiteral("窗口已置顶") : QStringLiteral("已取消置顶"), 2500);
}

#ifdef Q_OS_WIN
// 读当前桌面背景路径
static QString currentWallpaper()
{
    wchar_t buf[MAX_PATH * 4] = {0};
    if (SystemParametersInfoW(SPI_GETDESKWALLPAPER, sizeof(buf) / sizeof(wchar_t), buf, 0))
        return QString::fromWCharArray(buf);
    return QString();
}

// 设置壁纸的填充方式：style 10 = 填充(fill), 6 = 适应(fit), 2 = 拉伸, 0 = 居中
static void setWallpaperStyle(int style)
{
    QSettings desk(QStringLiteral("HKEY_CURRENT_USER\\Control Panel\\Desktop"),
                   QSettings::NativeFormat);
    desk.setValue(QStringLiteral("WallpaperStyle"), QString::number(style));
    desk.setValue(QStringLiteral("TileWallpaper"),
                  style == 0 ? QStringLiteral("1") : QStringLiteral("0"));
    desk.sync();
}

static bool applyWallpaperWin(const QString &path)
{
    // 只用 SPI_SETDESKWALLPAPER：MinGW 8.1 的 shobjidl.h 里 IDesktopWallpaper
    // 只有前置声明，用不了 COM 接口。配合 WallpaperStyle=10（填充）效果一致。
    std::wstring w = QDir::toNativeSeparators(path).toStdWString();
    const BOOL ok = SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, w.data(),
                                          SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
    if (!ok)
    {
        // 极少数机器上 SPI 会失败但仍可用 ActiveDesktop 刷新一次
        SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, w.data(), 0);
        // 直接改注册表，让重启后仍生效
        QSettings desk(QStringLiteral("HKEY_CURRENT_USER\\Control Panel\\Desktop"),
                       QSettings::NativeFormat);
        desk.setValue(QStringLiteral("Wallpaper"), QDir::toNativeSeparators(path));
        desk.sync();
    }
    return true;
}
#endif

void MainWindow::setAsWallpaper()
{
    QImage img = m_canvas->image();
    if (img.isNull())
    {
        showStatus(QStringLiteral("当前没有可用的图像"), 2500);
        return;
    }

    // 屏幕尺寸：按主屏逻辑尺寸 × 设备像素比，避免 4K 上糊掉
    QScreen *screen = QGuiApplication::primaryScreen();
    QSize target = screen ? screen->size() : QSize(1920, 1080);
    if (screen && screen->devicePixelRatio() > 1.0)
        target = (QSizeF(target) * screen->devicePixelRatio()).toSize();
    if (target.width() < 640)
        target = QSize(1920, 1080);

    // 按填充方式裁切 + 缩放：短边铺满，居中裁切多余部分
    QImage scaled = img.convertToFormat(QImage::Format_RGB32);
    if (scaled.width() <= 0 || scaled.height() <= 0)
    {
        showStatus(QStringLiteral("图像尺寸异常，无法设为壁纸"), 3000);
        return;
    }
    scaled = scaled.scaled(target, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    const int cx = qMax(0, (scaled.width() - target.width()) / 2);
    const int cy = qMax(0, (scaled.height() - target.height()) / 2);
    scaled = scaled.copy(cx, cy, target.width(), target.height());

    // 存到缓存目录（壁纸路径必须长期有效，不能用临时文件）
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir().mkpath(dir);
    const QString path = dir + QStringLiteral("/wallpaper.jpg");
    if (!scaled.save(path, "JPG", 95))
    {
        showStatus(QStringLiteral("壁纸写入失败：%1").arg(path), 4000);
        return;
    }
    m_wallpaperFile = path;

#ifdef Q_OS_WIN
    if (m_prevWallpaper.isNull())
        m_prevWallpaper = currentWallpaper();
    if (m_prevWallpaper.isEmpty())
        m_prevWallpaper = QStringLiteral("__none__"); // 标记“原来没有壁纸”
    setWallpaperStyle(10);                            // 填充
    if (!applyWallpaperWin(path))
    {
        showStatus(QStringLiteral("设置桌面背景失败（系统拒绝）"), 4000);
        return;
    }
#else
    auto run = [](const QString &prog, const QStringList &args)
    { return QProcess::execute(prog, args) == 0; };
    bool ok = run(QStringLiteral("gsettings"),
                  {QStringLiteral("set"), QStringLiteral("org.gnome.desktop.background"),
                   QStringLiteral("picture-uri"), QStringLiteral("file://") + path});
    if (ok)
        run(QStringLiteral("gsettings"),
            {QStringLiteral("set"), QStringLiteral("org.gnome.desktop.background"),
             QStringLiteral("picture-uri-dark"), QStringLiteral("file://") + path});
    if (!ok)
        ok = run(QStringLiteral("xfconf-query"),
                 {QStringLiteral("-c"), QStringLiteral("xfce4-desktop"), QStringLiteral("-p"),
                  QStringLiteral("/backdrop/screen0/monitor0/workspace0/last-image"),
                  QStringLiteral("-s"), path});
    if (!ok)
        ok = run(QStringLiteral("feh"), {QStringLiteral("--bg-fill"), path});
    if (!ok)
    {
        showStatus(QStringLiteral("未能设置桌面背景：系统里找不到可用的壁纸设置工具"), 5000);
        return;
    }
#endif

    if (m_actWallRestore)
        m_actWallRestore->setEnabled(true);
    showStatus(QStringLiteral("已设为桌面背景（可用「还原桌面背景」改回来）"), 4000);
}

void MainWindow::restoreWallpaper()
{
    if (m_prevWallpaper.isEmpty())
    {
        showStatus(QStringLiteral("没有可还原的桌面背景记录"), 2500);
        return;
    }
    const QString prev = m_prevWallpaper;

#ifdef Q_OS_WIN
    if (prev == QStringLiteral("__none__"))
    {
        // 原来是纯色/无壁纸：只能把壁纸路径清空
        SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, const_cast<wchar_t *>(L""),
                              SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
    }
    else if (!applyWallpaperWin(prev))
    {
        showStatus(QStringLiteral("还原失败：原背景文件可能已被删除"), 4000);
        return;
    }
#else
    if (prev == QStringLiteral("__none__"))
    {
        showStatus(QStringLiteral("原来没有壁纸，未做还原"), 2500);
        return;
    }
    QProcess::execute(QStringLiteral("feh"), {QStringLiteral("--bg-fill"), prev});
#endif

    m_prevWallpaper.clear();
    if (m_actWallRestore)
        m_actWallRestore->setEnabled(false);
    showStatus(QStringLiteral("已还原原来的桌面背景"), 3000);
}

void MainWindow::rotateLeft()
{
    m_canvas->rotate(-90);
    m_lastCapture = QImage();
    syncAiImage(); // 内容变了，旧识别结果不再属于这张图
}

void MainWindow::rotateRight()
{
    m_canvas->rotate(90);
    m_lastCapture = QImage();
    syncAiImage();
}

void MainWindow::flipHorizontal()
{
    m_canvas->flip(true);
    m_lastCapture = QImage();
    syncAiImage();
}

void MainWindow::flipVertical()
{
    m_canvas->flip(false);
    m_lastCapture = QImage();
    syncAiImage();
}

void MainWindow::togglePicker(bool on)
{
    m_canvas->setPickerEnabled(on);
}
void MainWindow::toggleGrid(bool on)
{
    m_canvas->setPixelGrid(on);
    // 网格只在放大到 6 倍以上才画（再小就只剩线、看不到像素了）。
    // 刚打开时若还没放大，说一句，否则点了没反应像是功能坏了
    if (on && m_canvas->scale() < 6.0)
        showStatus(QStringLiteral("像素网格在放大到 6 倍以上时显示，可继续滚轮放大"), 4500);
}

void MainWindow::togglePlay()
{
    if (!m_movie)
        return;
    if (m_movie->state() == QMovie::Running)
    {
        m_movie->setPaused(true);
        m_actPlay->setIcon(icons::get(QStringLiteral("play")));
    }
    else
    {
        m_movie->setPaused(false);
        if (m_movie->state() != QMovie::Running)
            m_movie->start();
        m_actPlay->setIcon(icons::get(QStringLiteral("pause")));
    }
}

void MainWindow::onZoomChanged(double scale)
{
    m_zoomLabel->setText(QStringLiteral("%1%").arg(scale * 100.0, 0, 'f', scale < 1 ? 0 : 0));
    m_actActual->setChecked(qFuzzyCompare(scale, 1.0));
}

void MainWindow::onPixelHovered(const QPoint &pos, const QColor &color)
{
    if (!color.isValid() || pos.x() < 0)
    {
        m_pixelLabel->clear();
        return;
    }
    const YuvPixel yuv = rgbToYuv601Limited(color);
    m_pixelLabel->setText(QStringLiteral("x %1  y %2   R %3  G %4  B %5   Y %6  U %7  V %8   #%9")
                              .arg(pos.x())
                              .arg(pos.y())
                              .arg(color.red())
                              .arg(color.green())
                              .arg(color.blue())
                              .arg(yuv.y)
                              .arg(yuv.u)
                              .arg(yuv.v)
                              .arg(color.name(QColor::HexRgb).mid(1).toUpper()));
}

void MainWindow::onPixelPicked(const QPoint &pos, const QColor &color)
{
    const QString hex = color.name(QColor::HexRgb).toUpper();
    QApplication::clipboard()->setText(hex);
    showStatus(QStringLiteral("已复制 %1（x %2, y %3）").arg(hex).arg(pos.x()).arg(pos.y()), 3000);
}

void MainWindow::onRelativeHovered(const QPointF &rel)
{
    if (rel.x() < 0 || rel.y() < 0)
    {
        m_relLabel->clear();
        return;
    }
    m_relLabel->setText(QStringLiteral("%1, %2").arg(rel.x(), 0, 'f', 3).arg(rel.y(), 0, 'f', 3));
}

// ---------------------------------------------------------------------------
// 保存 / 复制 / 转换 / 截图
// ---------------------------------------------------------------------------

void MainWindow::saveAs()
{
    const QImage img = m_lastCapture.isNull() ? m_canvas->image() : m_lastCapture;
    if (img.isNull())
    {
        showStatus(QStringLiteral("没有可保存的图像"), 3000);
        return;
    }
    // 剪贴板粘贴的内容没有真正的文件名：给一个说得过去的名字，并且默认存成矢量
    // （Mermaid / SVG 源本来就能出矢量，存 PNG 等于白丢信息）
    const bool pasted =
        m_pasteLabels.contains(m_currentPath) && clipboard::isTempPath(m_currentPath);
    const bool vectorSource =
        pasted &&
        (mermaid::isMermaidPath(m_currentPath) ||
         QFileInfo(m_currentPath).suffix().compare(QLatin1String("svg"), Qt::CaseInsensitive) == 0);
    QString base = m_currentPath.isEmpty() ? QStringLiteral("截图")
                                           : QFileInfo(m_currentPath).completeBaseName();
    if (!m_lastCapture.isNull())
        base = QStringLiteral("capture");
    else if (pasted)
        base = vectorSource ? QStringLiteral("diagram") : QStringLiteral("clipboard");
    const QString defaultName =
        base + (vectorSource ? QStringLiteral(".svg") : QStringLiteral(".png"));
    const QString filter =
        vectorSource
            ? QStringLiteral("SVG (*.svg);;PNG (*.png);;JPEG (*.jpg);;WebP (*.webp);;BMP (*.bmp)")
            : QStringLiteral("PNG (*.png);;JPEG (*.jpg);;WebP (*.webp);;BMP (*.bmp);;SVG (*.svg)");
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("保存为"), QDir(m_lastDir).filePath(defaultName), filter);
    if (path.isEmpty())
        return;

    QString saveError;
    bool saveOk = false;
    if (vectorSource && path.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive))
    {
        // 矢量源直出：复制渲染好的 SVG，别把位图塞进 SVG
        saveOk = copyVectorSource(m_currentPath, path, &saveError);
    }
    else if (path.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive))
    {
        saveOk = writeSvg(img, path);
    }
    else
    {
        saveOk = img.save(path);
    }
    if (saveOk)
    {
        m_lastCapture = QImage();
        showStatus(vectorSource && path.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive)
                       ? QStringLiteral("已保存矢量 SVG：%1").arg(path)
                       : QStringLiteral("已保存：%1").arg(path),
                   4000);
    }
    else
    {
        msgbox::warning(this, QStringLiteral("保存失败"),
                        saveError.isEmpty() ? QStringLiteral("无法写入该文件。") : saveError);
    }
}

void MainWindow::copyImage()
{
    QImage img = m_lastCapture.isNull() ? m_canvas->image() : m_lastCapture;
    if (img.isNull())
        return;
    // Mermaid / SVG 渲染结果是透明底位图：直接进剪贴板，遇到按黑底合成的
    // 软件（部分聊天工具、老版 Office）时深色线条会看不清。复制时垫白底，
    // 观感与浏览器里看导出的 SVG 一致；普通图片的透明通道保持原样。
    const bool rendered = mermaid::isMermaidPath(m_currentPath) ||
                          m_currentPath.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive);
    if (rendered && img.hasAlphaChannel())
    {
        QImage flat(img.size(), QImage::Format_RGB32);
        flat.fill(Qt::white);
        QPainter p(&flat);
        p.drawImage(0, 0, img);
        p.end();
        img = flat;
    }
    QApplication::clipboard()->setImage(img);
    showStatus(QStringLiteral("图像已复制到剪贴板"), 2500);
}

void MainWindow::openHexViewer()
{
    if (m_currentPath.isEmpty())
    {
        msgbox::info(this, QStringLiteral("二进制查看"), QStringLiteral("请先打开一张图片。"));
        return;
    }
    // 非模态：可以边看二进制结构边对照画布上的解码结果
    auto *dlg = new BinViewerDialog(m_currentPath, this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->show();
}

void MainWindow::showConvert()
{
    if (m_currentPath.isEmpty())
    {
        msgbox::info(this, QStringLiteral("格式转换"), QStringLiteral("请先打开一张图片。"));
        return;
    }
    // 粘贴来的临时文件：转换范围只算它自己，输出目录默认到上次用过的目录
    // （临时目录里没有用户想要的东西）
    const bool pasted = clipboard::isTempPath(m_currentPath);
    QStringList scope;
    if (pasted)
    {
        scope << m_currentPath;
    }
    else
    {
        // 粘贴图与会话列表共存后，「全部」只算磁盘文件，别把临时图卷进批量转换
        for (const QString &f : m_files)
            if (!clipboard::isTempPath(f))
                scope << f;
    }
    ConvertDialog dlg(m_currentPath, scope, m_yuvSpec, m_hasYuvSpec, this);
    if (pasted)
        dlg.setOutputDir(m_lastDir);
    dlg.exec();
    const QStringList written = dlg.writtenFiles();
    if (!written.isEmpty())
    {
        showStatus(
            QStringLiteral("已转换 %1 个文件，最新：%2").arg(written.size()).arg(written.last()),
            6000);
        if (!pasted &&
            QFileInfo(written.last()).absolutePath() == QFileInfo(m_currentPath).absolutePath())
        {
            m_files = scanFolderImages(m_currentPath);
            m_film->setDisplayNames(displayNamesFor(m_files));
            m_film->setFiles(m_files, m_currentPath);
        }
    }
}

void MainWindow::startCapture()
{
    auto *overlay = new ScreenshotOverlay();
    overlay->setAttribute(Qt::WA_DeleteOnClose, true);
    connect(overlay, &ScreenshotOverlay::captured, this, &MainWindow::onCaptured);
    hide();
    QTimer::singleShot(180, overlay, [overlay]() { overlay->start(); });
}

void MainWindow::onCaptured(const QImage &image)
{
    show();
    raise();
    activateWindow();
    if (image.isNull())
        return;
    m_lastCapture = image;
    QApplication::clipboard()->setImage(image);
    m_canvas->setImage(image);
    showStatus(QStringLiteral("已截图 %1 × %2，已复制到剪贴板；Ctrl+S 保存")
                   .arg(image.width())
                   .arg(image.height()),
               6000);
}

void MainWindow::startResizeFromNcHit(int hit)
{
    const Qt::Edges e = resizeEdgesFromHit(hit);
    if (e == Qt::Edges() || isMaximized() || isFullScreen())
        return;
#ifdef Q_OS_WIN
    ::ReleaseCapture(); // WM_NCLBUTTONDOWN 可能已设置捕获，系统缩放前先释放
#endif
    if (windowHandle() && windowHandle()->startSystemResize(e))
        return;
    // 平台不支持系统缩放时退回手动缩放（与 eventFilter 里的路径一致）
    m_manualResize = true;
    m_resizeEdges = e;
    m_resizeStartGeom = frameGeometry();
    m_resizeStartGlobal = QCursor::pos();
}

// ---------------------------------------------------------------------------
// 无边框窗口：去掉系统标题栏，控制按钮挪到状态栏右侧
// ---------------------------------------------------------------------------

void MainWindow::setupFramelessChrome()
{
    setWindowFlag(Qt::FramelessWindowHint);
    setMinimumSize(420, 300);
    // 四边内缩 1px：配合 QSS 里 QMainWindow 的 frame 背景色，
    // 在窗口外圈露出 1px 边框（白底等相近背景下也能看清窗口边界）
    setContentsMargins(1, 1, 1, 1);
    qApp->installEventFilter(this); // 应用级过滤器：在任何子控件上按住窗口边缘都能缩放
#ifdef Q_OS_WIN
    if (HWND hwnd = reinterpret_cast<HWND>(winId()))
    {
        WNDPROC orig = reinterpret_cast<WNDPROC>(
            ::SetWindowLongPtr(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(mainWindowSubProc)));
        if (orig)
            mainWindowWndProcs().insert(hwnd, orig);
        mainWindowInstances().insert(hwnd, this);
    }
#endif
    applyRoundedCorners();
}

void MainWindow::applyRoundedCorners()
{
#ifdef Q_OS_WIN
    // Win11 22000+：DWM 原生圆角——抗锯齿、带系统阴影、最大化时自动变直角。
    // 动态加载 dwmapi，不引入链接期依赖；Win10 拿不到入口点就走 setMask 兜底。
    HMODULE dwm = ::LoadLibraryW(L"dwmapi.dll");
    if (dwm)
    {
        using DwmSetWindowAttributeFn = HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
        auto setAttr = reinterpret_cast<DwmSetWindowAttributeFn>(
            ::GetProcAddress(dwm, "DwmSetWindowAttribute"));
        if (setAttr)
        {
            const DWORD kCornerPreference = 33; // DWMWA_WINDOW_CORNER_PREFERENCE
            const DWORD kRound = 2;             // DWMWCP_ROUND
            const HRESULT hr = setAttr(reinterpret_cast<HWND>(winId()), kCornerPreference, &kRound,
                                       sizeof(kRound));
            ::FreeLibrary(dwm);
            if (SUCCEEDED(hr))
                return;
        }
        else
        {
            ::FreeLibrary(dwm);
        }
    }
    // 旧系统兜底：region 裁出圆角（边缘无抗锯齿，但整体轮廓是圆的）
    m_maskRounded = true;
    updateRoundedMask();
#endif
}

void MainWindow::updateRoundedMask()
{
#ifdef Q_OS_WIN
    if (!m_maskRounded)
        return;
    if (isMaximized() || isFullScreen())
    {
        clearMask(); // 铺满屏幕时四角贴边，圆角反而会裁掉内容
        return;
    }
    QPainterPath path;
    path.addRoundedRect(0, 0, width(), height(), 12, 12);
    setMask(QRegion(path.toFillPolygon().toPolygon()));
#endif
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    updateRoundedMask(); // 仅 setMask 兜底路径需要跟随尺寸重算
    QMainWindow::resizeEvent(event);
}

bool MainWindow::nativeEvent(const QByteArray &eventType, void *message, long *result)
{
#ifdef Q_OS_WIN
    if (eventType == QByteArrayLiteral("windows_generic_MSG"))
    {
        auto *msg = static_cast<MSG *>(message);
        if (msg->message == WM_NCHITTEST)
        {
            const QPoint global(static_cast<int>(static_cast<short>(msg->lParam & 0xFFFF)),
                                static_cast<int>(static_cast<short>((msg->lParam >> 16) & 0xFFFF)));
            // 右上角窗口控制按钮贴着边缘检测带：这个位置必须交还给按钮，
            // 否则点「关闭/最大化」会被系统当成缩放手势
            for (QWidget *child = childAt(mapFromGlobal(global)); child && child != this;
                 child = child->parentWidget())
            {
                const QString name = child->objectName();
                if (name == QLatin1String("winBtn") || name == QLatin1String("winClose"))
                    return QMainWindow::nativeEvent(eventType, message, result);
            }
            const Qt::Edges e = resizeEdgesAt(global);
            if (e)
            {
                if (e == (Qt::LeftEdge | Qt::TopEdge))
                    *result = HTTOPLEFT;
                else if (e == (Qt::RightEdge | Qt::BottomEdge))
                    *result = HTBOTTOMRIGHT;
                else if (e == (Qt::RightEdge | Qt::TopEdge))
                    *result = HTTOPRIGHT;
                else if (e == (Qt::LeftEdge | Qt::BottomEdge))
                    *result = HTBOTTOMLEFT;
                else if (e == Qt::LeftEdge)
                    *result = HTLEFT;
                else if (e == Qt::RightEdge)
                    *result = HTRIGHT;
                else if (e == Qt::TopEdge)
                    *result = HTTOP;
                else
                    *result = HTBOTTOM;
                return true;
            }
        }
    }
#endif
    return QMainWindow::nativeEvent(eventType, message, result);
}

void MainWindow::makeWindowButtons()
{
    // 按钮放在菜单栏的 corner widget 里 —— 也就是窗口右上角，
    // 和菜单同一行，视觉上就是一条自绘标题栏。
    auto *box = new QWidget(this);
    box->setObjectName(QStringLiteral("winButtons"));
    auto *h = new QHBoxLayout(box);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);

    auto mk = [box](const QString &objName, const QString &iconName, const QString &tip)
    {
        auto *b = new QToolButton(box);
        b->setObjectName(objName);
        b->setIcon(icons::pixmap(iconName, 14));
        b->setIconSize(QSize(14, 14));
        b->setFixedSize(46, 30);
        b->setToolTip(tip);
        b->setAutoRaise(true);
        b->setFocusPolicy(Qt::NoFocus);
        return b;
    };
    // 置顶放在最小化左边：同属窗口操作，集中在一处
    m_btnPin = mk(QStringLiteral("winBtn"), QStringLiteral("pin"),
                  QStringLiteral("窗口置顶：始终显示在其他窗口前面（Ctrl+Shift+P）"));
    m_btnPin->setCheckable(true);
    connect(m_btnPin, &QToolButton::toggled, this, &MainWindow::setAlwaysOnTop);

    m_btnMin = mk(QStringLiteral("winBtn"), QStringLiteral("win_min"), QStringLiteral("最小化"));
    m_btnMax = mk(QStringLiteral("winBtn"), QStringLiteral("win_max"),
                  QStringLiteral("最大化 / 还原（双击顶栏）"));
    m_btnClose =
        mk(QStringLiteral("winClose"), QStringLiteral("win_close"), QStringLiteral("关闭（Esc）"));
    h->addWidget(m_btnPin);
    h->addWidget(m_btnMin);
    h->addWidget(m_btnMax);
    h->addWidget(m_btnClose);

    m_menuBar->setNativeMenuBar(false); // corner widget 只在自绘菜单栏上生效
    m_menuBar->setCornerWidget(box, Qt::TopRightCorner);

    connect(m_btnMin, &QToolButton::clicked, this, &QWidget::showMinimized);
    connect(m_btnMax, &QToolButton::clicked, this, &MainWindow::toggleMaximize);
    connect(m_btnClose, &QToolButton::clicked, this, &QWidget::close);
}

namespace
{
// 顶部导航按钮：水平方向允许被压缩（最小宽度 0），这样停靠面板能缩到 280px；
// 正常宽度下仍按内容宽度排布，两侧空隙留给拖动。
class DockNavButton : public QToolButton
{
public:
    explicit DockNavButton(QWidget *parent = nullptr) : QToolButton(parent)
    {
    }
    QSize minimumSizeHint() const override
    {
        return QSize(0, 44);
    }
};
} // namespace

void MainWindow::makeDockTitleBar()
{
    // 顶部合并导航：不再有单独的「信息」标题栏，四个子项（信息 / 直方图 / AI / 图片 URL）
    // 与关闭按钮同处 44px 一行。按钮之间的空隙仍是标题栏本体，可按住拖动停靠或双击浮出。
    auto *bar = new QWidget(m_dock);
    bar->setObjectName(QStringLiteral("dockNav"));
    bar->setFixedHeight(44);
    m_dockNav = bar;
    auto *h = new QHBoxLayout(bar);
    h->setContentsMargins(4, 0, 0, 0);
    h->setSpacing(0);
    m_dockNavLayout = h;

    auto *closeBtn = new QToolButton(bar);
    closeBtn->setObjectName(QStringLiteral("dockBtn"));
    closeBtn->setIcon(icons::pixmap(QStringLiteral("win_close"), 12));
    closeBtn->setIconSize(QSize(12, 12));
    closeBtn->setFixedSize(40, 44);
    closeBtn->setToolTip(QStringLiteral("关闭面板"));
    closeBtn->setAutoRaise(true);
    closeBtn->setFocusPolicy(Qt::NoFocus);
    connect(closeBtn, &QToolButton::clicked, m_dock, &QDockWidget::close);
    m_dockCloseBtn = closeBtn;

    m_dock->setTitleBarWidget(bar);
}

void MainWindow::rebuildDockNav()
{
    if (!m_dockNav || !m_dockNavLayout)
        return;
    while (QLayoutItem *it = m_dockNavLayout->takeAt(0))
    {
        if (QWidget *w = it->widget())
        {
            if (w != m_dockCloseBtn)
            {
                w->hide();
                w->deleteLater();
            }
        }
        delete it;
    }
    m_dockNavBtns.clear();

    struct NavDef
    {
        QWidget *page;
        QString text;
    };
    const QVector<NavDef> defs = {
        {m_info, QStringLiteral("信息")},
        {m_hist, QStringLiteral("直方图")},
        {m_ai, QStringLiteral("AI")},
        {m_urlPanel, QStringLiteral("图片 URL")},
    };
    for (const NavDef &d : defs)
    {
        if (!d.page)
            continue;
        auto *btn = new DockNavButton(m_dockNav);
        btn->setObjectName(QStringLiteral("dockNavBtn"));
        btn->setText(d.text);
        btn->setCheckable(true);
        btn->setAutoRaise(true);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFixedHeight(44);
        btn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        btn->setToolTip(QStringLiteral("切换到「%1」").arg(d.text));
        QWidget *page = d.page;
        btn->setProperty("page", QVariant::fromValue<QObject *>(page));
        connect(btn, &QToolButton::clicked, this,
                [this, page]()
                {
                    const int idx = m_dockTabs ? m_dockTabs->indexOf(page) : -1;
                    if (idx >= 0)
                    {
                        if (m_dock)
                            m_dock->show();
                        m_dockTabs->setCurrentIndex(idx);
                    }
                    else if (page == m_ai)
                    {
                        showAiPanel(); // AI 工作台正浮出时，点它切回独立窗口
                    }
                    syncDockNav();
                });
        m_dockNavLayout->addWidget(btn);
        m_dockNavBtns.append(btn);
    }
    // 页签按钮靠左紧凑排列，中间弹性留白把关闭按钮顶到右端；
    // 不再在每个按钮前插 stretch，避免面板横向拉伸时按钮被均匀分散
    m_dockNavLayout->addStretch(1);
    if (m_dockCloseBtn)
        m_dockNavLayout->addWidget(m_dockCloseBtn);
    syncDockNav();
}

void MainWindow::syncDockNav()
{
    if (!m_dockTabs)
        return;
    QWidget *cur = m_dockTabs->currentWidget();
    for (QToolButton *b : m_dockNavBtns)
    {
        QWidget *page = qobject_cast<QWidget *>(b->property("page").value<QObject *>());
        const bool present = page && m_dockTabs->indexOf(page) >= 0;
        b->setChecked(present && page == cur);
    }
}

void MainWindow::applyTheme(const QString &id)
{
    if (id == theme::currentId())
        return;
    theme::setTheme(*qApp, id);
    m_settings.setValue(QStringLiteral("ui/theme"), theme::currentId());
    refreshIcons(); // 图标按主题色现画，必须重建
    showStatus(QStringLiteral("已切换到「%1」").arg(theme::tokens().name), 3000);
}

void MainWindow::refreshIcons()
{
    for (QAction *a : findChildren<QAction *>())
    {
        const QString name = a->property("iconName").toString();
        if (name.isEmpty())
            continue;
        // 菜单栏上直接添加的动作（不是 QMenu）QMenuBar 只画图标、不画文字，
        // 所以这类动作一律保持纯文字：换肤时不要给它重建图标
        if (m_menuBar && !a->menu() && m_menuBar->actions().contains(a))
            continue;
        a->setIcon(icons::get(name));
    }
    if (m_btnMin)
        m_btnMin->setIcon(icons::pixmap(QStringLiteral("win_min"), 14));
    if (m_btnMax)
        m_btnMax->setIcon(icons::pixmap(
            isMaximized() ? QStringLiteral("win_restore") : QStringLiteral("win_max"), 14));
    if (m_btnClose)
        m_btnClose->setIcon(icons::pixmap(QStringLiteral("win_close"), 14));
    if (m_btnPin)
        m_btnPin->setIcon(icons::pixmap(QStringLiteral("pin"), 14,
                                        m_btnPin->isChecked() ? theme::accent() : theme::text()));
    if (m_dockCloseBtn)
        m_dockCloseBtn->setIcon(icons::pixmap(QStringLiteral("win_close"), 12));
}

void MainWindow::toggleMaximize()
{
    if (isFullScreen())
    {
        showNormal();
        return;
    }
    if (isMaximized())
        showNormal();
    else
        showMaximized();
}

Qt::Edges MainWindow::resizeEdgesAt(const QPoint &globalPos) const
{
    if (isMaximized() || isFullScreen())
        return {};
    const QRect r = frameGeometry();
    const int band = 6;
    Qt::Edges e;
    if (globalPos.x() <= r.left() + band)
        e |= Qt::LeftEdge;
    if (globalPos.x() >= r.right() - band)
        e |= Qt::RightEdge;
    if (globalPos.y() <= r.top() + band)
        e |= Qt::TopEdge;
    if (globalPos.y() >= r.bottom() - band)
        e |= Qt::BottomEdge;
    return e;
}

Qt::Edges MainWindow::dockResizeEdgesAt(const QPoint &globalPos) const
{
    if (!m_dock || !m_dock->isFloating())
        return {};
    const QRect r = m_dock->frameGeometry();
    const int band = 6;
    Qt::Edges e;
    if (globalPos.x() <= r.left() + band)
        e |= Qt::LeftEdge;
    if (globalPos.x() >= r.right() - band)
        e |= Qt::RightEdge;
    if (globalPos.y() <= r.top() + band)
        e |= Qt::TopEdge;
    if (globalPos.y() >= r.bottom() - band)
        e |= Qt::BottomEdge;
    return e;
}

static Qt::CursorShape edgeCursor(Qt::Edges e)
{
    if (e == (Qt::LeftEdge | Qt::TopEdge) || e == (Qt::RightEdge | Qt::BottomEdge))
        return Qt::SizeFDiagCursor;
    if (e == (Qt::RightEdge | Qt::TopEdge) || e == (Qt::LeftEdge | Qt::BottomEdge))
        return Qt::SizeBDiagCursor;
    if (e == Qt::LeftEdge || e == Qt::RightEdge)
        return Qt::SizeHorCursor;
    if (e == Qt::TopEdge || e == Qt::BottomEdge)
        return Qt::SizeVerCursor;
    return Qt::ArrowCursor;
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    // —— 浮动工具面板：无边框，拖边缘缩放 ——
    if (m_dock && m_dock->isFloating() && event->type() == QEvent::MouseButtonPress)
    {
        auto *me = static_cast<QMouseEvent *>(event);
        auto *w = qobject_cast<QWidget *>(watched);
        if (w && w->window() == m_dock && me->button() == Qt::LeftButton)
        {
            const Qt::Edges e = dockResizeEdgesAt(me->globalPos());
            if (e)
            {
                if (m_dock->windowHandle() && m_dock->windowHandle()->startSystemResize(e))
                    return true;
                m_dockManualResize = true;
                m_dockResizeEdges = e;
                m_dockResizeStartGeom = m_dock->frameGeometry();
                m_dockResizeStartGlobal = me->globalPos();
                return true;
            }
        }
    }
    else if (m_dock && m_dockManualResize && event->type() == QEvent::MouseMove)
    {
        auto *me = static_cast<QMouseEvent *>(event);
        const QPoint d = me->globalPos() - m_dockResizeStartGlobal;
        QRect g = m_dockResizeStartGeom;
        const QSize minSz = m_dock->minimumSize();
        if (m_dockResizeEdges & Qt::LeftEdge)
            g.setLeft(qMin(m_dockResizeStartGeom.left() + d.x(), g.right() - minSz.width()));
        if (m_dockResizeEdges & Qt::RightEdge)
            g.setRight(qMax(m_dockResizeStartGeom.right() + d.x(), g.left() + minSz.width()));
        if (m_dockResizeEdges & Qt::TopEdge)
            g.setTop(qMin(m_dockResizeStartGeom.top() + d.y(), g.bottom() - minSz.height()));
        if (m_dockResizeEdges & Qt::BottomEdge)
            g.setBottom(qMax(m_dockResizeStartGeom.bottom() + d.y(), g.top() + minSz.height()));
        m_dock->setGeometry(g);
        return true;
    }
    else if (m_dock && m_dockManualResize && event->type() == QEvent::MouseButtonRelease)
    {
        m_dockManualResize = false;
        return true;
    }

    // —— 浮动工具面板：边缘悬停给出缩放光标 ——
    if (m_dock && m_dock->isFloating() && !m_dockManualResize && event->type() == QEvent::MouseMove)
    {
        auto *me = static_cast<QMouseEvent *>(event);
        auto *w = qobject_cast<QWidget *>(watched);
        if (w && w->window() == m_dock && !me->buttons())
        {
            const Qt::Edges e = dockResizeEdgesAt(me->globalPos());
            w->setCursor(edgeCursor(e));
        }
    }

    // —— 窗口边缘缩放（优先于子控件的事件）——
    // 注意：窗口控制按钮贴着右上角，正好压在缩放检测带上，
    // 必须排除，否则点按钮会变成缩放窗口
    const bool isWinButton = watched == m_btnMin || watched == m_btnMax || watched == m_btnClose;
    if (!isWinButton && event->type() == QEvent::MouseButtonPress)
    {
        auto *me = static_cast<QMouseEvent *>(event);
        auto *w = qobject_cast<QWidget *>(watched);
        if (w && w->window() == this && me->button() == Qt::LeftButton && !isMaximized() &&
            !isFullScreen())
        {
            const Qt::Edges e = resizeEdgesAt(me->globalPos());
            if (e)
            {
                if (windowHandle() && windowHandle()->startSystemResize(e))
                    return true; // Windows 上走系统缩放（带窗口贴边等原生行为）
                m_manualResize = true;
                m_resizeEdges = e;
                m_resizeStartGeom = frameGeometry();
                m_resizeStartGlobal = me->globalPos();
                return true;
            }
        }
    }
    else if (event->type() == QEvent::MouseMove && m_manualResize)
    {
        auto *me = static_cast<QMouseEvent *>(event);
        const QPoint d = me->globalPos() - m_resizeStartGlobal;
        QRect g = m_resizeStartGeom;
        if (m_resizeEdges & Qt::LeftEdge)
            g.setLeft(qMin(m_resizeStartGeom.left() + d.x(), g.right() - minimumWidth()));
        if (m_resizeEdges & Qt::RightEdge)
            g.setRight(qMax(m_resizeStartGeom.right() + d.x(), g.left() + minimumWidth()));
        if (m_resizeEdges & Qt::TopEdge)
            g.setTop(qMin(m_resizeStartGeom.top() + d.y(), g.bottom() - minimumHeight()));
        if (m_resizeEdges & Qt::BottomEdge)
            g.setBottom(qMax(m_resizeStartGeom.bottom() + d.y(), g.top() + minimumHeight()));
        setGeometry(g);
        return true;
    }
    else if (event->type() == QEvent::MouseButtonRelease && m_manualResize)
    {
        m_manualResize = false;
        return true;
    }

    // —— 顶栏空白处拖动窗口、双击最大化 ——
    if (m_menuBar && m_toolBar && (watched == m_menuBar || watched == m_toolBar))
    {
        switch (event->type())
        {
        case QEvent::MouseButtonDblClick:
            toggleMaximize();
            return true;
        case QEvent::MouseButtonPress:
        {
            auto *me = static_cast<QMouseEvent *>(event);
            bool onAction = false;
            if (watched == m_menuBar)
                onAction = m_menuBar->actionAt(me->pos()) != nullptr;
            else
                onAction = m_toolBar->actionAt(me->pos()) != nullptr;
            if (me->button() == Qt::LeftButton && !onAction)
            {
                if (windowHandle() && windowHandle()->startSystemMove())
                    return true;
                m_manualMove = true;
                m_moveOffset = me->globalPos() - frameGeometry().topLeft();
                return true;
            }
            break;
        }
        case QEvent::MouseMove:
            if (m_manualMove)
            {
                auto *me = static_cast<QMouseEvent *>(event);
                move(me->globalPos() - m_moveOffset);
                return true;
            }
            break;
        case QEvent::MouseButtonRelease:
            m_manualMove = false;
            break;
        default:
            break;
        }
    }

    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    // 最小化时收掉所有弹出菜单：无边框窗口下系统不会自动替我们关，
    // 托盘菜单、menubar 下拉会孤零零地留在屏幕上
    if (event->type() == QEvent::WindowStateChange && isMinimized())
        closeActivePopups();
    if (event->type() == QEvent::WindowStateChange && m_btnMax)
    {
        m_btnMax->setIcon(icons::pixmap(
            isMaximized() ? QStringLiteral("win_restore") : QStringLiteral("win_max"), 14));
        // 最大化/还原会让窗口重新入栈，置顶状态需要补一刀
        if (m_alwaysOnTop)
            QTimer::singleShot(0, this, [this]() { applyTopMost(true); });
    }
}

void MainWindow::moveEvent(QMoveEvent *event)
{
    // 拖动窗口时收掉所有弹出菜单（menubar 下拉 / 右键 / 托盘）：
    // 它们是独立的原生小窗，不会跟着窗口走，留着只会错位误导
    closeActivePopups();
    QMainWindow::moveEvent(event);
}

void MainWindow::closeActivePopups()
{
    while (QWidget *popup = QApplication::activePopupWidget())
        popup->close();
}

// ---------------------------------------------------------------------------
// 最近文件 / 标题 / 状态
// ---------------------------------------------------------------------------

void MainWindow::updateRecent(const QString &path)
{
    // 剪贴板粘贴出来的临时文件不该占「最近打开」的位置
    if (path.isEmpty() || clipboard::isTempPath(path))
        return;
    QStringList recent = m_settings.value(QStringLiteral("recent/files")).toStringList();
    recent.removeAll(path);
    recent.prepend(path);
    while (recent.size() > 10)
        recent.removeLast();
    m_settings.setValue(QStringLiteral("recent/files"), recent);
    rebuildRecentMenu();
}

void MainWindow::rebuildRecentMenu()
{
    if (!m_recentMenu)
        return;
    m_recentMenu->clear();
    const QStringList recent = m_settings.value(QStringLiteral("recent/files")).toStringList();
    if (recent.isEmpty())
    {
        auto *empty = m_recentMenu->addAction(QStringLiteral("（无）"));
        empty->setEnabled(false);
        return;
    }
    for (const QString &path : recent)
    {
        auto *act = m_recentMenu->addAction(QFileInfo(path).fileName());
        act->setToolTip(path);
        connect(act, &QAction::triggered, this, [this, path]() { openPath(path); });
    }
    m_recentMenu->addSeparator();
    auto *clear = m_recentMenu->addAction(QStringLiteral("清除列表"));
    connect(clear, &QAction::triggered, this,
            [this]()
            {
                m_settings.remove(QStringLiteral("recent/files"));
                rebuildRecentMenu();
            });
}

void MainWindow::showStatus(const QString &text, int timeoutMs)
{
    m_fileLabel->setText(text);
    if (timeoutMs > 0)
        QTimer::singleShot(timeoutMs, this, [this]() { updateTitle(); });
}

void MainWindow::updateIndexLabel()
{
    const int idx = m_files.indexOf(m_currentPath);
    if (idx < 0 || m_files.size() < 1)
    {
        m_indexLabel->hide();
        return;
    }
    m_indexLabel->setText(QStringLiteral("%1 / %2").arg(idx + 1).arg(m_files.size()));
    m_indexLabel->show();
}

void MainWindow::updateTitle()
{
    updateIndexLabel();
    if (m_currentPath.isEmpty())
    {
        setWindowTitle(QStringLiteral("ImgLooking"));
        m_fileLabel->clear();
        m_fileLabel->setToolTip(QString());
        if (m_tray)
            m_tray->setToolTip(QStringLiteral("ImgLooking"));
        return;
    }
    const QFileInfo fi(m_currentPath);
    const QString name = fi.fileName();
    const QString folder = folderLabelFor(m_currentPath);
    // 文件夹放前面：任务栏按钮、Alt+Tab 标题被截断时优先保住"是哪个文件夹"
    const bool pasted =
        m_pasteLabels.contains(m_currentPath) && clipboard::isTempPath(m_currentPath);
    const QString where =
        pasted ? pasteLabelFor(m_currentPath)
               : (folder.isEmpty() ? name : QStringLiteral("%1 / %2").arg(folder, name));
    setWindowTitle(QStringLiteral("%1 — ImgLooking").arg(where));
    if (m_tray)
        m_tray->setToolTip(windowTitle()); // 收在托盘时也能看出在看哪个文件
    m_fileLabel->setText(QStringLiteral("%1    %2 × %3    %4")
                             .arg(where)
                             .arg(m_loaded.width)
                             .arg(m_loaded.height)
                             .arg(humanSize(m_loaded.fileSize)));
    m_fileLabel->setToolTip(pasted ? QStringLiteral("剪贴板临时内容（未保存）：%1")
                                         .arg(QDir::toNativeSeparators(fi.absoluteFilePath()))
                                   : QDir::toNativeSeparators(fi.absoluteFilePath()));
}

void MainWindow::refreshActions()
{
    const bool has = m_canvas->hasImage();
    m_actSave->setEnabled(has);
    m_actCopy->setEnabled(has);
    m_actClose->setEnabled(has || !m_currentPath.isEmpty());
    // 裸数据（含 .raw / .rgb）才有宽高参数可改
    m_actYuv->setEnabled(needsYuvSpec(m_currentPath));
    m_actRotL->setEnabled(has);
    m_actRotR->setEnabled(has);
    m_actFlipH->setEnabled(has);
    m_actFlipV->setEnabled(has);
    m_actFit->setEnabled(has);
    m_actActual->setEnabled(has);
    m_actZoomIn->setEnabled(has);
    m_actZoomOut->setEnabled(has);

    const int idx = m_files.indexOf(m_currentPath);
    m_actPrev->setEnabled(idx > 0);
    m_actNext->setEnabled(idx >= 0 && idx < m_files.size() - 1);
    updateIndexLabel(); // 列表增删后序号同步刷新
    m_actPlay->setEnabled(m_movie != nullptr);
    // 移除只对粘贴临时图生效；定位对任何已打开文件都可用
    m_actRemove->setEnabled(has && clipboard::isTempPath(m_currentPath));
    // 「移除 / 删除」只对真实文件生效（临时图走上面的「移除此临时图」）
    const bool realFile =
        has && !clipboard::isTempPath(m_currentPath) && QFileInfo(m_currentPath).isFile();
    m_actRemoveFromView->setEnabled(realFile);
    m_actDeleteFile->setEnabled(realFile);
    m_actReveal->setEnabled(!m_currentPath.isEmpty());
    m_actHex->setEnabled(!m_currentPath.isEmpty());
    // AI 识图 / 翻译：画布上有图才可用
    m_actOcr->setEnabled(has);
    m_actTranslate->setEnabled(has);

    // 画布内的左右切换按钮：能翻页时才出现（单张图/列表中首尾仍有对应侧可翻）
    m_canvas->setNavButtonsEnabled(m_files.size() > 1);

    if (m_movie)
    {
        m_actPlay->setIcon(icons::get(m_movie->state() == QMovie::Running
                                          ? QStringLiteral("pause")
                                          : QStringLiteral("play")));
    }
}

// ---------------------------------------------------------------------------
// 拖放 / 关闭
// ---------------------------------------------------------------------------

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    const QList<QUrl> urls = event->mimeData()->urls();
    if (urls.isEmpty())
        return;
    const QString path = urls.first().toLocalFile();
    if (path.isEmpty())
        return;
    openPath(path);
    event->acceptProposedAction();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    m_settings.setValue(QStringLiteral("window/geometry"), saveGeometry());
    m_settings.setValue(QStringLiteral("window/state"), saveState());
    m_settings.setValue(QStringLiteral("ui/filmHeight"), m_film->height());

    // 点叉＝收进托盘：任务栏按钮消失，托盘图标留着；只有「彻底退出」才真的结束进程。
    // 托盘不可用或用户在托盘菜单里关掉这个行为时，照常退出。
    if (!m_forceQuit && closeToTray())
    {
        event->ignore();
        if (isFullScreen())
            setWindowState(windowState() & ~Qt::WindowFullScreen); // 否则恢复时还是全屏
        hide();
        if (!m_settings.value(QStringLiteral("ui/trayHintShown"), false).toBool())
        {
            m_settings.setValue(QStringLiteral("ui/trayHintShown"), true);
            if (m_tray)
                m_tray->showMessage(
                    QStringLiteral("ImgLooking 还在运行"),
                    QStringLiteral("已收进系统托盘。右键托盘图标选「彻底退出」可结束程序。"),
                    QSystemTrayIcon::Information, 5000);
        }
        return;
    }

    stopMovie();
    QMainWindow::closeEvent(event);
}

// ---------------------------------------------------------------------------
// 帮助
// ---------------------------------------------------------------------------

void MainWindow::showAbout()
{
    msgbox::info(
        this, QStringLiteral("关于 ImgLooking"),
        QStringLiteral(
            "<h3>ImgLooking</h3>"
            "<p>版本 <b>%1</b> · Qt %2</p>"
            "<p>C++ / Qt 5 实现的轻量图片查看器，<b>仅支持 Windows 10 / 11（64 位）</b>。</p>"
            "<p>支持 JPEG / PNG / GIF / WebP / BMP / TIFF / ICO / SVG / PPM，"
            "以及 11 种 YUV 布局（I420 / YV12 / NV12 / NV21 / I422 / NV16 / I444 / "
            "YUYV / UYVY / YVYU / GREY）与 Y4M。</p>"
            "<p>工具：格式转换（含 YUV 导出）、区域截图、取色放大镜、直方图、EXIF、"
            "文件关联、局域网传图、图片 URL、二进制查看、剪贴板粘贴（Mermaid / SVG 代码直接成图）。</p>"
            "<p>默认单实例运行：重复打开会交给已运行的窗口；"
            "需要并排比对时用「文件 → 在新窗口打开」。</p>"
            "<p>点窗口右上角的叉会收进系统托盘继续后台运行（任务栏不再占位），"
            "右键托盘图标可「彻底退出」；文件 → 退出 / Ctrl+Q 同样彻底结束。</p>"
            "<p style='color:#9aa0a6'>随包分发 Qt 运行库与内置的解码（libde265）、"
            "渲染（merman）组件，无需另外安装任何运行环境。</p>")
            .arg(QStringLiteral(IMGLOOKING_VERSION), QString::fromLatin1(qVersion())));
}

void MainWindow::showShortcuts()
{
    msgbox::info(
        this, QStringLiteral("快捷键"),
        QStringLiteral(
            "<table cellpadding='3'>"
            "<tr><td><b>Ctrl+O</b></td><td>打开文件</td></tr>"
            "<tr><td><b>Ctrl+Shift+O</b></td><td>打开文件夹</td></tr>"
            "<tr><td><b>Ctrl+Shift+N</b></td><td>在新窗口打开（并排比对）</td></tr>"
            "<tr><td><b>Ctrl+V</b></td><td>粘贴剪贴板里的 Mermaid / SVG 代码或图片</td></tr>"
            "<tr><td><b>Ctrl+Shift+Y</b></td><td>重置参数（YUV / RAW 宽高、像素格式）</td></tr>"
            "<tr><td><b>Ctrl+Shift+U</b></td><td>图片 URL 面板（粘贴链接 / 生成分享链接）</td></tr>"
            "<tr><td><b>← / →</b></td><td>上一张 / 下一张</td></tr>"
            "<tr><td><b>0 / 1</b></td><td>适应窗口 / 实际大小</td></tr>"
            "<tr><td><b>Ctrl+ + / Ctrl+ -</b></td><td>放大 / 缩小</td></tr>"
            "<tr><td><b>L / R</b></td><td>逆时针 / 顺时针旋转 90°</td></tr>"
            "<tr><td><b>H / V</b></td><td>水平 / 垂直翻转</td></tr>"
            "<tr><td><b>P</b></td><td>取色器（单击复制 HEX）</td></tr>"
            "<tr><td><b>G</b></td><td>像素网格（放大到 6 倍以上可见）</td></tr>"
            "<tr><td><b>Space</b></td><td>播放 / 暂停动图</td></tr>"
            "<tr><td><b>Ctrl+T</b></td><td>格式转换</td></tr>"
            "<tr><td><b>Ctrl+Shift+A</b></td><td>区域截图</td></tr>"
            "<tr><td><b>Ctrl+Shift+T</b></td><td>显示 / 隐藏工具栏</td></tr>"
            "<tr><td><b>Ctrl+Shift+F</b></td><td>显示 / 隐藏缩略图条</td></tr>"
            "<tr><td><b>Ctrl+Shift+P</b></td><td>窗口置顶</td></tr>"
            "<tr><td><b>Ctrl+S</b></td><td>保存为</td></tr>"
            "<tr><td><b>Ctrl+Q</b></td><td>彻底退出（点窗口的叉或按 Esc 只是收进系统托盘）</td></tr>"
            "<tr><td><b>Esc</b></td><td>同右上角叉号；AI 结果卡打开时先收起卡片</td></tr>"
            "<tr><td><b>F11</b></td><td>全屏</td></tr>"
            "<tr><td><b>滚轮 / 双击</b></td><td>以光标为锚点缩放 / 切换适应与 1:1</td></tr>"
            "</table>"));
}
