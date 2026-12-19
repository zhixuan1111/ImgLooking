#pragma once

#include <QHash>
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVector>

#include <functional>

class QNetworkReply;

// ---------------------------------------------------------------------------
// AI 识图 / 翻译（OpenAI 兼容 chat/completions 协议）
//
// - Config：url + 模型 ID + API Key；Key 用 Windows DPAPI 加密后落盘
//   （CryptProtectData，绑定当前用户；导出配置文件也拿不到明文）
// - Client：QNetworkAccessManager 异步请求，不阻塞界面；回调在主线程
// - 识别支持「带上次结果重试」：把上一次的识别结果和用户指出的不足
//   一并发回去，让模型重点核对出错位置后重新输出完整结果
// ---------------------------------------------------------------------------
namespace ai {

struct Config
{
    QString url;   // 形如 https://api.openai.com/v1（自动补 /chat/completions）
    QString model; // 模型 ID
    QString key;   // 明文 Key（仅内存中持有；落盘前先加密）

    // 企业网关 / 自签证书：跳过证书链校验（默认关，仅在明确知道风险时开）
    bool trustAnyCert = false;
    // 走系统代理（Clash / V2Ray 等）：Qt 默认不读 Windows 代理设置，
    // 开着代理直连会表现为「连不上 / 超时」
    bool systemProxy = true;

    bool configured() const { return !url.isEmpty() && !model.isEmpty() && !key.isEmpty(); }
};

// TLS 后端自检。Qt 的 HTTPS 依赖运行目录里的 OpenSSL 1.1 运行库
// （libssl-1_1-x64.dll / libcrypto-1_1-x64.dll），缺了就只会得到一句
// "TLS initialization failed"，用户无从下手。
// tlsAvailable() = false 时 tlsProblem() 返回可直接展示的原因与处理办法。
bool tlsAvailable();
QString tlsProblem();
// 正常时返回形如「OpenSSL 1.1.1q」；异常时返回空
QString tlsVersion();

Config loadConfig();
void saveConfig(const Config &c);

// 回调：ok=false 时 text 为给用户看的错误说明；回调在主线程触发
using Callback = std::function<void(bool ok, const QString &text)>;

class Client : public QObject
{
    Q_OBJECT

public:
    static Client &instance();

    // context：调用方窗口（可选）。请求回来时若 context 已销毁则丢弃结果，
    // 避免悬垂 this；回调在主线程触发
    // 识别：previousResult 非空 = 基于上次结果重试，correction 为用户指出的不足
    void ocr(const QImage &image, const QString &previousResult,
             const QString &correction, QObject *context, Callback cb);
    // 翻译文本
    void translate(const QString &text, const QString &targetLang,
                   QObject *context, Callback cb);
    // 连接与多模态检测：发一张 2x2 测试图，能正常返回即视为可用
    void testConnection(const Config &cfg, QObject *context, Callback cb);
    // 取消某个调用方（context）名下所有在途请求。回调仍会触发
    // （ok=false，text 为取消说明），调用方自行按请求代号丢弃即可
    void cancel(QObject *context);

private:
    explicit Client(QObject *parent = nullptr);
    // 发起一次 chat/completions：image 为空时 content 用纯文本
    void chat(const Config &cfg, const QString &system, const QString &userText,
              const QImage &image, QObject *context, Callback cb);

    // 在途请求：调用方 + reply。取消与清理都靠这张小表（数量个位数，线性扫足够）
    struct Inflight
    {
        QPointer<QObject> ctx;
        QPointer<QNetworkReply> reply;
    };
    QVector<Inflight> m_inflight;
};

// 发送前把大图压到边长上限内（省 token，也避免部分服务端拒收大图）
QImage imageForUpload(const QImage &src);

// —— 提示词集中定义（调整措辞只改 ai.cpp）——
QString ocrSystemPrompt();
QString ocrUserPrompt();
QString ocrRetryUserPrompt(const QString &previousResult, const QString &correction);
QString translateSystemPrompt(const QString &targetLang);
QString translateUserPrompt(const QString &text);

} // namespace ai
