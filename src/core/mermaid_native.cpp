#include "core/mermaid_native.h"

#include "merman.h" // third_party/merman/merman.h（ABI 3，勿手改）

#include <QAtomicInt>
#include <QCoreApplication>
#include <QDate>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLibrary>
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QVector>

#include <cmath>

namespace mermaid {
namespace native {
namespace {

struct NativeState
{
    QLibrary lib;
    MermanNativeApi api = {};
    MermanNativeEngineToken engine = 0;
    bool tried = false;
    bool ready = false;
    QString error;
    // 预载字体字节（engine_new_with_fonts 只借用 slices，返回前会拷贝，
    // 但 QByteArray 本体必须活到调用结束之后，所以挂在状态里）
    QVector<QByteArray> fontBytes;
};

NativeState &st()
{
    static NativeState s;
    return s;
}

QMutex &mtx()
{
    static QMutex m;
    return m;
}

MermanNativeSlice asSlice(const QByteArray &data)
{
    MermanNativeSlice s;
    s.struct_size = MERMAN_NATIVE_STRUCT_SIZE(MermanNativeSlice);
    s.data = reinterpret_cast<const uint8_t *>(data.constData());
    s.len = size_t(data.size());
    return s;
}

MermanNativeSlice emptySlice()
{
    MermanNativeSlice s;
    s.struct_size = MERMAN_NATIVE_STRUCT_SIZE(MermanNativeSlice);
    s.data = nullptr;
    s.len = 0;
    return s;
}

// 错误详情优先取 metadata_or_error_json（里面是结构化原因）
QString resultError(const MermanNativeResult &r, int status)
{
    QString detail;
    if (r.metadata_or_error_json.data && r.metadata_or_error_json.len)
        detail = QString::fromUtf8(
                reinterpret_cast<const char *>(r.metadata_or_error_json.data),
                int(r.metadata_or_error_json.len));
    return detail.isEmpty() ? QStringLiteral("merman 状态码 %1").arg(status) : detail;
}

QStringList dllCandidates()
{
    QStringList out;
    const QString env = qEnvironmentVariable("IMGLOOKING_MERMAN_DLL");
    if (!env.isEmpty())
        out << env;
    const QString appDir = QCoreApplication::applicationDirPath();
    out << appDir + QStringLiteral("/merman.dll")
        << appDir + QStringLiteral("/merman_ffi.dll")
        << appDir + QStringLiteral("/rts/merman.dll")
        << appDir + QStringLiteral("/rts/merman_ffi.dll")
        << appDir + QStringLiteral("/../third_party/merman/merman_ffi.dll");
    return out;
}

// 深色主题标记：跨线程读写用原子量（渲染跑在 ImageLoader 工作线程）
QAtomicInt &darkThemeFlag()
{
    static QAtomicInt f;
    return f;
}

// 渲染前置指令：把 gantt 画布加宽与深色主题合并成**一条** init 指令。
// 返回值：空 = 不需要注入；非空 = 要拼在源码最前面的指令文本。
// merman 不认 options_json 里的图型配置，只能以 init 指令的形式给。
QByteArray renderPrefix(const QByteArray &source)
{
    QStringList parts;
    const QString text = QString::fromUtf8(source);

    // 1) 深色主题：mermaid 默认主题是为白底设计的（正文 #333、连线 #28253D），
    //    在本程序深色棋盘格上几乎看不见。用户源码里自己写了 theme 的不干预。
    if (darkThemeFlag().loadAcquire() && !text.contains(QStringLiteral("theme"),
                                                          Qt::CaseInsensitive))
        parts << QStringLiteral("\"theme\": \"dark\"");

    // 2) gantt 画布宽度：merman 的自动刻度算法与 mermaid.live 一致（每 2 天一个刻度），
    //    但画布默认固定 800px——19 个刻度间距只有 ~34px，装不下 ~55px 的"2026-01-01"，
    //    日期必然重叠；mermaid.live 是按编辑器宽度（~1100px）出图的，所以那边显示正常。
    //    这里按任务跨度估算一个合适的宽度（37 天 ≈ 2100px），用户写了 useWidth 则尊重。
    static const QRegularExpression ganttRe(
            QStringLiteral("^\\s*gantt\\b"), QRegularExpression::MultilineOption);
    static const QRegularExpression dateRe(QStringLiteral("\\d{4}-\\d{2}-\\d{2}"));
    if (ganttRe.match(text).hasMatch()
        && !text.contains(QStringLiteral("useWidth"), Qt::CaseInsensitive)) {
        // 源码里出现的 ISO 日期取 min/max；但甘特图经常只有首个任务带显式日期
        // （其余全是 after 引用），所以再把任务行里的时长 token（7d / 2w / 12h）
        // 累加起来作为跨度估计，两者取大者
        QDate min, max;
        auto it = dateRe.globalMatch(text);
        while (it.hasNext()) {
            const QDate d = QDate::fromString(it.next().captured(0),
                                              QStringLiteral("yyyy-MM-dd"));
            if (!d.isValid())
                continue;
            if (!min.isValid() || d < min)
                min = d;
            if (!max.isValid() || d > max)
                max = d;
        }
        static const QRegularExpression durRe(
                QStringLiteral("\\b(\\d+(?:\\.\\d+)?)(d|w|h)\\b"));
        double totalDays = 0;
        auto itd = durRe.globalMatch(text);
        while (itd.hasNext()) {
            const auto m = itd.next();
            double v = m.captured(1).toDouble();
            const QString u = m.captured(2);
            if (u == QLatin1String("w"))
                v *= 7;
            else if (u == QLatin1String("h"))
                v /= 24;
            totalDays += v;
        }
        int days = int(std::ceil(totalDays));
        if (min.isValid() && max.isValid())
            days = qMax(days, int(min.daysTo(max)) + 1);
        if (days <= 0)
            days = 30; // 完全没解析出跨度时的保守默认（约一个月）
        // 每天约 52px（保证 2 天一个刻度时相邻文字不挤），上下限兜底
        const int width = qBound(800, days * 52 + 240, 2400);
        parts << QStringLiteral("\"gantt\": {\"useWidth\": %1}").arg(width);
    }

    if (parts.isEmpty())
        return QByteArray();
    // parts 每项都是括号平衡的片段（"theme": "dark" / "gantt": {...}），
    // 模板只需两个收尾 } ：一个关 init 对象、一个关 %%{ }%% 指令本身
    return QStringLiteral("%%{init: {%1}}%%\n").arg(parts.join(QStringLiteral(", ")))
            .toUtf8();
}

bool initLocked()
{
    NativeState &s = st();
    if (s.tried)
        return s.ready;
    s.tried = true;

    QString path;
    for (const QString &c : dllCandidates()) {
        if (QFileInfo::exists(c)) {
            path = c;
            break;
        }
    }
    if (path.isEmpty()) {
        s.error = QStringLiteral("未找到 merman.dll");
        return false;
    }

    s.lib.setFileName(path);
    if (!s.lib.load()) {
        s.error = QStringLiteral("加载 %1 失败：%2").arg(path, s.lib.errorString());
        return false;
    }

    const auto getApi = reinterpret_cast<MermanNativeStatus (*)(
            const MermanNativeApiRequest *, MermanNativeApi *)>(
            s.lib.resolve("merman_get_native_api"));
    if (!getApi) {
        s.error = QStringLiteral("%1 中找不到 merman_get_native_api").arg(path);
        s.lib.unload();
        return false;
    }

    static const QByteArray digest(MERMAN_NATIVE_ABI_MINIMUM_PREFIX_LAYOUT_DIGEST);
    MermanNativeApiRequest disc = {};
    disc.struct_size = MERMAN_NATIVE_STRUCT_SIZE(MermanNativeApiRequest);
    disc.expected_abi_version = MERMAN_NATIVE_ABI_VERSION;
    disc.expected_minimum_prefix_layout_digest = asSlice(digest);
    s.api.struct_size = MERMAN_NATIVE_STRUCT_SIZE(MermanNativeApi);

    const int code = getApi(&disc, &s.api);
    if (code != MERMAN_NATIVE_STATUS_OK) {
        s.error = QStringLiteral("ABI 校验失败（状态码 %1），DLL 与头文件版本不匹配").arg(code);
        s.lib.unload();
        return false;
    }

    // 预载常用字体：微软雅黑（中西文）+ 粗体 + Arial + Consolas（等宽代码）。
    // 不预载的话，每次 PNG 渲染都要做一次环境字体发现（实测 CJK 图 ~1.4 秒），
    // 预载后建引擎时一次性安装字体上下文，单次渲染降到 ~100ms。
    const QString fontDir = QStringLiteral("C:/Windows/Fonts");
    for (const char *name : { "msyh.ttc", "msyhbd.ttc", "arial.ttf", "arialbd.ttf",
                              "consola.ttf" }) {
        QFile f(fontDir + QLatin1Char('/') + QLatin1String(name));
        if (f.open(QIODevice::ReadOnly))
            s.fontBytes.append(f.readAll());
    }

    MermanNativeResult res = MERMAN_NATIVE_RESULT_INIT;
    int newCode = -1;
    if (!s.fontBytes.isEmpty() && s.api.engine_new_with_fonts) {
        // 显式字体：测量与绘制共用这一套，不再做环境字体发现
        QVector<MermanNativeSlice> fontSlices;
        fontSlices.reserve(s.fontBytes.size());
        for (const QByteArray &b : s.fontBytes)
            fontSlices.append(asSlice(b));

        MermanNativeFontEngineConfig fcfg = {};
        fcfg.struct_size = MERMAN_NATIVE_STRUCT_SIZE(MermanNativeFontEngineConfig);
        fcfg.options_json = emptySlice();
        fcfg.fonts = fontSlices.data();
        fcfg.font_count = size_t(fontSlices.size());
        fcfg.use_bundled_fonts = 0;
        newCode = s.api.engine_new_with_fonts(&fcfg, &s.engine, &res);
        if (newCode != MERMAN_NATIVE_STATUS_OK) {
            // 字体预载失败不致命：回退到环境字体发现
            s.engine = 0;
            if (s.api.result_free)
                s.api.result_free(&res);
            res = MERMAN_NATIVE_RESULT_INIT;
        }
    }
    if (s.engine == 0) {
        MermanNativeEngineConfig cfg = {};
        cfg.struct_size = MERMAN_NATIVE_STRUCT_SIZE(MermanNativeEngineConfig);
        cfg.options_json = emptySlice();
        cfg.text_measure = nullptr;
        cfg.text_measure_user_data = nullptr;
        newCode = s.api.engine_new ? s.api.engine_new(&cfg, &s.engine, &res) : -1;
    }
    if (newCode != MERMAN_NATIVE_STATUS_OK || s.engine == 0) {
        s.error = QStringLiteral("创建渲染引擎失败：%1").arg(resultError(res, newCode));
        if (s.api.result_free)
            s.api.result_free(&res);
        s.lib.unload();
        return false;
    }
    if (s.api.result_free)
        s.api.result_free(&res);

    s.ready = true;
    return true;
}

bool renderLocked(MermanNativeOperationCode op, const QByteArray &source,
                  const QByteArray &options, QByteArray *out, QString *error)
{
    NativeState &s = st();
    if (!s.ready) {
        if (error)
            *error = s.error;
        return false;
    }

    MermanNativeOperationRequest req = {};
    req.struct_size = MERMAN_NATIVE_STRUCT_SIZE(MermanNativeOperationRequest);
    req.operation = op;
    req.source = asSlice(source);
    req.uri = emptySlice();
    req.options_json = options.isEmpty() ? emptySlice() : asSlice(options);

    MermanNativeResult res = MERMAN_NATIVE_RESULT_INIT;
    const int code = s.api.execute_collect(s.engine, &req, &res);
    if (code != MERMAN_NATIVE_STATUS_OK) {
        if (error)
            *error = resultError(res, code);
        if (s.api.result_free)
            s.api.result_free(&res);
        return false;
    }

    if (res.data.data && res.data.len)
        *out = QByteArray(reinterpret_cast<const char *>(res.data.data), int(res.data.len));
    else
        out->clear();

    if (s.api.result_free)
        s.api.result_free(&res);
    return true;
}

} // namespace

void setDarkTheme(bool dark)
{
    darkThemeFlag().storeRelease(dark ? 1 : 0);
}

bool available()
{
    QMutexLocker lock(&mtx());
    return initLocked();
}

QString loadError()
{
    QMutexLocker lock(&mtx());
    initLocked();
    return st().error;
}

bool renderPng(const QByteArray &source, int scale, QByteArray *png, QString *error)
{
    QMutexLocker lock(&mtx());
    if (!initLocked()) {
        if (error)
            *error = st().error;
        return false;
    }
    const QByteArray opts = QStringLiteral("{\"raster\":{\"scale\":%1}}")
                                    .arg(qMax(1, scale))
                                    .toUtf8();
    const QByteArray prefix = renderPrefix(source);
    return renderLocked(MERMAN_NATIVE_OPERATION_PNG, prefix + source, opts, png, error);
}

bool renderSvg(const QByteArray &source, QByteArray *svg, QString *error)
{
    QMutexLocker lock(&mtx());
    if (!initLocked()) {
        if (error)
            *error = st().error;
        return false;
    }
    const QByteArray prefix = renderPrefix(source);
    return renderLocked(MERMAN_NATIVE_OPERATION_SVG, prefix + source,
                        QByteArrayLiteral("{\"svg\":{}}"), svg, error);
}

void shutdown()
{
    QMutexLocker lock(&mtx());
    NativeState &s = st();
    if (s.ready && s.api.engine_try_close && s.engine)
        s.api.engine_try_close(s.engine);
    s.engine = 0;
    s.ready = false;
    s.tried = false;
    if (s.lib.isLoaded())
        s.lib.unload();
}

} // namespace native
} // namespace mermaid
