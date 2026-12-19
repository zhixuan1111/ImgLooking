#pragma once

#include <QByteArray>
#include <QString>

// 剪贴板里的「代码」→ 图片。
// 这里只做两件事：认出剪贴板文本是 Mermaid / SVG 源码，并把它落成临时文件。
// 之后的显示、另存为、格式转换全部复用既有的「打开一个文件」管线，
// 不用为粘贴单独再造一套文档模型。
namespace clipboard {

enum class Kind {
    None,
    Svg,
    Mermaid,
};

// 去掉 Markdown 代码围栏（```mermaid … ``` / ~~~ … ~~~）与首尾空白。
// 从 ChatGPT / GitHub / 文档里复制出来基本都带围栏。
QString stripFences(const QString &text);

// 判断剪贴板文本是什么源码；None 表示不像代码（调用方可以再试剪贴板图片）
Kind detect(const QString &text);

// Mermaid 图类型（flowchart / sequenceDiagram / classDiagram …）。
// 不是 Mermaid 返回空；用于状态栏和标题上的一句说明。
QString mermaidType(const QString &text);

// 临时文件目录：<系统临时目录>/ImgLooking/clipboard
QString tempDir();

// 按内容哈希命名的临时文件名（如 paste-3f2a9c1b8d4e.mmd）。
// 同一段代码永远落到同一个文件：既不会覆盖前面粘贴的另一张图，
// 又能让「内容没变不重写」保住 mtime —— mermaid 渲染缓存按「内容哈希 + 源文件
// 修改时间」判定，重复粘贴同一段代码仍然能直接命中缓存。
QString tempFileName(const QByteArray &data, const QString &suffix);

// 写临时文件。内容与已有文件完全相同时不重写 —— mermaid 的渲染缓存按
// 「内容哈希 + 源文件修改时间」判定，重复粘贴同一段代码时能直接命中缓存，
// 省掉几秒的浏览器渲染。
bool writeTemp(const QByteArray &data, const QString &fileName, QString *path, QString *error);

// 是否落在剪贴板临时目录里（这类路径不进「最近打开」、不做文件夹扫描）
bool isTempPath(const QString &path);

// 清理临时目录里超过 daysOld 天没动过的粘贴残留。
// 启动时在后台延迟调用：文件按内容哈希命名，重复粘贴会按需重写，删除无损。
// 返回删掉的文件数；遍历一次目录的代价在毫秒级，不会拖慢启动。
int cleanupTempFiles(int daysOld = 3);

} // namespace clipboard
