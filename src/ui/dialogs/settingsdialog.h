#pragma once

#include "ui/dialogs/framelessdialog.h"

#include <QAbstractButton>
#include <QSize>
#include <QStringList>
#include <QVector>

class QCheckBox;
class QComboBox;
class QPaintEvent;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QSlider;
class QSpinBox;
class QStackedWidget;
class QToolButton;
class QWidget;

// 图片 URL 页的分享服务总开关：自绘胶囊轨道 + 滑块，跟随主题重绘。
class UrlServiceSwitch : public QAbstractButton
{
    Q_OBJECT

public:
    explicit UrlServiceSwitch(QWidget *parent = nullptr);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
};

// 分类设置窗口：左侧自绘导航 + 右侧分组设置页（FramelessDialog，四周可拉伸）。
//
// 导航顺序固定为「行为 → 外观与窗口 → 文件关联 → 大模型 → 图片 URL」：按基础重要性
// 排列，图片 URL 这类进阶能力放最后，不抢基础设置的位置。每项是自绘图标 + 文字，
// 选中态用强调色浅底。
//
// - 行为：即改即生效（开机自启动 / 点击叉号收进托盘或直接退出）
// - 外观与窗口：即改即生效（主题 / 各级字号 / 窗口 / AI 浮层尺寸 / 工具栏按钮）
// - 文件关联：内嵌 AssocPanel，应用即写注册表
// - 大模型：批量保存（URL / 模型 / Key）
// - 图片 URL：即改即生效（分享服务端口 / 有效期 / 大小上限 / 复制格式 / 隐私）
class SettingsDialog : public FramelessDialog
{
    Q_OBJECT

public:
    enum Page
    {
        PageBehavior = 0,
        PageAppearance = 1,
        PageAssoc = 2,
        PageModel = 3,
        PageUrlShare = 4
    };

    explicit SettingsDialog(QWidget *parent = nullptr);

    // 外观勾选的初始状态（来自主窗口对应 QAction）
    void setAppearanceState(bool toolbar, bool filmstrip, bool pin, bool closeToTray,
                            bool recursive = false, int folderMaxImages = 5000);
    // 工具栏按钮清单（三个列表按下标一一对应；分类用顶部菜单名：文件/查看/图像/工具）
    void setToolbarButtons(const QStringList &ids, const QStringList &labels,
                           const QStringList &cats);
    // 切到指定分类页（见 Page 枚举）
    void showPage(int index);
    int pageCount() const;

signals:
    void themeRequested(const QString &id);
    void toolbarRequested(bool on);
    void filmstripRequested(bool on);
    void pinRequested(bool on);
    void closeToTrayRequested(bool on);
    void autoStartRequested(bool on);
    void recursiveFolderRequested(bool on);
    void folderMaxImagesRequested(int limit); // 0 表示不设上限
    void toolbarLayoutChanged();              // 工具栏按钮勾选变化，主窗口重建工具栏
    void aiCardLayoutChanged();               // 浮层卡宽 / 高变化，浮层立即按新尺寸重排

private:
    void buildNav();
    void buildBehaviorPage();
    void buildUrlSharePage();
    void buildAppearancePage();
    void buildAssocPage();
    void buildModelPage();
    void saveUrlShareSettings();
    void updateUrlShareStatus();
    void addPage(const QString &icon, const QString &text, QWidget *page);
    void refreshNavIcons();
    void saveAll();

    QWidget *m_nav = nullptr;
    QStackedWidget *m_pages = nullptr;
    QVector<QToolButton *> m_navBtns;
    QWidget *m_modelPage = nullptr;

    // 行为页
    QCheckBox *m_chkAutoStart = nullptr;
    QRadioButton *m_radioTray = nullptr;
    QRadioButton *m_radioQuit = nullptr;

    // 图片 URL 页
    UrlServiceSwitch *m_urlServiceSwitch = nullptr;
    QLabel *m_urlStatus = nullptr;
    QSpinBox *m_urlPort = nullptr;
    QLineEdit *m_urlPublicBase = nullptr;
    QRadioButton *m_urlSharePerImage = nullptr;
    QRadioButton *m_urlShareFolder = nullptr;
    QRadioButton *m_urlLinkViewer = nullptr;
    QRadioButton *m_urlLinkRaw = nullptr;
    QComboBox *m_urlExpiry = nullptr;
    QComboBox *m_urlMaxSize = nullptr;
    QRadioButton *m_urlRegenRevoke = nullptr;
    QRadioButton *m_urlRegenKeep = nullptr;
    QCheckBox *m_urlStripExif = nullptr;
    QRadioButton *m_urlCopyPlain = nullptr;
    QRadioButton *m_urlCopyMarkdown = nullptr;
    QCheckBox *m_urlRemember = nullptr;
    QLabel *m_urlRememberWarn = nullptr;
    QPushButton *m_urlClearBtn = nullptr;

    // 大模型页
    QLineEdit *m_aiUrl = nullptr;
    QLineEdit *m_aiModel = nullptr;
    QLineEdit *m_aiKey = nullptr;
    QLabel *m_aiHint = nullptr;
    QCheckBox *m_aiSystemProxy = nullptr;
    QCheckBox *m_aiTrustCert = nullptr;
    QLabel *m_tlsStatus = nullptr;

    // 外观页
    QComboBox *m_themeCombo = nullptr;
    QCheckBox *m_chkToolbar = nullptr;
    QCheckBox *m_chkFilmstrip = nullptr;
    QCheckBox *m_chkPin = nullptr;
    QCheckBox *m_chkRecursive = nullptr;
    QSpinBox *m_folderMaxImages = nullptr;
    QSlider *m_cardWidth = nullptr;
    QLabel *m_cardWidthVal = nullptr;
    QSlider *m_cardHeight = nullptr;
    QLabel *m_cardHeightVal = nullptr;
    // 字号阶梯：按 页面标题 / 条目标题 / 正文与控件 / 辅助信息 / 徽标标签 / 等宽文本 顺序
    QVector<QSpinBox *> m_fontSpins;
    QPushButton *m_fontReset = nullptr;
    // 工具栏按钮自定义：按分类分组（组头 QLabel + 勾选框网格）
    QGridLayout *m_tbGrid = nullptr;
    QStringList m_tbIds;

    QLabel *m_saveHint = nullptr;
    QPushButton *m_saveBtn = nullptr;
};
