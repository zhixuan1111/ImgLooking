#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QString>

#include "core/ai.h"

namespace ai
{

// ---------------------------------------------------------------------------
// AI 识图 / 翻译的会话状态（单一数据源）
//
// 卡片（画布浮层）与工作台（右侧面板 / 独立窗口）都只读这一份状态，不再各自
// 维护「上次结果」，因此不会出现两处显示不一致。要点：
// - 结果带 resultKey（图路径 + 内容指纹），与当前图不一致时只展示不改写：
//   翻译 / 重试会被拒绝，避免把上一张图的结果套到新图上
// - 失败不清空已有结果；取消 / 新请求用代号（generation）丢弃迟到回调
// - 原文与译文分开存放：翻译不再覆盖原文，重试永远基于原文
// ---------------------------------------------------------------------------

class Session : public QObject
{
    Q_OBJECT

public:
    enum class State
    {
        Idle,
        Running,
        Failed
    };
    enum class Job
    {
        None,
        Ocr,
        Translate
    };

    explicit Session(QObject *parent = nullptr);

    // —— 当前图（每次加载 / 旋转后同步）——
    void setCurrentImage(const QImage &image, const QString &key, const QString &title);
    QImage currentImage() const
    {
        return m_image;
    }
    QString currentKey() const
    {
        return m_key;
    }
    QString currentTitle() const
    {
        return m_title;
    }

    // —— 动作 ——
    void runOcr(const QImage &image, const QString &key, const QString &title);
    void runTranslate(); // 基于已有原文，源不属于当前图时拒绝
    void runOcrThenTranslate(const QImage &image, const QString &key, const QString &title);
    void retryOcr(const QString &correction);
    void cancel();

    // —— 状态查询 ——
    State state() const
    {
        return m_state;
    }
    Job job() const
    {
        return m_job;
    }
    bool busy() const
    {
        return m_state == State::Running;
    }
    QString error() const
    {
        return m_error;
    }

    QString sourceText() const
    {
        return m_source;
    }
    QString translatedText() const
    {
        return m_translated;
    }
    QString translatedLang() const
    {
        return m_translatedLang;
    }
    bool hasSource() const
    {
        return !m_source.isEmpty();
    }
    bool hasTranslation() const
    {
        return !m_translated.isEmpty();
    }

    QString resultKey() const
    {
        return m_resultKey;
    }
    QString resultTitle() const
    {
        return m_resultTitle;
    }
    // 没有结果时视为「属于当前图」，避免空状态被当成他人结果
    bool belongsToCurrent() const
    {
        return m_resultKey.isEmpty() || m_resultKey == m_key;
    }

    QString targetLang() const
    {
        return m_lang;
    }
    void setTargetLang(const QString &lang);

    qint64 elapsedMs() const; // 进行中取实时值，结束后保留本次耗时
    QString jobLabel() const; // 「识别」/「翻译」

    // 图路径 + 内容指纹：旋转 / 翻转后指纹变化，旧结果自动失配
    static QString imageKey(const QString &path, const QImage &image);

#ifdef IMGLOOKING_TEST_HOOKS
    // 测试用：替换网络后端，避免 ui_test 真发请求（仅测试目标定义该宏）
    struct Request
    {
        Job job = Job::None;
        QImage image;
        QString text;
        QString previous;
        QString correction;
        QString lang;
    };
    using Backend = std::function<void(const Request &, Callback)>;
    void setBackend(Backend fn)
    {
        m_backend = std::move(fn);
    }
#endif

signals:
    void changed();
    void notice(const QString &text, int timeout);

private:
    void start(Job job);
    void emitNotice(const QString &text, int timeout = 3000);
    void doOcr(const QString &previous, const QString &correction, bool thenTranslate);
    void doTranslate();

    State m_state = State::Idle;
    Job m_job = Job::None;
    QString m_error;

    QImage m_image;
    QString m_key;
    QString m_title;

    QString m_source;
    QString m_translated;
    QString m_translatedLang;
    QString m_resultKey;
    QString m_resultTitle;

    QString m_lang = QStringLiteral("简体中文");
    bool m_pendingTranslate = false;

    QElapsedTimer m_timer;
    qint64 m_lastMs = 0;
    int m_gen = 0; // 请求代号：取消 / 新请求 +1，迟到回调按代号丢弃

#ifdef IMGLOOKING_TEST_HOOKS
    Backend m_backend;
#endif
};

} // namespace ai
