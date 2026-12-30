#pragma once

#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QSettings>
#include <QStringList>
#include <QVector>

#include "core/imaging.h"
#include "theme.h"

class Canvas;
class FilmStrip;
class InfoPanel;
class HistogramPanel;
class AiPanel;
class AiResultCard;
class FramelessDialog;
class QAction;
class QActionGroup;
class QHBoxLayout;
class QLabel;
class QMenu;
class QMovie;
class QDockWidget;
class QMenuBar;
class QSplitter;
class QStatusBar;
class QSystemTrayIcon;
class QTabWidget;
class QToolBar;
class QToolButton;
class LanToast;
class LanTransferDialog;
class UrlPanel;

namespace ai
{
class Session;
}

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    void openPath(const QString &path);
    // 把剪贴板里的 Mermaid / SVG 代码（或图片）当成一张临时图打开，
    // 之后可以直接用「保存为…」「格式转换…」导出
    void pasteFromClipboard();
    // 另一个进程把自己要打开的东西转交过来（见 core/singleinstance.h）：
    // 激活本窗口后再加载，path 为空表示只请求激活
    void activateFromOtherInstance(const QString &path);
    // Win32 子类过程收到边缘 WM_NCLBUTTONDOWN 时调用，启动原生拖拽缩放
    void startResizeFromNcHit(int hit);
    bool isLoading() const
    {
        return m_pendingLoad != 0;
    }

signals:
    void imageLoaded(const QString &path);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override; // Esc 先收 AI 结果卡，否则等同右上角叉号
    bool eventFilter(QObject *watched, QEvent *event) override;
    void changeEvent(QEvent *event) override;
    // 无边框窗口：接管 WM_NCHITTEST（四边与四角交还系统以便拖拽缩放）；
    // WM_SETCURSOR 的光标覆盖在 setupFramelessChrome 挂的 Win32 子类过程里处理
    bool nativeEvent(const QByteArray &eventType, void *message, long *result) override;
    void moveEvent(QMoveEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private slots:
    void openFileDialog();
    void openFolderDialog();
    void openInNewWindow(); // 另起一个进程打开当前文件夹（刻意多开，用于并排比对）
    void closeFile();
    void removePasteImage();     // 删除当前粘贴的临时图并跳到相邻图（仅临时文件生效）
    void removeFromView();       // 把当前图从会话列表移除（不删文件）
    void deleteFromDisk();       // 删除当前图的磁盘文件（二次确认后执行）
    void revealInExplorer();     // 资源管理器定位当前文件
    void widenMenu(QMenu *menu); // Qt5.15 样式化菜单宽度补偿，防文字与快捷键叠字
    void changeYuvSpec();        // 重新填写裸数据（YUV / RAW / RGB）的宽高与格式
    void reload();
    void navigate(int step);
    void prevImage();
    void nextImage();
    void fitImage();
    void actualSize();
    void toggleFullScreen();
    void setAlwaysOnTop(bool on);
    void applyTopMost(bool on); // 原生 z 序调整，不重建窗口
    void rotateLeft();
    void rotateRight();
    void flipHorizontal();
    void flipVertical();
    void setAsWallpaper();   // 把当前图片设为桌面背景
    void restoreWallpaper(); // 还原为设置前的桌面背景
    void togglePicker(bool on);
    void toggleGrid(bool on);
    void togglePlay();
    void saveAs();
    void copyImage();
    void showConvert();
    void openHexViewer(); // 格式感知的二进制查看器（非模态）
    void startCapture();
    void onCaptured(const QImage &image);
    void onZoomChanged(double scale);
    void onPixelHovered(const QPoint &pos, const QColor &color);
    void onPixelPicked(const QPoint &pos, const QColor &color);
    void onRelativeHovered(const QPointF &rel); // 状态栏相对坐标（宽高归一化为 1）
    void onFilmActivated(const QString &path);
    void onLoadFinished(quint64 id, const QString &path, const LoadedImage &loaded);
    void toggleMaximize();
    void applyTheme(const QString &id); // 换肤：菜单由 theme::available() 动态生成
    void showAbout();
    void showShortcuts();
    void showSettings(); // 分类设置窗口（外观与窗口 / 文件关联 / 大模型 / 图片 URL）
    // 图片 URL 面板 → 主窗口：把链接加载的临时图加入会话、移除时一并清理
    void openUrlTempImage(const QString &path, const QString &label);
    void forgetUrlTempImage(const QString &path);
    void showLanTransfer();                       // 打开局域网传图面板（懒创建，非模态）
    void setupLanShare();                         // 连接服务信号（请求提醒 / 接收完成）
    void showCanvasMenu(const QPoint &globalPos); // 画布右键菜单
    void showFilmMenu(const QPoint &globalPos, const QString &path); // 缩略图右键菜单
    void runAiOcr();                                                 // AI 处理 → 识别文字
    void runAiTranslate();                                           // AI 处理 → 翻译
    void showAiPanel();                                              // 展开右侧 AI 工作台（Tab）
    void showUrlPanel(); // 展开右侧「图片 URL」面板并聚焦输入框
    // 结果往哪显示：工作台开着就只更新工作台，否则才弹画布浮层卡。
    // 做成槽是为了让 ui_test 能直接验证「不重复弹层」这条规则
    void showAiResultSurface();
    // AI 工作台此刻是否正开着（右侧 AI Tab 是当前页，或已浮出为独立窗口）
    bool aiWorkbenchVisible() const;
    void floatAiPanel();                // 把工作台浮出为独立窗口
    void dockAiPanel();                 // 独立窗口关闭后停靠回侧栏
    QString currentDisplayName() const; // 当前图的显示名（粘贴图用短标签）
    // 托盘：点叉只是收进托盘，这两个是「从托盘回来」与「真的退出」
    void showFromTray();
    void quitApplication();

private:
    void createActions();
    void createMenus();
    void createToolBar();
    void rebuildToolBar(); // 按自定义可见性重建工具栏（设置里勾选后调用）
    void createDocks();
    void createStatusBar();
    // 设置页标识：导航顺序变了也只改这里，不再依赖裸序号
    enum SettingsPage
    {
        PageBehavior = 0,
        PageAppearance = 1,
        PageAssoc = 2,
        PageModel = 3,
        PageUrlShare = 4,
    };
    void openSettings(int page);  // 打开设置窗口并落在指定分类页
    void setupTray();             // 系统托盘：常驻图标 + 右键菜单（显示 / 设置 / 彻底退出）
    bool closeToTray() const;     // 关窗时是否收进托盘（无托盘时永远为 false）
    void applyAutoStart(bool on); // 开机自启动开关（写当前用户 Run 项）
    void setupFramelessChrome();
    void applyRoundedCorners(); // 主窗口圆角：Win11 走 DWM，旧系统退化 setMask
    void updateRoundedMask();
    void makeWindowButtons();
    Qt::Edges resizeEdgesAt(const QPoint &globalPos) const;
    Qt::Edges dockResizeEdgesAt(const QPoint &globalPos) const;
    void makeDockTitleBar();
    void rebuildDockNav(); // 按四页签构建顶部合并导航按钮
    void syncDockNav();    // 同步导航按钮选中态
    void loadFile(const QString &path, bool rescan);
    // 粘贴临时文件的显示名；多个粘贴时带「2/5」序号，便于在缩略图条里区分
    QString pasteLabelFor(const QString &path) const;
    void
    refreshPasteGroup(const QString &selectPath); // 刷新缩略图条显示（粘贴图并入会话列表后共用）
    QHash<QString, QString> pasteDisplayNames() const; // 粘贴图路径 → 缩略图显示名
    // 按当前会话模式扫描图片列表：m_folderRoot 非空且递归开启时扫根目录，否则扫文件所在层
    QStringList scanFolderImages(const QString &anchorPath, int *dirCount = nullptr,
                                 bool *truncated = nullptr) const;
    // 缩略图显示名：粘贴名 + 递归模式下重名文件加相对子目录前缀
    QHash<QString, QString> displayNamesFor(const QStringList &files) const;
    // 把当前文件夹与相对路径清单同步给 URL 面板（整个文件夹分享）
    void syncUrlPanelFolder();
    // 从会话列表（m_files / 缩略图条）拿掉一张图并跳到相邻图；
    // deleteFromDisk 为 true 时先删磁盘文件（调用方负责二次确认）
    void removeFromSession(const QString &path, bool deleteFromDisk);
    void applyLoaded(const LoadedImage &loaded);
    bool resolveYuvSpec(const QString &path, YuvSpec *spec);
    void saveYuvSpec();
    // 裸数据（.yuv/.raw/.rgb…）需要用户填宽高；.y4m 自带文件头，不算
    static bool needsYuvSpec(const QString &path);
    bool promptYuvFix(); // 解码失败时询问是否重填参数
    void updateRecent(const QString &path);
    void rebuildRecentMenu();
    void refreshActions();
    void refreshIcons();
    void updateTitle();
    void showStatus(const QString &text, int timeoutMs = 0);
    void syncAiImage(); // 把画布当前图（含旋转 / 翻转后）同步给 AI 会话
    void stopMovie();
    // 收掉所有打开的弹出菜单（menubar 下拉、右键菜单、托盘菜单）：
    // 无边框窗口拖动/最小化时系统不会自动替我们关，必须主动收
    void closeActivePopups();

    Canvas *m_canvas = nullptr;
    FilmStrip *m_film = nullptr;
    QSplitter *m_splitter = nullptr; // 画布 / 缩略图条的纵向分隔（缩略图条高度可拖拽）
    InfoPanel *m_info = nullptr;
    HistogramPanel *m_hist = nullptr;
    AiPanel *m_ai = nullptr;
    UrlPanel *m_urlPanel = nullptr;
    QDockWidget *m_dock = nullptr;
    QWidget *m_dockNav = nullptr; // 顶部合并导航条（四页签 + 关闭）
    QHBoxLayout *m_dockNavLayout = nullptr;
    QVector<QToolButton *> m_dockNavBtns;
    QTabWidget *m_dockTabs = nullptr;     // 信息 / 直方图 / AI / 图片 URL 四页
    ai::Session *m_aiSession = nullptr;   // 识图 / 翻译的单一状态源
    AiResultCard *m_aiCard = nullptr;     // 画布右下角的浮层结果卡
    FramelessDialog *m_aiFloat = nullptr; // 工作台浮出后的独立窗口（懒创建）

    QStringList m_files;
    QString m_currentPath;
    QString m_lastDir;
    // 粘贴出来的临时内容：按粘贴顺序累积（同一段代码只留一份）。
    // m_pasteLabels 存 path → 短标签（「Mermaid flowchart」/「SVG」/「图片」），
    // 用于标题、另存为默认名与缩略图条的文字。
    QStringList m_pasteFiles;
    QHash<QString, QString> m_pasteLabels;
    QMovie *m_movie = nullptr;
    LoadedImage m_loaded;
    QImage m_lastCapture;
    quint64 m_pendingLoad = 0; // 后台加载请求号，0 表示没有在跑

    YuvSpec m_yuvSpec;
    bool m_hasYuvSpec = false;
    bool m_forceYuvSpec = false; // 用户刚改过参数，重新解码时不再弹框确认
    QString m_yuvPromptedPath;   // 已经提示过改参数的文件，避免反复打断

    QString m_prevWallpaper; // 设为壁纸前的原背景路径（空表示没记录）
    QString m_wallpaperFile; // 我们写出去的那张临时壁纸

    QSettings m_settings;

    QLabel *m_fileLabel = nullptr;
    QLabel *m_zoomLabel = nullptr;
    QLabel *m_pixelLabel = nullptr;
    QLabel *m_relLabel = nullptr;   // 相对坐标显示（图像宽高归一化为 1）
    QLabel *m_indexLabel = nullptr; // 会话列表序号「12 / 348」
    void updateIndexLabel();

    // 无边框窗口的自绘控制
    QMenuBar *m_menuBar = nullptr;
    QStatusBar *m_statusBar = nullptr;
    QToolBar *m_toolBar = nullptr;
    QToolButton *m_btnMin = nullptr;
    QToolButton *m_btnMax = nullptr;
    QToolButton *m_btnClose = nullptr;
    QToolButton *m_btnPin = nullptr;
    QToolButton *m_dockCloseBtn = nullptr;
    bool m_alwaysOnTop = false;
    bool m_manualMove = false;
    bool m_manualResize = false;
    bool m_dockManualResize = false; // 浮动工具面板的边缘缩放
    Qt::Edges m_resizeEdges;
    Qt::Edges m_dockResizeEdges;
    QPoint m_moveOffset;
    QPoint m_resizeStartGlobal;
    QRect m_resizeStartGeom;
    QPoint m_dockResizeStartGlobal;
    QRect m_dockResizeStartGeom;

    QMenu *m_recentMenu = nullptr;
    QMenu *m_viewMenu = nullptr;
    QMenu *m_aiMenu = nullptr; // 「AI 处理」子菜单（顶部菜单与右键菜单共用）
    // 工具栏按钮清单（createToolBar 填充、rebuildToolBar 重建用）。
    // 预留容量后不再扩容：结构里的 QString 不能经历 vector 扩容（COW 引用丢失）
    struct ToolBtn
    {
        QAction *act = nullptr;
        QString id;    // 设置里的持久化键
        QString label; // 设置里显示的名字
        QString cat;   // 分类（顶部菜单名：文件 / 查看 / 图像 / 工具）
    };
    QVector<ToolBtn> m_toolbarBtns;
    // 托盘常驻
    QSystemTrayIcon *m_tray = nullptr;
    LanTransferDialog *m_lanDialog = nullptr;
    LanToast *m_lanToast = nullptr;
    QString m_lanToken;
    QString m_lanPeer;
    qint64 m_lanTotal = 0;
    QStringList m_lanFileNames;
    QMenu *m_trayMenu = nullptr;
    QAction *m_actTrayShow = nullptr;
    QAction *m_actQuit = nullptr;
    bool m_forceQuit = false;   // 由「彻底退出」置位，让 closeEvent 真的放行
    bool m_maskRounded = false; // DWM 圆角不可用时用 setMask 兜底
    QAction *m_actPrev = nullptr;
    QAction *m_actNext = nullptr;
    QAction *m_actFit = nullptr;
    QAction *m_actActual = nullptr;
    QAction *m_actZoomIn = nullptr;
    QAction *m_actZoomOut = nullptr;
    QAction *m_actFullScreen = nullptr;
    QAction *m_actPin = nullptr;
    QAction *m_actBar = nullptr;     // 工具栏显示/隐藏
    QAction *m_actFilmBar = nullptr; // 缩略图条显示/隐藏
    QString m_folderRoot;            // 本次递归打开的根目录（空表示按当前文件所在层）
    int m_folderMaxImages = 5000;    // 递归加载上限，<=0 表示不设上限
    QAction *m_actRotL = nullptr;
    QAction *m_actRotR = nullptr;
    QAction *m_actFlipH = nullptr;
    QAction *m_actFlipV = nullptr;
    QAction *m_actPicker = nullptr;
    QAction *m_actGrid = nullptr;
    QAction *m_actPlay = nullptr;
    QAction *m_actSave = nullptr;
    QAction *m_actCopy = nullptr;
    QAction *m_actPaste = nullptr;          // 粘贴剪贴板里的 Mermaid / SVG 代码或图片
    QAction *m_actRemove = nullptr;         // 移除当前临时图（Delete，仅粘贴图生效）
    QAction *m_actRemoveFromView = nullptr; // 移除当前图（不动磁盘文件）
    QAction *m_actDeleteFile = nullptr;     // 删除当前图的磁盘文件（带二次确认）
    QAction *m_actReveal = nullptr;
    QAction *m_actClose = nullptr;
    QAction *m_actYuv = nullptr; // 重置 YUV / RAW 参数
    QAction *m_actConvert = nullptr;
    QAction *m_actHex = nullptr;
    QAction *m_actLan = nullptr;       // 局域网传图（工具栏 + 工具菜单）
    QAction *m_actUrl = nullptr;       // 图片 URL（工具菜单）
    QAction *m_actOcr = nullptr;       // AI 识别文字（工具栏 + AI 处理菜单）
    QAction *m_actTranslate = nullptr; // AI 翻译
    QAction *m_actSettings = nullptr;  // 设置窗口入口
    QAction *m_actWallpaper = nullptr;
    QAction *m_actWallRestore = nullptr;
};
