#include "core/urlshare/remoteloader.h"

#include "core/urlshare/util.h"
#include "core/version.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

namespace
{
const qint64 kMaxLoadBytes = 100LL * 1024 * 1024; // 单张 URL 加载上限 100 MB
}

RemoteLoader::RemoteLoader(QObject *parent) : QObject(parent)
{
    m_nam = new QNetworkAccessManager(this);
}

RemoteLoader::~RemoteLoader()
{
    if (m_reply)
    {
        m_cancelled = true;
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
    }
}

void RemoteLoader::start(const QString &url)
{
    m_url = url;
    QNetworkRequest req{QUrl(url)};
    // 明确声明可接受图片：本机分享服务据此对同一地址返回原图字节而非 HTML 页
    req.setRawHeader("Accept", "image/avif,image/webp,image/apng,image/svg+xml,image/*,*/*;q=0.5");
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("ImgLooking/%1").arg(QStringLiteral(IMGLOOKING_VERSION)));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    req.setTransferTimeout(30000);
#endif
    m_reply = m_nam->get(req);
    connect(m_reply, &QNetworkReply::downloadProgress, this,
            [this](qint64 got, qint64 total)
            {
                if (m_done)
                    return;
                if (got > kMaxLoadBytes)
                {
                    m_oversize = true;
                    m_reply->abort();
                    return;
                }
                emit progress(got, total);
            });
    connect(m_reply, &QNetworkReply::finished, this, &RemoteLoader::onFinished);
}

void RemoteLoader::cancel()
{
    if (m_done)
        return;
    m_cancelled = true;
    if (m_reply)
        m_reply->abort();
    else
        onFinished();
}

void RemoteLoader::onFinished()
{
    if (m_done)
        return;
    m_done = true;
    QNetworkReply *reply = m_reply;
    m_reply = nullptr;

    auto fail = [this, reply](const QString &msg, const QString &cat, int status)
    {
        emit failed(msg, cat, status);
        if (reply)
            reply->deleteLater();
    };

    if (!reply)
    {
        fail(QStringLiteral("加载失败，请重试"), QStringLiteral("network"), 0);
        return;
    }

    if (m_cancelled)
    {
        fail(QStringLiteral("已取消加载"), QStringLiteral("cancel"), 0);
        return;
    }
    if (m_oversize)
    {
        fail(QStringLiteral("图片超过 100 MB，无法加载"), QStringLiteral("toolarge"), 0);
        return;
    }

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QNetworkReply::NetworkError err = reply->error();

    if (status >= 400)
    {
        if (status == 401 || status == 403)
        {
            fail(QStringLiteral("该地址需要登录，或禁止其他软件直接引用"), QStringLiteral("http"),
                 status);
        }
        else if (status == 404 || status == 410)
        {
            fail(QStringLiteral("图片不存在或已被删除（HTTP %1）").arg(status),
                 QStringLiteral("http"), status);
        }
        else if (status >= 500)
        {
            fail(QStringLiteral("对方服务器暂时出错（HTTP %1）").arg(status),
                 QStringLiteral("http"), status);
        }
        else
        {
            fail(QStringLiteral("请求失败（HTTP %1）").arg(status), QStringLiteral("http"), status);
        }
        return;
    }

    if (err != QNetworkReply::NoError)
    {
        const QString host = QUrl(m_url).host();
        switch (err)
        {
        case QNetworkReply::HostNotFoundError:
            fail(QStringLiteral("找不到服务器 %1，请检查域名是否拼写正确").arg(host),
                 QStringLiteral("dns"), 0);
            break;
        case QNetworkReply::TimeoutError:
            fail(QStringLiteral("连接超时，请检查网络，或确认该地址可访问"),
                 QStringLiteral("timeout"), 0);
            break;
        case QNetworkReply::SslHandshakeFailedError:
            fail(QStringLiteral("该地址的 HTTPS 证书不受信任，已停止加载"), QStringLiteral("tls"),
                 0);
            break;
        case QNetworkReply::TooManyRedirectsError:
        case QNetworkReply::InsecureRedirectError:
            fail(QStringLiteral("该链接跳转次数过多，无法加载"), QStringLiteral("http"), 0);
            break;
        case QNetworkReply::RemoteHostClosedError:
        case QNetworkReply::ConnectionRefusedError:
        case QNetworkReply::TemporaryNetworkFailureError:
        case QNetworkReply::NetworkSessionFailedError:
        case QNetworkReply::ProxyConnectionRefusedError:
        case QNetworkReply::ProxyConnectionClosedError:
        case QNetworkReply::ProxyNotFoundError:
        case QNetworkReply::ProxyTimeoutError:
            fail(QStringLiteral("网络已断开，加载已停止"), QStringLiteral("network"), 0);
            break;
        default:
            fail(QStringLiteral("加载失败：%1").arg(reply->errorString()),
                 QStringLiteral("network"), 0);
            break;
        }
        return;
    }

    const QByteArray data = reply->readAll();
    if (data.size() > kMaxLoadBytes)
    {
        fail(QStringLiteral("图片超过 100 MB，无法加载"), QStringLiteral("toolarge"), 0);
        return;
    }
    const QString ct = reply->header(QNetworkRequest::ContentTypeHeader).toString();
    const QString mime = urlshare::sniffMime(data, ct);
    if (mime.isEmpty())
    {
        fail(QStringLiteral("该链接返回的不是图片（可能是一个网页）"), QStringLiteral("notimage"),
             0);
        return;
    }
    const QString finalUrl = reply->url().toString();
    const QString cd = QString::fromLatin1(reply->rawHeader("Content-Disposition"));
    const QString name = urlshare::fileNameFromResponse(finalUrl.isEmpty() ? m_url : finalUrl, cd);
    const QString outMime = mime;
    emit finished(data, outMime, finalUrl, name);
    reply->deleteLater();
}
