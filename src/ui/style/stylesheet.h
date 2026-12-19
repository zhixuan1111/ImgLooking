#pragma once

#include <QString>

namespace style {

struct Tokens;

// 由令牌生成整份应用样式表。
// 这里是**唯一**放 QSS 的地方：改控件外观只改这个文件，不碰业务代码。
QString stylesheet(const Tokens &t);

} // namespace style
