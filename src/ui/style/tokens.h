#pragma once

#include <QColor>
#include <QString>
#include <QVector>

// ---------------------------------------------------------------------------
// 皮肤令牌（design token）
//
// 这一层只有**数据**，不含任何样式表语法，也不知道有哪些控件。
// 想换一套外观：在 tokens.cpp 的 builtins() 里加一条记录即可，其余代码不用动。
// 想改控件长相（圆角、内边距、悬停效果）：改 style/stylesheet.cpp，不碰这里。
// ---------------------------------------------------------------------------
namespace style {

struct Tokens
{
    QString id;   // 存进 QSettings 的键，如 "studio-light"
    QString name; // 「查看 → 外观」里显示的名字
    bool dark = false;

    // —— 表面：由外到内 ——
    QColor window;     // 窗口 / 菜单栏 / 工具栏 / 状态栏
    QColor surface;    // 卡片、菜单、浮层
    QColor surfaceAlt; // 次级底：普通按钮、表头、交替行
    QColor rowAlt;     // 表格交替行；无效时退回 surfaceAlt（想更轻就单独给值）
    QColor input;      // 输入框、列表、下拉
    QColor canvasBg;   // 画布空白区

    // —— 描边 ——
    QColor border;       // 常规分隔线，刻意低对比
    QColor borderStrong; // 需要明确边界时（输入框聚焦前的轮廓）
    QColor frame;        // 无边框窗口最外圈 1px

    // —— 文字三级层次 ——
    QColor text;
    QColor textMuted;  // 次要说明
    QColor textFaint;  // 提示、单位、占位

    // —— 强调色 ——
    QColor accent;        // 可直接当背景，配 onAccent
    QColor accentHover;
    QColor accentPressed;
    QColor onAccent;
    QColor accentSoft;    // 浅底：选中项、标签、勾选态
    QColor onAccentSoft;

    QColor success; // 在线 / 完成
    QColor warning;
    QColor danger;

    // —— 主操作色（确认按钮等“往前推”的动作），与 accent 分工：
    //    primary = 主按钮（设计稿里的绿），accent = 选中态/进度/品牌标记（紫） ——
    QColor primary;
    QColor primaryHover;
    QColor primaryPressed;

    // —— 交互态（非强调色控件的悬停/按下） ——
    QColor hover;
    QColor pressed;
    QColor selection;
    QColor selectionText;

    // —— 画布辅助 ——
    QColor plotBg;       // 直方图底
    QColor checkerA;     // 透明棋盘格
    QColor checkerB;
    QColor imageBorder;
    QColor placeholder;  // 空状态图标

    // —— 度量（像素） ——
    int radiusCard = 12;    // 卡片、对话框
    int radiusControl = 8;  // 按钮、输入框
    int radiusChip = 5;     // 小标签、菜单项
    // 统一字号阶梯（100% 缩放下逻辑像素；外观页可按级别覆盖）
    int fontPage = 16;      // L1 页面标题（设置页 / 关于）
    int fontItem = 14;      // L2 条目标题（对话框标题 / 行名称 / 空状态标题）
    int fontBody = 13;      // L3/L4 区块标题、正文与所有可操作控件
    int fontSmall = 12;     // L5 辅助信息（提示语 / 表头 / 计数 / 刻度）
    int fontHint = 11;      // L6 微型标签（徽标 / 胶囊 / 角标）
    int fontMono = 13;      // 等宽文本（URL / Hex）
    int rowHeight = 26;

    // 旧字段：基准字号现由 fontBody 换算（px × 0.75 = pt），保留仅作回退
    qreal fontPt = 9.75;

    // 字族候选，逗号分隔，按优先级回退：前面的管拉丁字形，后面的管中文。
    // 留空表示完全跟随系统默认字体。
    QString fontFamily;
};

const QVector<Tokens> &builtins();

// 找不到时返回 nullptr；"dark" / "light" 两个旧名字会被映射到对应新皮肤
const Tokens *find(const QString &id);
QString canonicalId(const QString &id);

} // namespace style
