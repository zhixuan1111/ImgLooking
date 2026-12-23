#pragma once

#include <QString>

// 「图片 URL」功能的可配置项（QSettings 的 urlshare/* 键）。
// 所有页面改动立即落盘；调用方每次读 loadSettings() 拿到最新值。
namespace urlshare
{

enum ShareMode
{
    SharePerImage = 0,
    ShareFolder = 1
};

enum LinkStyle
{
    LinkViewer = 0,
    LinkRaw = 1
};

struct Settings
{
    // 分享服务（内置本机 HTTP 服务）
    int port = 49300;   // 监听端口；被占用时自动尝试后续 9 个
    QString publicBase; // 对外访问地址（可选，如 http://host:port 或反代域名）
    // 总开关：关掉后面板激活不再自动拉起服务；生成链接时会自动重新打开
    bool serviceEnabled = true;
    // 分享方式：0=逐图随机 ID，1=整个文件夹按相对路径访问
    int shareMode = ShareFolder;
    // 默认链接形式：0=查看页（HTML），1=图片直链（原始图片字节）
    int linkStyle = LinkRaw;
    // 链接规则
    int expiryHours = 24; // 1 / 24 / 168
    int maxSizeMb = 20;   // 5 / 10 / 20 / 50
    bool keepOldOnRegen =
        false; // false=新链接成功后旧链接立即失效；true=保留至到期（每图最多 3 条）
    // 隐私与复制
    bool stripExif = true;         // 生成前移除 EXIF / 位置信息
    bool markdownCopy = false;     // 复制为 Markdown 图片语法
    bool rememberRecords = true;   // 重启后保留最近 50 条链接记录
    bool firstConfirmDone = false; // 首次生成时的公开提示是否已确认
};

Settings loadSettings();
void saveSettings(const Settings &s);

// 供设置页使用的可选值
inline const int kExpiryOptions[] = {1, 24, 168};
inline const int kSizeOptions[] = {5, 10, 20, 50};

} // namespace urlshare
