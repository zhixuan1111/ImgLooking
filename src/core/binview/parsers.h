#pragma once

#include "binparse.h"

// parser_*.cpp 的内部声明；不要被 UI / 业务代码包含
namespace binview
{

bool parsePng(Reader &r, const Params &p, Result *out);
bool parseJpeg(Reader &r, const Params &p, Result *out);
bool parseBmp(Reader &r, const Params &p, Result *out);
bool parseH264(Reader &r, const Params &p, Result *out);
bool parseYuv(Reader &r, const Params &p, Result *out);

} // namespace binview
