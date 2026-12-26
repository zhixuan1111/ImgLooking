#include "ui/style/stylesheet.h"

#include "ui/style/tokens.h"

#include <QColor>
#include <QStringList>

namespace style
{
namespace
{

struct Var
{
    const char *key;
    QString value;
};

QString sheetTemplate()
{
    // 说明：QSS 里不做圆角的地方只有弹出层（QMenu / QToolTip）——
    // 它们是独立顶层窗口，圆角会在四角漏出窗口背景，反而更脏。
    return QStringLiteral(R"(
/* ---------- 基础 ---------- */
QWidget { color: @text@; }
/* 无边框窗口内容四边内缩 1px（MainWindow::setupFramelessChrome），
   露出的这一环用 frame 色，让窗口边界在相近背景上也分得清 */
QMainWindow { background: @frame@; }
QDialog { background: @window@; }
QScrollArea { border: none; background: transparent; }

/* ---------- 菜单栏 ---------- */
QMenuBar { background: @window@; border-bottom: 1px solid @border@; padding: 2px 4px; }
QMenuBar::item { padding: 6px 10px; border-radius: 6px; background: transparent; }
QMenuBar::item:selected { background: @hover@; }
QMenuBar::item:pressed { background: @pressed@; }

/* ---------- 菜单 ---------- */
QMenu { background: @surface@; border: 1px solid @border@; padding: 6px; }
QMenu::item { padding: 6px 26px 6px 24px; border-radius: 5px; }
QMenu::item:selected { background: @sel@; color: @selText@; }
QMenu::item:disabled { color: @faint@; }
QMenu::separator { height: 1px; background: @border@; margin: 5px 8px; }

/* ---------- 工具栏 ---------- */
QToolBar { background: @window@; border: none; border-bottom: 1px solid @border@;
           spacing: 2px; padding: 4px 6px; }
QToolBar::separator { width: 1px; background: @border@; margin: 5px 6px; }
QToolButton { background: transparent; border: none; border-radius: 6px; padding: 5px; }
QToolButton:hover { background: @hover@; }
QToolButton:pressed { background: @pressed@; }
QToolButton:checked { background: @sel@; }
QToolButton:checked:hover { background: @sel@; }
QToolButton:disabled { background: transparent; }

/* ---------- 状态栏 ---------- */
QStatusBar { background: @window@; border-top: 1px solid @border@; }
QStatusBar::item { border: none; }
QStatusBar QLabel { color: @muted@; font-size: @fontSmall@px; }

/* ---------- 文字层次（用动态属性声明语义，不写死字号颜色） ---------- */
/* 五档阶梯：@fontPage@ 16 / @fontItem@ 14 / @fontBody@ 13 / @fontSmall@ 12 / @fontHint@ 11
   11px 仅限徽标、胶囊、角标这类极短标签，整句说明一律 12px 起 */
QLabel[dim="true"] { color: @muted@; }
QLabel[role="hint"] { color: @faint@; font-size: @fontSmall@px; }
QLabel[role="secondary"] { color: @muted@; font-size: @fontSmall@px; }
QLabel[role="title"] { color: @text@; font-weight: 500; }
QLabel[role="chip"] { background: @accentSoft@; color: @onAccentSoft@;
                      border-radius: @radiusChip@px; padding: 2px 8px; font-size: @fontHint@px; }

/* ---------- 容器角色 ---------- */
QFrame[role="card"] { background: @surface@; border: 1px solid @border@;
                      border-radius: @radiusCard@px; }
QFrame[role="brandBar"] { background: @accent@; border: none;
                          border-radius: 2px; }
QFrame[role="hairline"] { background: @border@; border: none; max-height: 1px; min-height: 1px; }
/* 可点击的信息胶囊（如「保存到 …」）：常态像静态标签，悬停才露出可点的边框 */
QFrame[role="chipButton"] { background: @surfaceAlt@; border: 1px solid @border@;
                            border-radius: @radiusChip@px; }
QFrame[role="chipButton"][hover="true"] { border-color: @borderStrong@; }
/* 二进制查看器的「高亮」过滤组：标题与三只勾选框同处一个圆角容器，
   标题不再是缩小的灰色小字，避免层级看着错乱 */
QFrame#hexFilterGroup { background: @surfaceAlt@; border: 1px solid @borderStrong@;
                        border-radius: @radiusChip@px; }
QLabel#hexFilterTitle { color: @muted@; font-size: @fontBody@px; font-weight: 600;
                        padding-right: 2px; }

/* ---------- 无边框窗口的自绘按钮 ---------- */
QWidget#winButtons { background: transparent; }
QToolButton#winBtn { border: none; border-radius: 0; padding: 0; margin: 0;
                     background: transparent; }
QToolButton#winBtn:hover { background: @hover@; }
QToolButton#winBtn:pressed { background: @pressed@; }
QToolButton#winBtn:checked { background: @sel@; }
QToolButton#winBtn:checked:hover { background: @sel@; }
QToolButton#winClose:hover { background: @danger@; }
QToolButton#winClose:pressed { background: @danger@; }

/* ---------- 无边框对话框（FramelessDialog）：大圆角 + 紫色品牌竖条 ---------- */
QDialog#framelessDialog { background: transparent; }
QFrame#dialogFrame { background: @surface@; border: 1px solid @border@;
                     border-radius: 14px; }
QFrame#dialogTitle { background: @window@; border: none; border-bottom: 1px solid @border@;
                     border-top-left-radius: 14px; border-top-right-radius: 14px; }
QLabel#dialogTitleText { color: @text@; font-weight: 600; font-size: @fontItem@px; }
QToolButton#dialogClose { border: none; border-radius: 0; border-top-right-radius: 14px;
                          padding: 0; margin: 0; background: transparent; }
QToolButton#dialogClose:hover { background: @danger@; }
QToolButton#dialogClose:pressed { background: @danger@; }

/* ---------- 设置窗口：左侧导航 + 右侧分组页 ---------- */
/* 导航独立铺一层浅底，与右侧白底内容区分开；
   条目做成紧凑横排（16px 图标 + 13px 文字），不再用大号居中块占高度 */
QFrame#settingsNav { background: @surfaceAlt@; border: none;
                     border-right: 1px solid @border@;
                     border-bottom-left-radius: 14px; }
QToolButton#settingsNavBtn { background: transparent; border: none; border-radius: 6px;
                             padding: 5px 8px 5px 8px; color: @muted@;
                             font-size: @fontBody@px; text-align: left; }
QToolButton#settingsNavBtn:hover { background: @hover@; color: @text@; }
QToolButton#settingsNavBtn:checked { background: @accentSoft@; color: @onAccentSoft@;
                                     font-weight: 600; }
QStackedWidget#settingsPages { background: @surface@; }
QScrollArea#settingsScroll { background: transparent; }
QWidget#settingsPage { background: @surface@; }
/* 正文统一 13px（与三个面板一致）；提示是 12px 的辅助层次 */
QWidget#settingsPage QLabel, QWidget#settingsPage QCheckBox { font-size: @fontBody@px; }
QWidget#settingsPage QLabel[role="hint"] { font-size: @fontSmall@px; color: @faint@; }
QWidget#settingsPage QLabel#settingsPageTitle { color: @text@; font-size: @fontPage@px; font-weight: 600; }
QWidget#settingsPage QLabel#settingsSection { color: @muted@; font-size: @fontBody@px;
                                             font-weight: 600; padding-left: 2px; }
QWidget#settingsPage QLabel#settingsGroup { color: @muted@; font-size: @fontBody@px;
                                            font-weight: 600; }
QWidget#settingsPage QLabel#settingsValue, QWidget#settingsPage QLabel#settingsFontVal {
    color: @muted@; font-size: @fontSmall@px; }
/* 字号网格的档位名：紧凑、右对齐，与 spinbox 贴成一行 */
QWidget#settingsPage QLabel[compact="true"] { font-size: @fontBody@px; color: @muted@; }
QFrame#settingsCard { background: @window@; border: 1px solid @border@;
                      border-radius: 10px; }
QFrame#settingsFooter { background: @window@; border: none;
                        border-top: 1px solid @border@;
                        border-bottom-left-radius: 14px;
                        border-bottom-right-radius: 14px; }
QSlider::groove:horizontal { height: 4px; background: @border@; border-radius: 2px; }
QSlider::sub-page:horizontal { background: @accent@; border-radius: 2px; }
QSlider::handle:horizontal { background: @surface@; border: 2px solid @accent@;
                             width: 12px; height: 12px; margin: -6px 0;
                             border-radius: 8px; }
QSlider::handle:horizontal:hover { border-color: @accentHover@; }

/* ---------- 停靠面板 ---------- */
QDockWidget { color: @text@; background: @window@; }
/* 面板内容区显式铺暖白：既遮住 QMainWindow 的 frame 色，也和四个 tab 页底色对齐。
   四个面板页是 QWidget 子类并已开 WA_StyledBackground，各自按下面的 objectName 规则绘制 */
QDockWidget > QWidget { background: @window@; }
/* 信息 / 直方图 / AI 三个面板底色，与图片 URL 面板统一为暖白，避免透出灰底压低文字对比度 */
QWidget#infoPanel, QWidget#histPanel, QWidget#aiPanel { background: @window@; }
/* 顶部合并导航：四页签 + 关闭同处 44px 一行，不再有单独的「信息」标题栏 */
QWidget#dockNav { background: @surface@; border-bottom: 1px solid @border@; }
QToolButton#dockNavBtn { border: none; border-bottom: 2px solid transparent; border-radius: 0;
                         background: transparent; color: @muted@; font-size: @fontBody@px;
                         padding: 0 7px; margin: 0; min-height: 0; }
QToolButton#dockNavBtn:hover { color: @text@; background: transparent; }
QToolButton#dockNavBtn:checked { color: @text@; font-weight: 600;
                                 border-bottom: 2px solid @accent@; }
QToolButton#dockBtn { border: none; border-radius: 0; padding: 0; margin: 0;
                      background: transparent; }
QToolButton#dockBtn:hover { background: @hover@; }
QToolButton#dockBtn:pressed { background: @pressed@; }

/* ---------- AI 浮层结果卡 / 工作台 ---------- */
/* 浮层卡是画布的子控件：卡片自己不铺大底，圆角外露出画布 */
QFrame#aiResultCard { background: @surface@; border: 1px solid @borderStrong@;
                      border-radius: @radiusCard@px; }
QLabel#aiCardTitle { color: @text@; font-weight: 600; font-size: @fontItem@px; }
QToolButton#aiCardClose { border: none; border-radius: @radiusChip@px; padding: 0; margin: 0;
                          background: transparent; }
QToolButton#aiCardClose:hover { background: @hover@; }
QToolButton#aiCardClose:pressed { background: @pressed@; }
QLabel#aiCardBadge { background: @accentSoft@; color: @onAccentSoft@;
                     border-radius: @radiusChip@px; padding: 4px 8px;
                     font-size: @fontHint@px; }
QLabel#aiCardStatus { color: @muted@; font-size: @fontSmall@px; }
QLabel[aiState="error"] { color: @danger@; }
QPlainTextEdit#aiCardText, QPlainTextEdit#aiText { background: transparent; border: none;
                                                   padding: 0;
                                                   font-size: @fontBody@px;
                                                   selection-background-color: @sel@; }
QPushButton#aiCardBtn, QPushButton[compact="true"] { padding: 4px 10px;
                                                     font-size: @fontBody@px; }
QLabel#aiSectionTitle { color: @muted@; font-size: @fontBody@px; font-weight: 600; }

/* ---------- 图片 URL 面板（右侧停靠页） ---------- */
/* 接入统一字号阶梯：正文与控件 13，辅助/提示 12，徽标 11，URL 等宽 13，
   行名称与空状态标题 14，与信息 / 直方图 / AI 面板切页时基准一致 */
/* 面板底色用 window（暖白）而不是纯白，和列表框/详情卡的 surface 白底形成层级；
   搭配 WA_StyledBackground 才会真正绘制，避免漏出 QDockWidget 灰底 */
QWidget#urlPanel { background: @window@; }
QWidget#urlPanel QLabel[role="hint"] { color: @muted@; font-size: @fontSmall@px; }
QLabel#urlServiceStatus { color: @muted@; font-size: @fontBody@px; font-weight: 600; }
QLabel#urlServiceStatus[tone="idle"] { color: @muted@; font-weight: 500; }
QLabel#urlServiceStatus[tone="ok"] { color: @success@; }
QLabel#urlServiceStatus[tone="bad"] { color: @danger@; }
QPushButton#urlSettingsBtn { background: @surface@; border: 1px solid @border@;
                             border-radius: 8px; padding: 0 10px;
                             min-height: 28px; max-height: 28px;
                             font-size: @fontBody@px; color: @muted@; }
QPushButton#urlSettingsBtn:hover { border-color: @borderStrong@; color: @text@;
                                   background: @hover@; }
QPushButton#urlSettingsBtn[tone="danger"] { color: @danger@; border-color: @danger@; }
QLineEdit#urlInput { background: @input@; border: 1px solid @borderStrong@;
                     border-radius: 8px; padding: 0 10px; min-height: 0;
                     font-size: @fontBody@px; }
QLineEdit#urlInput:focus { border-color: @accent@; }
QLineEdit#urlInput[invalid="true"] { border-color: @danger@; }
QPushButton#urlLoadBtn { background: @accentSoft@; border: 1px solid @accent@;
                         border-radius: 8px; color: @onAccentSoft@; padding: 0 10px;
                         min-height: 28px; max-height: 28px;
                         font-size: @fontBody@px; font-weight: 600; }
QPushButton#urlLoadBtn:hover { border-color: @accentHover@; background: @accentSoft@; }
QPushButton#urlLoadBtn:pressed { background: @accent@; color: @onAccent@; }
QPushButton#urlLoadBtn:disabled { background: @surfaceAlt@; border-color: @border@;
                                  color: @faint@; }
QLabel#urlInputHint { color: @muted@; font-size: @fontSmall@px; padding: 6px 2px 0 2px; }
QLabel#urlInputHint[tone="ok"] { color: @success@; }
QLabel#urlInputHint[tone="error"] { color: @danger@; }
QLabel#urlListTitle { color: @muted@; font-size: @fontBody@px; font-weight: 600; }
QLabel#urlListCount { color: @faint@; font-size: @fontSmall@px; }
QFrame#urlList { background: @surface@; border: 1px solid @border@;
                 border-radius: 10px; }
QFrame#urlRow { background: transparent; border: none;
                border-bottom: 1px solid @border@; border-radius: 0; }
QFrame#urlRow[last="true"] { border-bottom: none; }
QFrame#urlRow:hover { background: @hover@; }
QFrame#urlRow[selected="true"] { background: @accentSoft@; }
QFrame#urlRow[selected="true"]:hover { background: @accentSoft@; }
QFrame#urlRow[first="true"][selected="true"] { border-top-left-radius: 9px;
                                                border-top-right-radius: 9px; }
QFrame#urlRow[last="true"][selected="true"] { border-bottom-left-radius: 9px;
                                              border-bottom-right-radius: 9px; }
QLabel#urlRowName { color: @text@; font-size: @fontItem@px; font-weight: 600; }
QLabel#urlBadge { background: @surfaceAlt@; color: @muted@;
                  border-radius: 8px; padding: 1px 7px; font-size: @fontHint@px; }
QLabel#urlBadge[accent="true"] { background: @accent@; color: @onAccent@; font-weight: 600; }
QLabel#urlMeta { color: @muted@; font-size: @fontBody@px; }
QLabel#urlRowLine { color: @muted@; font-size: @fontBody@px; }
QLabel#urlRowLine[tone="ok"] { color: @success@; font-weight: 500; }
QLabel#urlRowLine[tone="warn"] { color: @warning@; }
QLabel#urlRowLine[tone="danger"] { color: @danger@; }
QLabel#urlRowLine[tone="accent"] { color: @accent@; }
QProgressBar#urlProgress { background: @surfaceAlt@; border: none; border-radius: 2px;
                           height: 4px; }
QProgressBar#urlProgress::chunk { background: @accent@; border-radius: 2px; }
QPushButton#urlAuxBtn { background: transparent; border: none; color: @accent@;
                        padding: 0 2px; min-height: 0; font-size: @fontBody@px; }
QPushButton#urlAuxBtn:hover { color: @accentHover@; background: transparent; }
QPushButton#urlRowPrimary { background: @surface@; border: 1px solid @borderStrong@;
                            border-radius: 8px; padding: 0 10px; min-height: 0;
                            color: @text@; font-size: @fontBody@px; font-weight: 600; }
QPushButton#urlRowPrimary:hover { background: @hover@; }
QPushButton#urlRowPrimary:pressed { background: @pressed@; }
QPushButton#urlRowPrimary[accent="true"] { background: @primary@; border-color: @primary@;
                                           color: @onAccent@; }
QPushButton#urlRowPrimary[accent="true"]:hover { background: @primaryHover@;
                                                 border-color: @primaryHover@; }
QPushButton#urlRowPrimary[accent="true"]:pressed { background: @primaryPressed@;
                                                   border-color: @primaryPressed@; }
QPushButton#urlRowPrimary:disabled { background: @surfaceAlt@; border-color: @border@;
                                     color: @faint@; }
QFrame#urlConfirm { background: @surfaceAlt@; border: 1px solid @borderStrong@;
                    border-radius: 8px; }
QLabel#urlConfirmText { color: @text@; font-size: @fontBody@px; }
QPushButton#urlConfirmA, QPushButton#urlConfirmB, QPushButton#urlConfirmC {
    min-height: 26px; padding: 4px 12px; font-size: @fontBody@px; border-radius: 7px; }
QFrame#urlDetail { background: @window@; border: 1px solid @border@;
                   border-radius: 10px; }
QFrame#urlLinkBox { background: @input@; border: 1px solid @borderStrong@;
                    border-radius: 7px; }
QLineEdit#urlLinkEdit { background: transparent; border: none; border-radius: 0;
                        padding: 0 6px; min-height: 0; font-size: @fontMono@px;
                        font-family: "Consolas", "Cascadia Mono", monospace; }
QLineEdit#urlLinkEdit:disabled { background: transparent; color: @muted@; }
QPushButton#urlDetailCopy { background: @accentSoft@; border: none; border-radius: 6px;
                            padding: 0; min-height: 0; }
QPushButton#urlDetailCopy:hover { background: @accentSoft@; border: 1px solid @accent@; }
QLabel#urlDetailMeta { color: @muted@; font-size: @fontBody@px; }
QPushButton#urlDetailRegen { background: transparent; border: none; border-radius: 6px;
                             padding: 0 10px; min-height: 28px; font-size: @fontBody@px;
                             font-weight: 500; color: @accent@; }
QPushButton#urlDetailRegen:hover { background: @accentSoft@; border: none; }
QPushButton#urlDetailRegen:disabled { color: @faint@; background: transparent; }
QPushButton#urlDetailRevoke { background: transparent; border: none; border-radius: 6px;
                              padding: 0 10px; min-height: 28px; font-size: @fontBody@px;
                              font-weight: 500; color: @danger@; }
QPushButton#urlDetailRevoke:hover { background: @hover@; border: none; }
QFrame#urlFolderCard { background: @surface@; border: 1px solid @borderStrong@;
                       border-radius: 10px; }
QFrame#urlFolderLinkBox { background: @input@; border: 1px solid @borderStrong@;
                          border-radius: 7px; }
QLineEdit#urlFolderEdit { background: transparent; border: none; border-radius: 0;
                          padding: 0 6px; min-height: 0; font-size: @fontMono@px;
                          font-family: "Consolas", "Cascadia Mono", monospace; }
QPushButton#urlFolderCopy { background: @accentSoft@; border: none; border-radius: 6px;
                            padding: 0; min-height: 0; }
QPushButton#urlFolderCopy:hover { background: @accentSoft@; border: 1px solid @accent@; }
QLabel#urlFolderTitle { color: @text@; font-size: @fontBody@px; font-weight: 600; }
QLabel#urlFolderMeta { color: @muted@; font-size: @fontSmall@px; }
QPushButton#urlFolderGenBtn, QPushButton#urlFolderIndexBtn {
    background: transparent; border: none; border-radius: 6px;
    padding: 0 6px; min-height: 28px; font-size: @fontSmall@px;
    font-weight: 500; color: @accent@; }
QPushButton#urlFolderGenBtn:hover, QPushButton#urlFolderIndexBtn:hover {
    background: @accentSoft@; border: none; }
QPushButton#urlFolderGenBtn:disabled { color: @faint@; background: transparent; }
QPushButton#urlFolderRevokeBtn { background: transparent; border: none; border-radius: 6px;
                                 padding: 0 6px; min-height: 28px; font-size: @fontSmall@px;
                                 font-weight: 500; color: @danger@; }
QPushButton#urlFolderRevokeBtn:hover { background: @hover@; border: none; }
QLabel#urlEmptyTitle { color: @text@; font-weight: 600; font-size: @fontItem@px; }

/* 设置页「图片 URL」 */
QLabel#urlShareServerStatus { font-size: @fontSmall@px; color: @faint@; }
QLabel#urlShareServerStatus[tone="ok"] { color: @success@; }
QLabel#urlShareServerStatus[tone="bad"] { color: @danger@; }
QLabel#urlShareWarn { color: @danger@; font-size: @fontSmall@px; }

/* ---------- 分隔条 ---------- */
QSplitter::handle { background: @border@; }
QSplitter::handle:hover { background: @accent@; }

/* ---------- 选项卡：底部强调线，不要方框 ---------- */
/* QTabBar 必须自己铺底色：它不画背景时，样式引擎画的那层会一路透到
   QMainWindow 的 frame 色（外圈 1px 那层），在右侧面板上就是一条灰带 */
QTabBar { background: @surface@; }
QTabWidget::pane { border: 1px solid @border@; background: @surface@;
                   border-radius: @radiusCard@px; }
QTabBar::tab { background: transparent; padding: 7px 14px; margin-right: 2px;
               border: none; border-bottom: 2px solid transparent; color: @muted@;
               font-size: @fontBody@px; font-weight: 600;
               border-top-left-radius: @radiusChip@px; border-top-right-radius: @radiusChip@px; }
QTabBar::tab:selected { color: @text@; border-bottom: 2px solid @accent@; }
QTabBar::tab:hover { color: @text@; background: @hover@; }
QTabBar::tab:selected:hover { background: transparent; }
/* 右侧面板要挤下四个页签（信息 / 直方图 / AI / 图片 URL），窄宽度下收紧一点 */
/* 右侧面板：页签并进顶部导航后，内容区不再需要页签条与卡片外框 */
QTabWidget#dockTabs { background: @surface@; }
QTabWidget#dockTabs::pane { border: none; border-radius: 0; background: @surface@; }
/* 局域网传图面板的两个页签：内容自带卡片，不需要额外外框 */
QTabWidget#lanTabs { background: transparent; }
QTabWidget#lanTabs::pane { border: none; background: transparent; }
QLabel[role="qrCard"] { background: @surfaceAlt@; border: 1px solid @border@;
                        border-radius: @radiusChip@px; color: @muted@; font-size: @fontSmall@px; }

/* ---------- 列表 / 表格：白底 + 发丝分隔，靠留白而不是格子线 ---------- */
QListWidget, QTreeWidget, QTableWidget {
    background: @input@; alternate-background-color: @rowAlt@;
    border: 1px solid @border@; border-radius: 10px;
    selection-background-color: @sel@; selection-color: @selText@;
    outline: none;
}
QHeaderView::section { background: @surface@; color: @faint@; padding: 6px 8px;
                       border: none; border-bottom: 1px solid @border@;
                       font-size: @fontSmall@px; font-weight: 600; }
QTableWidget::item, QTreeWidget::item, QListWidget::item { padding: 3px 6px; border: none; }

/* ---------- 输入控件 ---------- */
QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox {
    background: @input@; border: 1px solid @border@; border-radius: @radiusControl@px;
    padding: 4px 8px; min-height: 22px; font-size: @fontBody@px;
    selection-background-color: @sel@; selection-color: @selText@;
}
QTableWidget, QTreeWidget, QListWidget { font-size: @fontBody@px; }
QLineEdit:hover, QSpinBox:hover, QDoubleSpinBox:hover, QComboBox:hover {
    border-color: @borderStrong@;
}
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus {
    border-color: @accent@;
}
QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QComboBox:disabled {
    color: @faint@; background: @surfaceAlt@;
}
QComboBox::drop-down { border: none; width: 20px; }
QComboBox QAbstractItemView { background: @surface@; border: 1px solid @border@;
                              padding: 4px; outline: none;
                              selection-background-color: @sel@;
                              selection-color: @selText@; }

/* ---------- 按钮：主操作用 primary（绿），普通操作是白底细边 ---------- */
QPushButton { background: @surface@; border: 1px solid @border@;
              border-radius: @radiusControl@px; font-size: @fontBody@px;
              padding: 6px 15px; min-height: 22px; color: @text@; }
QPushButton:hover { background: @hover@; border-color: @borderStrong@; }
QPushButton:pressed { background: @pressed@; }
QPushButton:default { border-color: @primary@; }
QPushButton:disabled { color: @faint@; background: @surfaceAlt@; border-color: @border@; }
QPushButton[accent="true"] { background: @primary@; border-color: @primary@;
                             color: @onAccent@; font-weight: 500; }
QPushButton[accent="true"]:hover { background: @primaryHover@; border-color: @primaryHover@; }
QPushButton[accent="true"]:pressed { background: @primaryPressed@;
                                     border-color: @primaryPressed@; }
/* 可勾选的 accent 按钮（如传图面板「允许接收」开关）：选中 = 实心强调 */
QPushButton[accent="true"]:checked { background: @primary@; border-color: @primary@; }
QPushButton[accent="true"]:checked:hover { background: @primaryHover@; }
/* Qt5.15 QSS 不支持 :unchecked（实测两态同色），开关类按钮用动态属性 on 驱动 */
QPushButton[accent="true"][on="false"] { background: @surfaceAlt@; border-color: @border@;
                                         color: @muted@; }
QPushButton[accent="true"]:disabled { background: @border@; border-color: @border@;
                                      color: @faint@; }

/* ---------- 勾选 / 单选 ---------- */
QCheckBox, QRadioButton { spacing: 7px; }
/* 指示器必须给全 background/image：样式表一旦触碰 ::indicator，
   原生绘制就被接管，缺项会画成“看不见的空框” */
QCheckBox::indicator, QRadioButton::indicator {
    width: 15px; height: 15px; border: 1px solid @borderStrong@;
    border-radius: 4px; background: @input@;
}
QCheckBox::indicator:hover, QRadioButton::indicator:hover { border-color: @accent@; }
QCheckBox::indicator:checked, QCheckBox::indicator:indeterminate {
    background: @accent@; border-color: @accent@;
}
QCheckBox::indicator:checked { image: url(:/check.png); }
QCheckBox::indicator:indeterminate { image: url(:/dash.png); }
QCheckBox::indicator:disabled, QRadioButton::indicator:disabled {
    background: @surfaceAlt@; border-color: @border@;
}
QRadioButton::indicator { border-radius: 8px; }
QRadioButton::indicator:checked { background: @accent@; border-color: @accent@; }

/* ---------- 分组框 ---------- */
QGroupBox { border: 1px solid @border@; border-radius: 10px; margin-top: 12px;
            padding: 10px 10px 8px 10px; }
QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 5px; color: @muted@; }

/* ---------- 进度条：细胶囊 ---------- */
QProgressBar { border: none; border-radius: 7px; background: @surfaceAlt@;
               text-align: center; height: 14px; color: @muted@; font-size: @fontSmall@px; }
QProgressBar::chunk { background: @accent@; border-radius: 7px; }

/* ---------- 滚动条：无轨道、细手柄 ---------- */
QScrollBar:vertical { background: transparent; width: 10px; margin: 2px 2px 2px 0; }
QScrollBar::handle:vertical { background: @borderStrong@; border-radius: 5px; min-height: 28px; }
QScrollBar::handle:vertical:hover { background: @faint@; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 0 2px 2px 2px; }
QScrollBar::handle:horizontal { background: @borderStrong@; border-radius: 5px; min-width: 28px; }
QScrollBar::handle:horizontal:hover { background: @faint@; }
QScrollBar::add-line, QScrollBar::sub-line { height: 0; width: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }

/* ---------- 气泡提示 ---------- */
QToolTip { background: @surface@; color: @text@; border: 1px solid @borderStrong@;
           padding: 5px 8px; }
)");
}

} // namespace

QString stylesheet(const Tokens &t)
{
    const QVector<Var> vars = {
        {"@window@", t.window.name(QColor::HexRgb)},
        {"@surface@", t.surface.name(QColor::HexRgb)},
        {"@surfaceAlt@", t.surfaceAlt.name(QColor::HexRgb)},
        {"@rowAlt@", (t.rowAlt.isValid() ? t.rowAlt : t.surfaceAlt).name(QColor::HexRgb)},
        {"@input@", t.input.name(QColor::HexRgb)},
        {"@border@", t.border.name(QColor::HexRgb)},
        {"@borderStrong@", t.borderStrong.name(QColor::HexRgb)},
        {"@frame@", t.frame.name(QColor::HexRgb)},
        {"@text@", t.text.name(QColor::HexRgb)},
        {"@muted@", t.textMuted.name(QColor::HexRgb)},
        {"@faint@", t.textFaint.name(QColor::HexRgb)},
        {"@accent@", t.accent.name(QColor::HexRgb)},
        {"@accentHover@", t.accentHover.name(QColor::HexRgb)},
        {"@accentPressed@", t.accentPressed.name(QColor::HexRgb)},
        {"@onAccent@", t.onAccent.name(QColor::HexRgb)},
        {"@accentSoft@", t.accentSoft.name(QColor::HexRgb)},
        {"@onAccentSoft@", t.onAccentSoft.name(QColor::HexRgb)},
        {"@hover@", t.hover.name(QColor::HexRgb)},
        {"@pressed@", t.pressed.name(QColor::HexRgb)},
        {"@sel@", t.selection.name(QColor::HexRgb)},
        {"@selText@", t.selectionText.name(QColor::HexRgb)},
        {"@danger@", t.danger.name(QColor::HexRgb)},
        {"@success@", t.success.name(QColor::HexRgb)},
        {"@warning@", t.warning.name(QColor::HexRgb)},
        {"@primary@", t.primary.name(QColor::HexRgb)},
        {"@primaryHover@", t.primaryHover.name(QColor::HexRgb)},
        {"@primaryPressed@", t.primaryPressed.name(QColor::HexRgb)},
        {"@radiusCard@", QString::number(t.radiusCard)},
        {"@radiusControl@", QString::number(t.radiusControl)},
        {"@radiusChip@", QString::number(t.radiusChip)},
        {"@fontPage@", QString::number(t.fontPage)},
        {"@fontItem@", QString::number(t.fontItem)},
        {"@fontBody@", QString::number(t.fontBody)},
        {"@fontSmall@", QString::number(t.fontSmall)},
        {"@fontHint@", QString::number(t.fontHint)},
        {"@fontMono@", QString::number(t.fontMono)},
    };

    QString s = sheetTemplate();
    for (const Var &v : vars)
        s.replace(QLatin1String(v.key), v.value);
    return s;
}

} // namespace style
