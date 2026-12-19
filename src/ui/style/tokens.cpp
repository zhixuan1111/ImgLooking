#include "ui/style/tokens.h"

namespace style
{
namespace
{

// 工作室 · 浅色：参考设计稿的暖白底 + 大圆角 + 双色动作线
// （绿 = 主操作，紫 = 选中态/进度/品牌标记）
Tokens studioLight()
{
    Tokens t;
    t.id = QStringLiteral("studio-light");
    t.name = QStringLiteral("暖白 · 浅色");
    t.dark = false;

    t.window = QColor(0xf6, 0xf5, 0xf2);
    t.surface = QColor(0xff, 0xff, 0xff);
    t.surfaceAlt = QColor(0xf0, 0xef, 0xea);
    t.input = QColor(0xff, 0xff, 0xff);
    t.canvasBg = QColor(0xf1, 0xf0, 0xea);

    t.border = QColor(0xe6, 0xe3, 0xdc);
    t.borderStrong = QColor(0xd5, 0xd1, 0xc7);
    t.frame = QColor(0xcf, 0xcb, 0xc1);

    t.text = QColor(0x23, 0x23, 0x1f);
    t.textMuted = QColor(0x6a, 0x68, 0x62);
    t.textFaint = QColor(0x94, 0x91, 0x8a);

    t.accent = QColor(0x7c, 0x72, 0xe0);
    t.accentHover = QColor(0x6e, 0x64, 0xdc);
    t.accentPressed = QColor(0x5b, 0x52, 0xc8);
    t.onAccent = QColor(0xff, 0xff, 0xff);
    t.accentSoft = QColor(0xec, 0xea, 0xfb);
    t.onAccentSoft = QColor(0x42, 0x3a, 0x96);

    t.primary = QColor(0x1e, 0x9e, 0x6f);
    t.primaryHover = QColor(0x17, 0x8a, 0x60);
    t.primaryPressed = QColor(0x11, 0x72, 0x50);

    t.success = QColor(0x14, 0x87, 0x6b);
    t.warning = QColor(0xb0, 0x75, 0x14);
    t.danger = QColor(0xc4, 0x40, 0x3e);

    t.hover = QColor(0xf0, 0xef, 0xea);
    t.pressed = QColor(0xe7, 0xe5, 0xde);
    t.selection = t.accentSoft;
    t.selectionText = t.onAccentSoft;

    t.plotBg = QColor(0xff, 0xff, 0xff);
    t.checkerA = QColor(0xff, 0xff, 0xff);
    t.checkerB = QColor(0xed, 0xeb, 0xe5);
    t.imageBorder = QColor(0, 0, 0, 45);
    t.placeholder = QColor(0xc6, 0xc2, 0xb8);
    return t;
}

// 工作室 · 深色：同一套语言的黑底版本，避免浅色在夜间刺眼
Tokens studioDark()
{
    Tokens t;
    t.id = QStringLiteral("studio-dark");
    t.name = QStringLiteral("暖黑 · 深色");
    t.dark = true;

    t.window = QColor(0x15, 0x15, 0x14);
    t.surface = QColor(0x1c, 0x1c, 0x1a);
    t.surfaceAlt = QColor(0x24, 0x24, 0x22);
    t.input = QColor(0x1b, 0x1b, 0x19);
    t.canvasBg = QColor(0x13, 0x13, 0x12);

    t.border = QColor(0x31, 0x31, 0x2d);
    t.borderStrong = QColor(0x43, 0x43, 0x3d);
    t.frame = QColor(0x3c, 0x3c, 0x37);

    t.text = QColor(0xec, 0xea, 0xe3);
    t.textMuted = QColor(0xa5, 0xa2, 0x9a);
    t.textFaint = QColor(0x78, 0x76, 0x6f);

    t.accent = QColor(0x8a, 0x80, 0xec);
    t.accentHover = QColor(0x9a, 0x92, 0xf4);
    t.accentPressed = QColor(0x6f, 0x66, 0xdc);
    t.onAccent = QColor(0xff, 0xff, 0xff);
    t.accentSoft = QColor(0x2e, 0x2a, 0x5e);
    t.onAccentSoft = QColor(0xd9, 0xd4, 0xfb);

    t.primary = QColor(0x27, 0xb2, 0x7c);
    t.primaryHover = QColor(0x3b, 0xc2, 0x8c);
    t.primaryPressed = QColor(0x1e, 0x96, 0x68);

    t.success = QColor(0x4f, 0xc3, 0xa1);
    t.warning = QColor(0xe0, 0xa6, 0x3c);
    t.danger = QColor(0xe8, 0x73, 0x72);

    t.hover = QColor(0x26, 0x26, 0x24);
    t.pressed = QColor(0x2e, 0x2e, 0x2b);
    t.selection = t.accentSoft;
    t.selectionText = t.onAccentSoft;

    t.plotBg = QColor(0x17, 0x17, 0x16);
    t.checkerA = QColor(0x19, 0x19, 0x18);
    t.checkerB = QColor(0x21, 0x21, 0x20);
    t.imageBorder = QColor(0, 0, 0, 110);
    t.placeholder = QColor(0x3a, 0x3a, 0x36);
    return t;
}

// 旧配色的深色皮肤：留着做回滚对照，数值与 0.5.0 完全一致
Tokens classicDark()
{
    Tokens t;
    t.id = QStringLiteral("classic-dark");
    t.name = QStringLiteral("经典 · 深色");
    t.dark = true;

    t.window = QColor(0x1b, 0x1d, 0x1f);
    t.surface = QColor(0x23, 0x26, 0x29);
    t.surfaceAlt = QColor(0x2a, 0x2d, 0x31);
    t.input = QColor(0x23, 0x26, 0x29);
    t.canvasBg = QColor(0x1b, 0x1d, 0x1f);

    t.border = QColor(0x38, 0x3c, 0x41);
    t.borderStrong = QColor(0x4a, 0x4f, 0x55);
    t.frame = QColor(0x52, 0x59, 0x63);

    t.text = QColor(0xd8, 0xdc, 0xe0);
    t.textMuted = QColor(0x9a, 0xa0, 0xa6);
    t.textFaint = QColor(0x76, 0x7c, 0x83);

    t.accent = QColor(0x3d, 0x8b, 0xfd);
    t.accentHover = QColor(0x5a, 0x9e, 0xff);
    t.accentPressed = QColor(0x2b, 0x6f, 0xd6);
    t.onAccent = QColor(0xff, 0xff, 0xff);
    t.accentSoft = QColor(0x2b, 0x5d, 0xa8);
    t.onAccentSoft = QColor(0xff, 0xff, 0xff);

    // 旧皮肤没有双色动作线，主操作就跟随自身强调色（蓝）
    t.primary = t.accent;
    t.primaryHover = t.accentHover;
    t.primaryPressed = t.accentPressed;

    t.success = QColor(0x38, 0xb2, 0x8a);
    t.warning = QColor(0xd8, 0x9b, 0x33);
    t.danger = QColor(0xc4, 0x2b, 0x1c);

    t.hover = QColor(0x2d, 0x31, 0x36);
    t.pressed = QColor(0x35, 0x39, 0x3e);
    t.selection = QColor(0x2f, 0x4a, 0x75);
    t.selectionText = QColor(0xff, 0xff, 0xff);

    t.plotBg = QColor(0x1f, 0x22, 0x25);
    t.checkerA = QColor(0x21, 0x23, 0x25);
    t.checkerB = QColor(0x2a, 0x2c, 0x2f);
    t.imageBorder = QColor(0, 0, 0, 110);
    t.placeholder = QColor(0x3a, 0x3e, 0x43);
    return t;
}

Tokens classicLight()
{
    Tokens t;
    t.id = QStringLiteral("classic-light");
    t.name = QStringLiteral("经典 · 浅色");
    t.dark = false;

    t.window = QColor(0xf4, 0xf5, 0xf7);
    t.surface = QColor(0xff, 0xff, 0xff);
    t.surfaceAlt = QColor(0xee, 0xf0, 0xf3);
    t.input = QColor(0xff, 0xff, 0xff);
    t.canvasBg = QColor(0xe8, 0xea, 0xed);

    t.border = QColor(0xd7, 0xdb, 0xe0);
    t.borderStrong = QColor(0xc3, 0xc9, 0xd0);
    t.frame = QColor(0x9a, 0xa1, 0xac);

    t.text = QColor(0x1c, 0x20, 0x24);
    t.textMuted = QColor(0x6b, 0x72, 0x80);
    t.textFaint = QColor(0x8d, 0x94, 0xa1);

    t.accent = QColor(0x2f, 0x6f, 0xd0);
    t.accentHover = QColor(0x27, 0x60, 0xb8);
    t.accentPressed = QColor(0x1f, 0x52, 0xa0);
    t.onAccent = QColor(0xff, 0xff, 0xff);
    t.accentSoft = QColor(0xcf, 0xe0, 0xfa);
    t.onAccentSoft = QColor(0x0c, 0x23, 0x40);

    // 旧皮肤没有双色动作线，主操作就跟随自身强调色（蓝）
    t.primary = t.accent;
    t.primaryHover = t.accentHover;
    t.primaryPressed = t.accentPressed;

    t.success = QColor(0x18, 0x7a, 0x5e);
    t.warning = QColor(0xa8, 0x6e, 0x12);
    t.danger = QColor(0xc4, 0x2b, 0x1c);

    t.hover = QColor(0xe6, 0xe9, 0xee);
    t.pressed = QColor(0xdc, 0xdf, 0xe4);
    t.selection = QColor(0xcf, 0xe0, 0xfa);
    t.selectionText = QColor(0x0c, 0x23, 0x40);

    t.plotBg = QColor(0xff, 0xff, 0xff);
    t.checkerA = QColor(0xff, 0xff, 0xff);
    t.checkerB = QColor(0xe6, 0xe9, 0xed);
    t.imageBorder = QColor(0, 0, 0, 70);
    t.placeholder = QColor(0xb9, 0xc0, 0xc8);
    return t;
}

// 净白 · 浅色 —— 取自「局域网传图」那张稿子：冷灰画布 + 纯白卡片 + 绿色主操作
// 紫色只做品牌条/进度/选中，不抢按钮的位置。
// 稿子里的数值是量出来的（#ebebeb 页面底、#1d9e75 绿、#7f77dd 紫、#1a1a1a 正文），
// 只有三级文字比稿子略深一档——稿子里的 #999 用在整窗正文上太虚，读久了累。
Tokens cleanLight()
{
    Tokens t;
    t.id = QStringLiteral("clean-light");
    t.name = QStringLiteral("净白 · 浅色");
    t.dark = false;

    t.window = QColor(0xf4, 0xf4, 0xf4);
    t.surface = QColor(0xff, 0xff, 0xff);
    t.surfaceAlt = QColor(0xf0, 0xf0, 0xf0);
    t.rowAlt = QColor(0xf7, 0xf7, 0xf7);
    t.input = QColor(0xff, 0xff, 0xff);
    t.canvasBg = QColor(0xeb, 0xeb, 0xeb);

    t.border = QColor(0xe4, 0xe4, 0xe4);
    t.borderStrong = QColor(0xcf, 0xcf, 0xcf);
    t.frame = QColor(0xb2, 0xb2, 0xb2);

    t.text = QColor(0x1a, 0x1a, 0x1a);
    t.textMuted = QColor(0x73, 0x73, 0x73);
    t.textFaint = QColor(0x9e, 0x9e, 0x9e);

    t.accent = QColor(0x7f, 0x77, 0xdd);
    t.accentHover = QColor(0x6f, 0x66, 0xd4);
    t.accentPressed = QColor(0x5f, 0x56, 0xc6);
    t.onAccent = QColor(0xff, 0xff, 0xff);
    t.accentSoft = QColor(0xef, 0xed, 0xfc);
    t.onAccentSoft = QColor(0x4a, 0x42, 0xa8);

    t.primary = QColor(0x1d, 0x9e, 0x75);
    t.primaryHover = QColor(0x18, 0x90, 0x70);
    t.primaryPressed = QColor(0x13, 0x7d, 0x61);

    t.success = QColor(0x1d, 0x9e, 0x75);
    t.warning = QColor(0xb0, 0x7a, 0x12);
    t.danger = QColor(0xd1, 0x49, 0x3f);

    t.hover = QColor(0xf2, 0xf2, 0xf2);
    t.pressed = QColor(0xe9, 0xe9, 0xe9);
    t.selection = t.accentSoft;
    t.selectionText = QColor(0x3d, 0x36, 0x99);

    t.plotBg = QColor(0xff, 0xff, 0xff);
    t.checkerA = QColor(0xff, 0xff, 0xff);
    t.checkerB = QColor(0xf1, 0xf1, 0xf1);
    t.imageBorder = QColor(0, 0, 0, 31);
    t.placeholder = QColor(0xc6, 0xc6, 0xc6);

    t.radiusCard = 12;
    t.radiusControl = 8;
    t.radiusChip = 6;
    t.fontPage = 16;
    t.fontItem = 14;
    t.fontBody = 13;
    t.fontSmall = 12;
    t.fontHint = 11;
    t.fontMono = 13;
    t.rowHeight = 26;
    t.fontPt = 9.75;
    t.fontFamily = QStringLiteral("Segoe UI, Noto Sans SC");
    return t;
}

// 净黑 · 深色 —— 同一套语言的夜间版，对比关系保持一致，不靠提高饱和度来提神
Tokens cleanDark()
{
    Tokens t;
    t.id = QStringLiteral("clean-dark");
    t.name = QStringLiteral("净黑 · 深色");
    t.dark = true;

    t.window = QColor(0x17, 0x18, 0x1a);
    t.surface = QColor(0x1e, 0x1f, 0x21);
    t.surfaceAlt = QColor(0x26, 0x28, 0x2b);
    t.rowAlt = QColor(0x23, 0x24, 0x27);
    t.input = QColor(0x1e, 0x1f, 0x21);
    t.canvasBg = QColor(0x12, 0x13, 0x14);

    t.border = QColor(0x2f, 0x31, 0x34);
    t.borderStrong = QColor(0x3e, 0x41, 0x45);
    t.frame = QColor(0x4a, 0x4d, 0x52);

    t.text = QColor(0xec, 0xec, 0xec);
    t.textMuted = QColor(0xa0, 0xa0, 0xa0);
    t.textFaint = QColor(0x6f, 0x70, 0x73);

    t.accent = QColor(0x8f, 0x88, 0xe8);
    t.accentHover = QColor(0x9f, 0x99, 0xf0);
    t.accentPressed = QColor(0x7c, 0x74, 0xd8);
    t.onAccent = QColor(0xff, 0xff, 0xff);
    t.accentSoft = QColor(0x2b, 0x2a, 0x44);
    t.onAccentSoft = QColor(0xcf, 0xcb, 0xf7);

    t.primary = QColor(0x22, 0xb1, 0x84);
    t.primaryHover = QColor(0x2c, 0xc2, 0x94);
    t.primaryPressed = QColor(0x1b, 0x96, 0x70);

    t.success = QColor(0x4d, 0xc9, 0xa0);
    t.warning = QColor(0xd9, 0xa0, 0x3c);
    t.danger = QColor(0xe8, 0x70, 0x6a);

    t.hover = QColor(0x24, 0x26, 0x29);
    t.pressed = QColor(0x2b, 0x2d, 0x31);
    t.selection = t.accentSoft;
    t.selectionText = QColor(0xd5, 0xd2, 0xfb);

    t.plotBg = QColor(0x1a, 0x1b, 0x1d);
    t.checkerA = QColor(0x1b, 0x1c, 0x1e);
    t.checkerB = QColor(0x21, 0x23, 0x26);
    t.imageBorder = QColor(0, 0, 0, 128);
    t.placeholder = QColor(0x44, 0x47, 0x4b);

    t.radiusCard = 12;
    t.radiusControl = 8;
    t.radiusChip = 6;
    t.fontPage = 16;
    t.fontItem = 14;
    t.fontBody = 13;
    t.fontSmall = 12;
    t.fontHint = 11;
    t.fontMono = 13;
    t.rowHeight = 26;
    t.fontPt = 9.75;
    t.fontFamily = QStringLiteral("Segoe UI, Noto Sans SC");
    return t;
}

// Fluent 白 · 浅色 —— 取自 F:\code\FluentQtWidgets-main（WinUI3 / Fluent Design
// 风格的 Qt 控件库）light 主题的实测数值：#f9f9f9 窗口底、#ffffff 卡片、
// #1f1f1f 正文；强调色用 WinUI 经典蓝 #0078d4（button.qss 里的
// rgba(0,120,215,…) 与官方色板一致）。语义色（成功/警告/危险）取自同一套
// button.qss 的 severity 配色（#0f7b0f / #9d5d00 / #c42b1c）。
// 控件不引库，只把它的色板翻译成本项目的 token；圆角收小（卡片 8 / 控件 5）
// 以贴近 Fluent 的方正气质，字体走 Segoe UI + 雅黑回退。
Tokens fluentLight()
{
    Tokens t;
    t.id = QStringLiteral("fluent-light");
    t.name = QStringLiteral("Fluent 白 · 浅色");
    t.dark = false;

    t.window = QColor(0xf9, 0xf9, 0xf9);     // Theme.cpp Window 249,249,249
    t.surface = QColor(0xff, 0xff, 0xff);    // Base 255,255,255
    t.surfaceAlt = QColor(0xf3, 0xf3, 0xf3); // AlternateBase 243,243,243
    t.rowAlt = QColor(0xf9, 0xf9, 0xf9);
    t.input = QColor(0xff, 0xff, 0xff);
    t.canvasBg = QColor(0xf3, 0xf3, 0xf3);

    // button.qss：普通边 rgba(0,0,0,0.073)、底边 rgba(0,0,0,0.183)
    t.border = QColor(0xeb, 0xeb, 0xeb);
    t.borderStrong = QColor(0xd1, 0xd1, 0xd1);
    t.frame = QColor(0xc2, 0xc2, 0xc2);

    t.text = QColor(0x1f, 0x1f, 0x1f);      // global.qss
    t.textMuted = QColor(0x61, 0x61, 0x61); // rgba(0,0,0,0.62)
    t.textFaint = QColor(0x9e, 0x9e, 0x9e); // rgba(0,0,0,0.36) 提亮一档保证可读

    t.accent = QColor(0x00, 0x78, 0xd4);        // WinUI 蓝
    t.accentHover = QColor(0x1a, 0x86, 0xd9);   // ThemeColorLight1
    t.accentPressed = QColor(0x00, 0x5f, 0xb8); // ThemeColorDark1
    t.onAccent = QColor(0xff, 0xff, 0xff);
    t.accentSoft = QColor(0xd8, 0xec, 0xf9);
    t.onAccentSoft = QColor(0x0c, 0x3b, 0x5e);

    // Fluent 没有第二动作色，主按钮跟随强调色（蓝），同 classic 家族的做法
    t.primary = t.accent;
    t.primaryHover = t.accentHover;
    t.primaryPressed = t.accentPressed;

    // button.qss severity 配色
    t.success = QColor(0x0f, 0x7b, 0x0f);
    t.warning = QColor(0x9d, 0x5d, 0x00);
    t.danger = QColor(0xc4, 0x2b, 0x1c);

    // TransparentPushButton hover rgba(0,0,0,9) ≈ #f6f6f6，稍加重到 #efefef
    // 保证低分屏上可感知；按下 #e9e9e9（TabCloseButton:hover 同值）
    t.hover = QColor(0xef, 0xef, 0xef);
    t.pressed = QColor(0xe9, 0xe9, 0xe9);
    t.selection = t.accentSoft;
    t.selectionText = t.onAccentSoft;

    t.plotBg = QColor(0xff, 0xff, 0xff);
    t.checkerA = QColor(0xff, 0xff, 0xff);
    t.checkerB = QColor(0xf0, 0xf0, 0xf0);
    t.imageBorder = QColor(0, 0, 0, 40);
    t.placeholder = QColor(0xc4, 0xc4, 0xc4);

    t.radiusCard = 8;
    t.radiusControl = 5;
    t.radiusChip = 4;
    t.fontPage = 16;
    t.fontItem = 14;
    t.fontBody = 13;
    t.fontSmall = 12;
    t.fontHint = 11;
    t.fontMono = 13;
    t.rowHeight = 26;
    t.fontPt = 9.75;
    t.fontFamily = QStringLiteral("Segoe UI, Microsoft YaHei UI, Noto Sans SC");
    return t;
}

} // namespace

const QVector<Tokens> &builtins()
{
    static const QVector<Tokens> list = {
        cleanLight(), fluentLight(), cleanDark(),    studioLight(),
        studioDark(), classicDark(), classicLight(),
    };
    return list;
}

QString canonicalId(const QString &id)
{
    // 0.5.0 及更早只存 "dark"/"light"，启动时映射到新家族，保住用户的选择
    if (id == QLatin1String("dark"))
        return QStringLiteral("studio-dark");
    if (id == QLatin1String("light"))
        return QStringLiteral("studio-light");
    return id;
}

const Tokens *find(const QString &id)
{
    const QString key = canonicalId(id);
    for (const Tokens &t : builtins())
    {
        if (t.id == key)
            return &t;
    }
    return nullptr;
}

} // namespace style
