#include "assoc.h"

#include "mermaid.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QSettings>
#include <QUrl>
#include <memory>

#ifdef Q_OS_WIN
#include <shlobj.h>
#include <shlwapi.h>
// MinGW 8.1 的 shlwapi.h 缺这个枚举值
#ifndef ASSOCF_NONE
#define ASSOCF_NONE 0x00000000
#endif
#endif

namespace assoc {

namespace {

// 注意：不能用 QStringLiteral 包这些常量——该宏要求字符串字面量
//（展开为 enum Size = sizeof(u"" str)，传变量直接编译错）。
const QString kProgId = QStringLiteral("ImgLooking.Image");
const QString kProgIdDesc = QStringLiteral("ImgLooking 图片查看器");
const QString kClasses = QStringLiteral("HKEY_CURRENT_USER\\Software\\Classes");

// HKCU\Software\Classes 的句柄；group 为空时直接在根上操作。
// 注意：注册表键的「默认值」在 QSettings 里用「键名 + 尾斜杠」访问。
class ClassesSettings
{
public:
    explicit ClassesSettings(const QString &group = QString())
        : m_settings(std::make_unique<QSettings>(kClasses,
                                                 QSettings::NativeFormat))
    {
        if (!group.isEmpty())
            m_settings->beginGroup(group);
    }
    QSettings *operator->() { return m_settings.get(); }
    QSettings *get() { return m_settings.get(); }

private:
    std::unique_ptr<QSettings> m_settings;
};

QString extKey(const QString &ext)
{
    return QStringLiteral(".") + ext;
}

// 扩展名当前归属的 ProgID（HKCU\Software\Classes\.ext 的默认值）
QString extProgId(ClassesSettings &c, const QString &ext)
{
    return c->value(extKey(ext) + QStringLiteral("/")).toString();
}

// ProgID 的可读描述（尽力而为；读不到就回退 ProgID 本身）
QString progIdDesc(ClassesSettings &c, const QString &progId)
{
    if (progId.isEmpty())
        return {};
    const QString desc = c->value(progId + QStringLiteral("/")).toString();
    return desc.isEmpty() ? progId : desc;
}

// FileExts\<ext>\UserChoice\ProgId —— Win8 起由系统哈希保护，第三方无法覆写
QString userChoiceProgId(const QString &ext)
{
    ClassesSettings fe(QStringLiteral("Software\\Microsoft\\Windows\\CurrentVersion\\"
                                      "Explorer\\FileExts\\.%1")
                           .arg(ext));
    return fe->value(QStringLiteral("UserChoice/ProgId")).toString();
}

#ifdef Q_OS_WIN
// 把本程序登记进 .ext\OpenWithProgids（REG_NONE 空值，与资源管理器自己的写法
// 一致）。这决定了本程序会不会出现在系统「打开方式」列表和「设置 → 默认应用」
// 的候选里——没有这一步，Win11 的默认应用页根本选不到 ImgLooking。
void setOpenWithEntry(const QString &ext, bool add)
{
    const std::wstring path =
        L"Software\\Classes\\." + ext.toStdWString() + L"\\OpenWithProgids";
    const std::wstring progId = kProgId.toStdWString();
    HKEY key = nullptr;
    if (add) {
        if (::RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr,
                              REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr,
                              &key, nullptr) == ERROR_SUCCESS) {
            ::RegSetValueExW(key, progId.c_str(), 0, REG_NONE, nullptr, 0);
            ::RegCloseKey(key);
        }
    } else if (::RegOpenKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, KEY_SET_VALUE,
                               &key) == ERROR_SUCCESS) {
        ::RegDeleteValueW(key, progId.c_str());
        ::RegCloseKey(key);
    }
}
#endif

} // namespace

QVector<Group> groups()
{
    QVector<Group> gs;
    gs << Group{ QStringLiteral("普通图片"),
                 { "jpg", "jpeg", "png", "gif", "webp", "bmp", "tif", "tiff",
                   "ico", "ppm" },
                 { "jpg", "jpeg", "png", "gif", "webp", "bmp", "tif", "tiff",
                   "ico", "ppm" } };
    gs << Group{ QStringLiteral("HEIF 家族"), { "heic", "heif", "hif" },
                 { "heic", "heif", "hif" } };
    gs << Group{ QStringLiteral("SVG"), { "svg" }, { "svg" } };
    gs << Group{ QStringLiteral("H.264 / H.265 I 帧"),
                 { "264", "265", "h264", "h265", "hevc", "iframe" },
                 { "264", "265", "h264", "h265", "hevc", "iframe" } };
    // 内置渲染库不可用时不在关联里出现（关联了也打不开）
    if (mermaid::canRender()) {
        gs << Group{ QStringLiteral("Mermaid 图"), { "mmd", "mermaid" },
                     QStringList() };
    }
    // 裸数据扩展名通用性强（.raw 尤其），默认不推荐关联
    gs << Group{ QStringLiteral("裸 YUV / RAW"),
                 { "yuv", "y4m", "raw", "i420", "nv12", "yuyv", "uyvy",
                   "yuv420p" },
                 QStringList() };
    gs << Group{ QStringLiteral("裸 RGB"),
                 { "rgb", "rgba", "bgr", "bgra", "argb", "abgr", "rgb565",
                   "bgr565", "rgb555", "bgr555" },
                 QStringList() };
    return gs;
}

QString exePath()
{
    // QCoreApplication 版本：core_test（不链 Widgets）也能用
    return QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
}

ExtState state(const QString &ext)
{
    ExtState st;
    const QString low = ext.toLower();
    ClassesSettings c;
    const QString clsProgId = extProgId(c, low);
    const QString ucProgId = userChoiceProgId(low);
    const QString ours = kProgId;

    // UserChoice 存在时它说了算（我们写的 Classes 默认值会被它盖住）
    if (!ucProgId.isEmpty()) {
        if (ucProgId.compare(ours, Qt::CaseInsensitive) == 0) {
            st.status = Status::Ours;
            st.owner = QStringLiteral("ImgLooking");
        } else {
            st.status = Status::Locked;
            st.owner = progIdDesc(c, ucProgId);
        }
        return st;
    }

    if (clsProgId.compare(ours, Qt::CaseInsensitive) == 0) {
        st.status = Status::Ours;
        st.owner = QStringLiteral("ImgLooking");
    } else if (!clsProgId.isEmpty()) {
        // 默认值指向别的 ProgID：写入我们的会直接生效（没有 UserChoice 挡路），
        // 所以状态仍是 None，只是把当前归属显示出来让用户心里有数
        st.status = Status::None;
        st.owner = progIdDesc(c, clsProgId);
    } else {
        st.status = Status::None;
        st.owner = QStringLiteral("无关联");
    }
    return st;
}

// 注册（或刷新）ProgID：描述、图标、open 命令行。
// 每次应用都整体重写一遍——exe 挪过位置也能自动修正到当前路径。
static void ensureProgId(ClassesSettings &c)
{
    const QString base = kProgId;

    const QString exe = exePath();
    c->setValue(base + QStringLiteral("/"), kProgIdDesc);
    c->setValue(base + QStringLiteral("/DefaultIcon"),
                exe + QStringLiteral(",0"));
    c->setValue(base + QStringLiteral("/shell/open/FriendlyAppName"),
                QStringLiteral("ImgLooking"));
    c->setValue(base + QStringLiteral("/shell/open/command/"),
                QStringLiteral("\"%1\" \"%2\"").arg(exe, QStringLiteral("%1")));
}

bool apply(const QStringList &toAssociate, const QStringList &toRemove,
           QString *error)
{
    auto fail = [&](const QString &msg) {
        if (error)
            *error = msg;
        return false;
    };

    ClassesSettings c;
    if (!c->isWritable())
        return fail(QStringLiteral("注册表 HKCU\\Software\\Classes 不可写"));

    ensureProgId(c);
    const QString ours = kProgId;

    for (const QString &extRaw : toAssociate) {
        const QString ext = extRaw.toLower();
        if (!ext.isEmpty()) {
            c->setValue(extKey(ext) + QStringLiteral("/"), kProgId);
#ifdef Q_OS_WIN
            setOpenWithEntry(ext, true);
#endif
        }
    }

    for (const QString &extRaw : toRemove) {
        const QString ext = extRaw.toLower();
        const QString cur = extProgId(c, ext);
        if (cur.compare(ours, Qt::CaseInsensitive) == 0) {
            // 只清我们留下的默认值（置空即解除），不动 UserChoice 和其他值
            c->setValue(extKey(ext) + QStringLiteral("/"), QString());
        }
#ifdef Q_OS_WIN
        setOpenWithEntry(ext, false);
#endif
    }

    c->sync();
    if (c->status() != QSettings::NoError)
        return fail(QStringLiteral("注册表写入失败（错误码 %1）")
                        .arg(int(c->status())));

    refreshShell();
    return true;
}

QString effectiveHandler(const QString &ext)
{
#ifdef Q_OS_WIN
    const std::wstring wext =
        (QStringLiteral(".") + ext.toLower()).toStdWString();
    wchar_t buf[1024];
    DWORD n = DWORD(sizeof(buf) / sizeof(buf[0]));
    const HRESULT hr = ::AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_EXECUTABLE,
                                           wext.c_str(), nullptr, buf, &n);
    return hr == S_OK ? QString::fromWCharArray(buf) : QString();
#else
    Q_UNUSED(ext);
    return {};
#endif
}

bool isOursEffective(const QString &ext)
{
    const QString exe = effectiveHandler(ext);
    return !exe.isEmpty() && exe.compare(exePath(), Qt::CaseInsensitive) == 0;
}

void refreshShell()
{
#ifdef Q_OS_WIN
    // SHCNE_ASSOCCHANGED：让资源管理器立刻重读关联、刷新图标。
    // 用 SHCNF_FLUSH（等通知处理完）而不是 NOWAIT，紧接着的 isOursEffective()
    // 校验才能读到新状态
    ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, nullptr,
                     nullptr);
#endif
}

bool openDefaultAppsSettings()
{
    return QDesktopServices::openUrl(
        QUrl(QStringLiteral("ms-settings:defaultapps")));
}

} // namespace assoc
