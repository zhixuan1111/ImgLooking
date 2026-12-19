#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

// Windows 用户级文件关联（只写 HKCU，不需要管理员权限）：
//   注册 ProgID ImgLooking.Image → 把扩展名默认值指过去 → SHChangeNotify 刷新。
// 注意 Win10/11 的 FileExts\<ext>\UserChoice 由系统哈希保护、第三方无法可靠
// 覆写：这类扩展名在 state() 里标记为 Locked，需要在系统设置里手动改默认。
namespace assoc
{

// 分组定义：对话框 UI 与测试共用同一份清单
struct Group
{
    QString title;           // 分组标题（对话框显示）
    QStringList exts;        // 组内扩展名（小写、不带点）
    QStringList recommended; // 「恢复推荐选择」勾选的子集
};

QVector<Group> groups();

// 当前 exe 完整路径（关联命令行会写到这个路径；应用时总是重写，exe 挪位置后重新应用即自愈）
QString exePath();

enum class Status
{
    Ours,   // 已关联本程序（双击会打开 ImgLooking）
    Locked, // 存在用户级 UserChoice 且指向其他程序（写入不生效，需系统设置）
    None    // 无关联或默认值指向其他程序（写入后即生效）
};

struct ExtState
{
    Status status = Status::None;
    QString owner; // 当前归属的描述（ProgID / 程序名），None 时也有值
};

ExtState state(const QString &ext); // ext 不带点、大小写不限

// 应用变更：toAssociate 里的扩展名写入关联（同时重注册 ProgID 命令行、
// 登记进 OpenWithProgids 让本程序出现在系统「打开方式」/「默认应用」列表里），
// toRemove 里的清除本程序留下的关联（不动 UserChoice）。返回是否全部成功。
bool apply(const QStringList &toAssociate, const QStringList &toRemove, QString *error);

// 双击该扩展名的文件时，系统实际会用哪个程序打开（AssocQueryString 权威解析，
// 同时考虑 UserChoice 与 Classes）。返回 exe 完整路径；解析不出（AppX / 无关联）
// 返回空串。
QString effectiveHandler(const QString &ext);

// 实际生效的程序是否为本程序（apply 之后用来如实汇报哪些真的生效了）
bool isOursEffective(const QString &ext);

// 通知资源管理器刷新图标与关联缓存（应用成功后调用一次）
void refreshShell();

// 打开系统「默认应用」设置页（ms-settings:defaultapps），给 Locked 扩展名用
bool openDefaultAppsSettings();

} // namespace assoc
