#include "theme.h"

#include <QApplication>
#include <QFont>
#include <QPalette>
#include <QSettings>
#include <QStringList>
#include <QStyle>
#include <QStyleFactory>

#include "ui/style/stylesheet.h"

namespace theme {
namespace {

QString g_id;             // 空表示还没应用过
style::Tokens g_tokens;   // 当前生效令牌（皮肤默认 + 用户字号覆盖）
bool g_tokensReady = false;

const style::Tokens &fallbackTokens()
{
    const style::Tokens *t = style::find(defaultId());
    Q_ASSERT(t);
    return *t;
}

const style::Tokens &current()
{
    if (g_tokensReady)
        return g_tokens;
    if (g_id.isEmpty())
        return fallbackTokens();
    const style::Tokens *t = style::find(g_id);
    return t ? *t : fallbackTokens();
}

// 各级字号的安全范围（外观页滑杆与此处共用，防止极端值把界面挤坏）
constexpr int kPageMin = 14, kPageMax = 24;
constexpr int kItemMin = 12, kItemMax = 20;
constexpr int kBodyMin = 11, kBodyMax = 18;
constexpr int kSmallMin = 10, kSmallMax = 16;
constexpr int kHintMin = 9, kHintMax = 14;
constexpr int kMonoMin = 11, kMonoMax = 20;

FontSizes clampSizes(FontSizes s)
{
    s.page = qBound(kPageMin, s.page, kPageMax);
    s.item = qBound(kItemMin, s.item, kItemMax);
    s.body = qBound(kBodyMin, s.body, kBodyMax);
    s.small = qBound(kSmallMin, s.small, kSmallMax);
    s.hint = qBound(kHintMin, s.hint, kHintMax);
    s.mono = qBound(kMonoMin, s.mono, kMonoMax);
    return s;
}

// 皮肤默认值 + QSettings 里保存的用户覆盖
FontSizes readFontSizes(const style::Tokens &base)
{
    QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
    FontSizes d;
    d.page = base.fontPage > 0 ? base.fontPage : 16;
    d.item = base.fontItem > 0 ? base.fontItem : 14;
    d.body = base.fontBody > 0 ? base.fontBody : 13;
    d.small = base.fontSmall > 0 ? base.fontSmall : 12;
    d.hint = base.fontHint > 0 ? base.fontHint : 11;
    d.mono = base.fontMono > 0 ? base.fontMono : 13;
    d.page = st.value(QStringLiteral("ui/fontPage"), d.page).toInt();
    d.item = st.value(QStringLiteral("ui/fontItem"), d.item).toInt();
    d.body = st.value(QStringLiteral("ui/fontBody"), d.body).toInt();
    d.small = st.value(QStringLiteral("ui/fontSmall"), d.small).toInt();
    d.hint = st.value(QStringLiteral("ui/fontHint"), d.hint).toInt();
    d.mono = st.value(QStringLiteral("ui/fontMono"), d.mono).toInt();
    return clampSizes(d);
}

void applyPalette(QApplication &app, const style::Tokens &t)
{
    QPalette pal;
    pal.setColor(QPalette::Window, t.window);
    pal.setColor(QPalette::WindowText, t.text);
    pal.setColor(QPalette::Base, t.input);
    pal.setColor(QPalette::AlternateBase, t.surfaceAlt);
    pal.setColor(QPalette::ToolTipBase, t.surface);
    pal.setColor(QPalette::ToolTipText, t.text);
    pal.setColor(QPalette::Text, t.text);
    pal.setColor(QPalette::Button, t.surfaceAlt);
    pal.setColor(QPalette::ButtonText, t.text);
    pal.setColor(QPalette::BrightText, Qt::red);
    pal.setColor(QPalette::Link, t.accent);
    pal.setColor(QPalette::Highlight, t.selection);
    pal.setColor(QPalette::HighlightedText, t.selectionText);
    // 占位符（QLineEdit / QTextEdit）走 Mid，别让它掉到系统默认灰
    pal.setColor(QPalette::PlaceholderText, t.textFaint);
    pal.setColor(QPalette::Disabled, QPalette::Text, t.textFaint);
    pal.setColor(QPalette::Disabled, QPalette::ButtonText, t.textFaint);
    pal.setColor(QPalette::Disabled, QPalette::WindowText, t.textFaint);
    app.setPalette(pal);
}

} // namespace

void apply(QApplication &app, const QString &id)
{
    const style::Tokens *base = style::find(id);
    if (!base)
        base = style::find(defaultId());
    if (!base)
        return;
    g_id = base->id;

    // 复制一份并套上用户字号覆盖；后续 QSS 与自绘控件都读这份
    style::Tokens t = *base;
    const FontSizes fs = readFontSizes(*base);
    t.fontPage = fs.page;
    t.fontItem = fs.item;
    t.fontBody = fs.body;
    t.fontSmall = fs.small;
    t.fontHint = fs.hint;
    t.fontMono = fs.mono;
    g_tokens = t;
    g_tokensReady = true;

    // Fusion 是唯一能被 QSS 完全接管、且跨 Windows 版本表现一致的基样式
    if (!app.style() || app.style()->objectName().compare(QLatin1String("fusion"),
                                                          Qt::CaseInsensitive) != 0)
        app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    applyPalette(app, *base);

    // 基准字体跟随正文档（L4）：px × 0.75 = pt（96 DPI 下 13px ↔ 9.75pt），
    // 未在 QSS 显式声明字号的控件（菜单、工具栏、表格等）随正文档一起缩放
    QFont f = app.font();
    const qreal pt = t.fontBody > 0 ? qreal(t.fontBody) * 0.75
                                    : (base->fontPt > 0 ? base->fontPt : 9.75);
    f.setPointSizeF(pt);
    // 字族：皮肤可以给一串候选（拉丁排前面、中文排后面），空则完全跟随系统。
    // 候选里没有的字形交给后面的字体，Qt 会按顺序做回退。
    if (!base->fontFamily.isEmpty()) {
        QStringList families;
        for (const QString &one : base->fontFamily.split(QLatin1Char(','), Qt::SkipEmptyParts))
            families << one.trimmed();
        if (!families.isEmpty())
            f.setFamilies(families);
    }
    app.setFont(f);

    app.setStyleSheet(style::stylesheet(t));
    notifier()->notify();
}

void setTheme(QApplication &app, const QString &id)
{
    if (id == g_id && !app.styleSheet().isEmpty())
        return;
    apply(app, id);
}

FontSizes defaultFontSizes()
{
    return FontSizes();
}

FontSizes fontSizes()
{
    const style::Tokens *base = style::find(currentId());
    return readFontSizes(base ? *base : fallbackTokens());
}

void setFontSizes(const FontSizes &sizes)
{
    const FontSizes s = clampSizes(sizes);
    QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
    st.setValue(QStringLiteral("ui/fontPage"), s.page);
    st.setValue(QStringLiteral("ui/fontItem"), s.item);
    st.setValue(QStringLiteral("ui/fontBody"), s.body);
    st.setValue(QStringLiteral("ui/fontSmall"), s.small);
    st.setValue(QStringLiteral("ui/fontHint"), s.hint);
    st.setValue(QStringLiteral("ui/fontMono"), s.mono);
    st.sync();
    if (QCoreApplication::instance())
        apply(*qApp, currentId());
}

QVector<Info> available()
{
    QVector<Info> out;
    for (const style::Tokens &t : style::builtins())
        out.append(Info {t.id, t.name, t.dark});
    return out;
}

QString defaultId()
{
    return QStringLiteral("studio-light");
}

QString currentId()
{
    return g_id.isEmpty() ? defaultId() : g_id;
}

const style::Tokens &tokens()
{
    return current();
}

// ---------------------------------------------------------------------------
// 兼容层
// ---------------------------------------------------------------------------

void apply(QApplication &app, Mode m)
{
    apply(app, m == Mode::Dark ? QStringLiteral("studio-dark")
                               : QStringLiteral("studio-light"));
}

void setMode(QApplication &app, Mode m)
{
    const QString id = (m == Mode::Dark) ? QStringLiteral("studio-dark")
                                         : QStringLiteral("studio-light");
    if (id != currentId())
        apply(app, id);
}

Mode mode()
{
    return current().dark ? Mode::Dark : Mode::Light;
}

QString name(Mode m)
{
    return m == Mode::Dark ? QStringLiteral("深色") : QStringLiteral("浅色");
}

Mode fromName(const QString &n, Mode fb)
{
    if (n == QLatin1String("light") || n == QStringLiteral("浅色"))
        return Mode::Light;
    if (n == QLatin1String("dark") || n == QStringLiteral("深色"))
        return Mode::Dark;
    return fb;
}

// ---------------------------------------------------------------------------
// 取色
// ---------------------------------------------------------------------------

QColor bg() { return current().window; }
QColor panel() { return current().surface; }
QColor panelAlt() { return current().surfaceAlt; }
QColor border() { return current().border; }
QColor frame() { return current().frame; }
QColor text() { return current().text; }
QColor textDim() { return current().textMuted; }
QColor textFaint() { return current().textFaint; }
QColor accent() { return current().accent; }
QColor accentDim() { return current().accentSoft; }
QColor hover() { return current().hover; }
QColor pressed() { return current().pressed; }
QColor input() { return current().input; }
QColor selection() { return current().selection; }
QColor selectionText() { return current().selectionText; }
QColor canvasBg() { return current().canvasBg; }
QColor plotBg() { return current().plotBg; }
QColor checkerA() { return current().checkerA; }
QColor checkerB() { return current().checkerB; }
QColor imageBorder() { return current().imageBorder; }
QColor placeholderIcon() { return current().placeholder; }
QColor danger() { return current().danger; }
QColor success() { return current().success; }

Notifier *notifier()
{
    static Notifier n;
    return &n;
}

} // namespace theme
