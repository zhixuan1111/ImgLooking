#include "core/ai.h"

#include <QBuffer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QSettings>
#include <QSharedPointer>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QSslError>
#include <QUrl>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <wincrypt.h>
#endif

namespace ai
{

// ---------------------------------------------------------------------------
// Key 加密：Windows DPAPI（用户级），跨用户/拷贝配置无效；其它平台退回明文
// ---------------------------------------------------------------------------

#ifdef Q_OS_WIN
static QByteArray dpapiProtect(const QByteArray &plain)
{
    DATA_BLOB in, out;
    in.pbData = reinterpret_cast<BYTE *>(const_cast<char *>(plain.constData()));
    in.cbData = DWORD(plain.size());
    if (!CryptProtectData(&in, L"ImgLooking ai key", nullptr, nullptr, nullptr, 0, &out))
        return QByteArray();
    QByteArray enc(reinterpret_cast<const char *>(out.pbData), int(out.cbData));
    LocalFree(out.pbData);
    return enc;
}

static QByteArray dpapiUnprotect(const QByteArray &enc)
{
    DATA_BLOB in, out;
    in.pbData = reinterpret_cast<BYTE *>(const_cast<char *>(enc.constData()));
    in.cbData = DWORD(enc.size());
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, 0, &out))
        return QByteArray();
    QByteArray plain(reinterpret_cast<const char *>(out.pbData), int(out.cbData));
    LocalFree(out.pbData);
    return plain;
}
#endif

// ---------------------------------------------------------------------------
// TLS 后端自检
// ---------------------------------------------------------------------------

bool tlsAvailable()
{
    return QSslSocket::supportsSsl();
}

QString tlsVersion()
{
    return tlsAvailable() ? QSslSocket::sslLibraryVersionString() : QString();
}

QString tlsProblem()
{
    if (tlsAvailable())
        return QString();
    return QStringLiteral("本机缺少 OpenSSL 运行库，无法建立 HTTPS 连接。\n"
                          "请确认程序目录下有 libssl-1_1-x64.dll 与 libcrypto-1_1-x64.dll"
                          "（Qt 5.15 需要 OpenSSL 1.1.x，二者必须成对且位数一致），"
                          "放好后重启程序。");
}

Config loadConfig()
{
    QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
    Config c;
    c.url = st.value(QStringLiteral("ai/url")).toString().trimmed();
    c.model = st.value(QStringLiteral("ai/model")).toString().trimmed();
    c.trustAnyCert = st.value(QStringLiteral("ai/trustAnyCert"), false).toBool();
    c.systemProxy = st.value(QStringLiteral("ai/systemProxy"), true).toBool();
    const QString stored = st.value(QStringLiteral("ai/keyEnc")).toString();
    if (stored.startsWith(QLatin1String("enc1:")))
    {
#ifdef Q_OS_WIN
        const QByteArray blob = QByteArray::fromBase64(stored.mid(5).toLatin1());
        c.key = QString::fromUtf8(dpapiUnprotect(blob));
#endif
    }
    else if (stored.startsWith(QLatin1String("plain:")))
    {
        c.key = stored.mid(6); // 非 Windows 平台的明文兜底
    }
    return c;
}

void saveConfig(const Config &c)
{
    QSettings st(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
    st.setValue(QStringLiteral("ai/url"), c.url.trimmed());
    st.setValue(QStringLiteral("ai/model"), c.model.trimmed());
    st.setValue(QStringLiteral("ai/trustAnyCert"), c.trustAnyCert);
    st.setValue(QStringLiteral("ai/systemProxy"), c.systemProxy);
    QString stored;
#ifdef Q_OS_WIN
    const QByteArray enc = dpapiProtect(c.key.toUtf8());
    if (!enc.isEmpty())
        stored = QStringLiteral("enc1:%1").arg(QString::fromLatin1(enc.toBase64()));
#endif
    if (stored.isEmpty())
        stored = QStringLiteral("plain:%1").arg(c.key);
    st.setValue(QStringLiteral("ai/keyEnc"), stored);
}

// ---------------------------------------------------------------------------
// 提示词
// ---------------------------------------------------------------------------

QString ocrSystemPrompt()
{
    return QStringLiteral("你是专业的图片文字识别（OCR）助手。请识别图片中的全部文字。规则：\n"
                          "1. 按原图阅读顺序（从上到下、从左到右）输出；\n"
                          "2. 保留原有的段落、表格结构与换行；\n"
                          "3. 严格忠实于原文，不添加、不猜测、不遗漏；\n"
                          "4. 数字、标点、大小写、全半角与原图保持一致；\n"
                          "5. 只输出识别出的文字内容，不要输出任何说明或评论。");
}

QString ocrUserPrompt()
{
    return QStringLiteral("请识别这张图片中的全部文字。");
}

QString ocrRetryUserPrompt(const QString &previousResult, const QString &correction)
{
    const QString note = correction.isEmpty()
                             ? QStringLiteral("整体重新识别一遍，特别注意容易看错的地方")
                             : correction;
    return QStringLiteral("这是你上次对同一张图片的识别结果：\n"
                          "<<<\n%1\n>>>\n"
                          "用户指出上次识别的不足：%2\n"
                          "请重新仔细识别这张图片，重点核对用户指出的位置与内容，"
                          "修正错误后输出完整的识别结果（不要只输出改动处）。"
                          "仍然遵守系统提示的全部规则。")
        .arg(previousResult, note);
}

QString translateSystemPrompt(const QString &targetLang)
{
    return QStringLiteral("你是专业翻译。将用户提供的文字翻译成%1。要求：\n"
                          "1. 保留原文的段落、表格与排版结构；\n"
                          "2. 代码、URL、文件名等专有内容保持原样不译；\n"
                          "3. 译文自然流畅、符合%1的表达习惯；\n"
                          "4. 只输出译文，不要输出任何解释。")
        .arg(targetLang);
}

QString translateUserPrompt(const QString &text)
{
    return text;
}

QImage imageForUpload(const QImage &src)
{
    constexpr int kMaxSide = 2048;
    if (src.width() <= kMaxSide && src.height() <= kMaxSide)
        return src;
    const QSize fit = src.size().scaled(kMaxSide, kMaxSide, Qt::KeepAspectRatio);
    return src.scaled(fit, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

// ---------------------------------------------------------------------------
// 客户端
// ---------------------------------------------------------------------------

Client::Client(QObject *parent) : QObject(parent)
{
}

Client &Client::instance()
{
    static Client s_client;
    return s_client;
}

// 请求失败时给出可执行的下一步，而不是把 "TLS initialization failed" 原样丢给用户
static QString networkHint(QNetworkReply *reply, const Config &cfg, const QStringList &sslNotes)
{
    const bool https =
        reply->url().scheme().compare(QLatin1String("https"), Qt::CaseInsensitive) == 0;
    if (https && !tlsAvailable())
        return tlsProblem();

    switch (reply->error())
    {
    case QNetworkReply::SslHandshakeFailedError:
    {
        QString h = QStringLiteral("TLS 握手失败：服务器证书没有通过校验。");
        if (!sslNotes.isEmpty())
            h += QStringLiteral("（%1）").arg(sslNotes.first());
        if (cfg.trustAnyCert)
        {
            h += QStringLiteral("\n已开启「信任自签名证书」仍失败，说明不是证书问题，"
                                "请检查网关要求的 TLS 版本 / 加密套件是否被 Qt 5.15 支持。");
        }
        else
        {
            h += QStringLiteral("\n若接口是自签证书或公司内网网关，可到 设置 → 大模型 "
                                "打开「信任自签名证书」后重试；"
                                "也可以把公司根证书装进系统「受信任的根证书颁发机构」。");
        }
        return h;
    }
    case QNetworkReply::HostNotFoundError:
        return QStringLiteral("域名解析失败：检查接口地址拼写、DNS，以及是否需要走代理。");
    case QNetworkReply::ConnectionRefusedError:
        return QStringLiteral("目标拒绝连接：地址 / 端口不对，或服务没启动"
                              "（本地 Ollama 需先运行 ollama serve）。");
    case QNetworkReply::ProxyConnectionRefusedError:
    case QNetworkReply::ProxyNotFoundError:
    case QNetworkReply::ProxyTimeoutError:
        return QStringLiteral("代理不可用：系统代理已开启但连不上，"
                              "确认 Clash / V2Ray 正在运行，或到 设置 → 大模型 "
                              "关闭「遵循系统代理」。");
    case QNetworkReply::TimeoutError:
    case QNetworkReply::OperationCanceledError:
        return cfg.systemProxy
                   ? QStringLiteral("请求超时：目标不可达。若需要经代理访问，确认代理端口可用；"
                                    "若代理正常仍超时，多半是接口本身不可达。")
                   : QStringLiteral("请求超时：若需要通过 Clash / V2Ray 访问，"
                                    "请到 设置 → 大模型 打开「遵循系统代理」。");
    default:
        break;
    }
    return QString();
}

void Client::chat(const Config &cfg, const QString &system, const QString &userText,
                  const QImage &image, QObject *context, Callback cb)
{
    QNetworkAccessManager *nam = instance().findChild<QNetworkAccessManager *>();
    if (!nam)
    {
        nam = new QNetworkAccessManager(&instance());
    }
    QNetworkRequest req;
    QString endpoint = cfg.url;
    while (endpoint.endsWith(QLatin1Char('/')))
        endpoint.chop(1);
    if (!endpoint.endsWith(QLatin1String("/chat/completions")))
        endpoint += QStringLiteral("/chat/completions");
    req.setUrl(QUrl(endpoint));

    const bool https = req.url().scheme().compare(QLatin1String("https"), Qt::CaseInsensitive) == 0;
    // 缺 OpenSSL 时不必发请求：结果必然是 "TLS initialization failed"
    if (https && !tlsAvailable())
    {
        cb(false, tlsProblem());
        return;
    }
    // Qt 默认不读 Windows 代理设置；Clash / V2Ray 开着时直连会表现为超时
    QNetworkProxyFactory::setUseSystemConfiguration(cfg.systemProxy);
    // 企业网关 / 自签证书：从握手起就不校验
    if (https && cfg.trustAnyCert)
    {
        QSslConfiguration ssl = req.sslConfiguration();
        ssl.setPeerVerifyMode(QSslSocket::VerifyNone);
        req.setSslConfiguration(ssl);
    }

    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Authorization", "Bearer " + cfg.key.toUtf8());
    req.setTransferTimeout(60000); // 视觉模型响应较慢，给足 60s

    // OpenAI 兼容 content：纯文本用字符串；带图用分段数组（text + image_url）
    QJsonObject userMsg;
    userMsg.insert(QStringLiteral("role"), QStringLiteral("user"));
    if (image.isNull())
    {
        userMsg.insert(QStringLiteral("content"), userText);
    }
    else
    {
        QJsonObject imgPart;
        imgPart.insert(QStringLiteral("type"), QStringLiteral("image_url"));
        const QImage up = imageForUpload(image);
        QByteArray png;
        QBuffer buf(&png);
        buf.open(QIODevice::WriteOnly);
        up.save(&buf, "PNG");
        QJsonObject imageUrl;
        imageUrl.insert(
            QStringLiteral("url"),
            QStringLiteral("data:image/png;base64,%1").arg(QString::fromLatin1(png.toBase64())));
        imgPart.insert(QStringLiteral("image_url"), imageUrl);

        QJsonArray parts;
        QJsonObject textPart;
        textPart.insert(QStringLiteral("type"), QStringLiteral("text"));
        textPart.insert(QStringLiteral("text"), userText);
        parts.append(textPart);
        parts.append(imgPart);
        userMsg.insert(QStringLiteral("content"), parts);
    }

    QJsonArray messages;
    QJsonObject sysMsg;
    sysMsg.insert(QStringLiteral("role"), QStringLiteral("system"));
    sysMsg.insert(QStringLiteral("content"), system);
    messages.append(sysMsg);
    messages.append(userMsg);

    QJsonObject body;
    body.insert(QStringLiteral("model"), cfg.model);
    body.insert(QStringLiteral("messages"), messages);
    body.insert(QStringLiteral("stream"), false);
    body.insert(QStringLiteral("temperature"), 0.1); // 识别 / 翻译要稳定，不要发散

    QNetworkReply *reply = nam->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    const QPointer<QObject> ctx(context); // 调用方窗口可能先于响应关闭
    QPointer<Client> self(this);
    m_inflight.append({ctx, reply});
    // 证书相关错误只通过信号给出，先收集起来，失败时附在提示里
    auto sslNotes = QSharedPointer<QStringList>::create();
    QObject::connect(reply, &QNetworkReply::sslErrors, reply,
                     [sslNotes](const QList<QSslError> &errs)
                     {
                         for (const QSslError &e : errs)
                             sslNotes->append(e.errorString());
                     });
    QObject::connect(
        reply, &QNetworkReply::finished, reply,
        [self, reply, ctx, cb, cfg, sslNotes]()
        {
            if (self)
                for (int i = self->m_inflight.size() - 1; i >= 0; --i)
                {
                    if (self->m_inflight.at(i).reply == reply)
                        self->m_inflight.remove(i);
                }
            reply->deleteLater();
            if (ctx.isNull())
                return;
            const QByteArray raw = reply->readAll();
            if (reply->error() != QNetworkReply::NoError)
            {
                // 服务端一般会给出 JSON 错误体，提取 error.message 给用户看
                QString msg = reply->errorString();
                const QJsonDocument doc = QJsonDocument::fromJson(raw);
                if (doc.isObject())
                {
                    const QJsonObject err = doc.object().value(QStringLiteral("error")).toObject();
                    if (!err.value(QStringLiteral("message")).toString().isEmpty())
                        msg = err.value(QStringLiteral("message")).toString();
                }
                QString text =
                    QStringLiteral("请求失败（HTTP %1）：%2")
                        .arg(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt())
                        .arg(msg);
                const QString hint = networkHint(reply, cfg, *sslNotes);
                if (!hint.isEmpty())
                    text += QStringLiteral("\n\n") + hint;
                cb(false, text);
                return;
            }
            const QJsonDocument doc = QJsonDocument::fromJson(raw);
            const QJsonObject root = doc.object();
            const QJsonArray choices = root.value(QStringLiteral("choices")).toArray();
            if (choices.isEmpty())
            {
                cb(false,
                   QStringLiteral(
                       "响应里没有 choices 字段，请确认 url 指向 chat/completions 兼容端点"));
                return;
            }
            const QJsonValue contentVal = choices.first()
                                              .toObject()
                                              .value(QStringLiteral("message"))
                                              .toObject()
                                              .value(QStringLiteral("content"));
            QString text;
            if (contentVal.isString())
            {
                text = contentVal.toString();
            }
            else if (contentVal.isArray())
            {
                // 有些网关把 content 拆成多个分段
                for (const QJsonValue &p : contentVal.toArray())
                {
                    const QJsonObject po = p.toObject();
                    if (po.value(QStringLiteral("type")).toString() == QLatin1String("text"))
                        text += po.value(QStringLiteral("text")).toString();
                }
            }
            if (text.trimmed().isEmpty())
            {
                cb(false, QStringLiteral("模型返回了空内容"));
                return;
            }
            cb(true, text.trimmed());
        });
}

void Client::cancel(QObject *context)
{
    if (!context)
        return;
    // abort() 可能同步触发 finished 并改动 m_inflight，先拷一份再遍历
    const QVector<Inflight> entries = m_inflight;
    for (const Inflight &e : entries)
    {
        if (e.ctx == context && e.reply)
            e.reply->abort();
    }
}

void Client::ocr(const QImage &image, const QString &previousResult, const QString &correction,
                 QObject *context, Callback cb)
{
    const Config cfg = loadConfig();
    if (!cfg.configured())
    {
        cb(false, QStringLiteral("尚未配置大模型（工具 → 设置 → 大模型）"));
        return;
    }
    QString user;
    if (!previousResult.isEmpty())
    {
        user = ocrRetryUserPrompt(previousResult, correction);
    }
    else if (!correction.isEmpty())
    {
        // 没有上次结果但带了重点提示：并入首次识别的提示词
        user = QStringLiteral("%1\n特别注意：%2").arg(ocrUserPrompt(), correction);
    }
    else
    {
        user = ocrUserPrompt();
    }
    chat(cfg, ocrSystemPrompt(), user, image, context, cb);
}

void Client::translate(const QString &text, const QString &targetLang, QObject *context,
                       Callback cb)
{
    const Config cfg = loadConfig();
    if (!cfg.configured())
    {
        cb(false, QStringLiteral("尚未配置大模型（工具 → 设置 → 大模型）"));
        return;
    }
    chat(cfg, translateSystemPrompt(targetLang), translateUserPrompt(text), QImage(), context, cb);
}

void Client::testConnection(const Config &cfg, QObject *context, Callback cb)
{
    // 2x2 红点测试图：能看懂图 = 多模态可用；纯文本模型会在这一步报错
    QImage img(2, 2, QImage::Format_RGB32);
    img.fill(QColor(226, 68, 92));
    chat(cfg, QStringLiteral("你是连通性测试助手。"),
         QStringLiteral("图里是什么颜色？只回答颜色名称。"), img, context,
         [cb](bool ok, const QString &text)
         {
             if (ok)
                 cb(true, QStringLiteral("连接正常，模型支持图片输入（可识图）"));
             else
                 cb(false, text);
         });
}

} // namespace ai
