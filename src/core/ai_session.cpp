#include "core/ai_session.h"

#include <QString>

namespace ai {

Session::Session(QObject *parent)
    : QObject(parent)
{
}

QString Session::imageKey(const QString &path, const QImage &image)
{
    // cacheKey 随内容变化（旋转 / 翻转 / 重新解码），比单看路径更可靠
    return path + QLatin1Char('#') + QString::number(image.cacheKey());
}

void Session::setCurrentImage(const QImage &image, const QString &key, const QString &title)
{
    m_image = image;
    m_key = key;
    m_title = title;
    // 归属徽标要跟着切图即时更新，所以这里也发一次
    emit changed();
}

void Session::setTargetLang(const QString &lang)
{
    if (lang.isEmpty() || lang == m_lang)
        return;
    m_lang = lang;
    emit changed();
}

qint64 Session::elapsedMs() const
{
    return m_state == State::Running ? m_timer.elapsed() : m_lastMs;
}

QString Session::jobLabel() const
{
    return m_job == Job::Translate ? QStringLiteral("翻译") : QStringLiteral("识别");
}

void Session::emitNotice(const QString &text, int timeout)
{
    emit notice(text, timeout);
}

void Session::start(Job job)
{
    ++m_gen;
    m_state = State::Running;
    m_job = job;
    m_error.clear();
    m_lastMs = 0;
    m_timer.start();
    emit changed();
    emitNotice(QStringLiteral("AI %1中…").arg(jobLabel()), 2000);
}

void Session::runOcr(const QImage &image, const QString &key, const QString &title)
{
    if (image.isNull()) {
        emitNotice(QStringLiteral("当前没有图片，无法识别"), 5000);
        return;
    }
    m_image = image;
    m_key = key;
    m_title = title;
    // 换了图：旧结果不属于这张，先清掉再识别（同图重试则保留，失败可回看）
    if (!m_resultKey.isEmpty() && m_resultKey != key) {
        m_source.clear();
        m_translated.clear();
        m_translatedLang.clear();
        m_resultKey.clear();
        m_resultTitle.clear();
    }
    start(Job::Ocr);
    doOcr(QString(), QString(), false);
}

void Session::runOcrThenTranslate(const QImage &image, const QString &key, const QString &title)
{
    if (image.isNull()) {
        emitNotice(QStringLiteral("当前没有图片，无法翻译"), 5000);
        return;
    }
    m_image = image;
    m_key = key;
    m_title = title;
    if (!m_resultKey.isEmpty() && m_resultKey != key) {
        m_source.clear();
        m_translated.clear();
        m_translatedLang.clear();
        m_resultKey.clear();
        m_resultTitle.clear();
    }
    start(Job::Ocr);
    doOcr(QString(), QString(), true);
}

void Session::runTranslate()
{
    if (!hasSource()) {
        emitNotice(QStringLiteral("还没有原文，请先「识别文字」"), 5000);
        return;
    }
    if (!belongsToCurrent()) {
        emitNotice(QStringLiteral("结果属于 %1，切回那张图后再翻译")
                           .arg(m_resultTitle.isEmpty() ? QStringLiteral("另一张图")
                                                        : m_resultTitle),
                   6000);
        return;
    }
    start(Job::Translate);
    doTranslate();
}

void Session::retryOcr(const QString &correction)
{
    if (!belongsToCurrent()) {
        emitNotice(QStringLiteral("结果属于 %1，切回那张图后再重试")
                           .arg(m_resultTitle.isEmpty() ? QStringLiteral("另一张图")
                                                        : m_resultTitle),
                   6000);
        return;
    }
    if (m_image.isNull()) {
        emitNotice(QStringLiteral("当前没有图片，无法识别"), 5000);
        return;
    }
    start(Job::Ocr);
    doOcr(m_source, correction, false);
}

void Session::cancel()
{
    if (!busy())
        return;
    ++m_gen;                    // 迟到的回调按代号丢弃
    Client::instance().cancel(this);
    m_state = State::Idle;
    m_job = Job::None;
    m_error.clear();
    m_lastMs = 0;
    emit changed();
    emitNotice(QStringLiteral("已取消"), 2500);
}

void Session::doOcr(const QString &previous, const QString &correction, bool thenTranslate)
{
    const int gen = m_gen;
    const QSize sentSize = imageForUpload(m_image).size();

    auto cb = [this, gen, thenTranslate, sentSize](bool ok, const QString &text) {
        if (gen != m_gen)
            return; // 已取消，或被新请求取代
        if (!ok) {
            // 失败保留上一份结果：一次网络抖动不该把已经识别好的文本弄丢
            m_state = State::Failed;
            m_error = text;
            m_lastMs = m_timer.elapsed();
            emit changed();
            emit notice(text, 8000);
            return;
        }
        m_source = text;
        m_translated.clear();       // 原文变了，旧译文失效
        m_translatedLang.clear();
        m_resultKey = m_key;
        m_resultTitle = m_title;
        m_state = State::Idle;
        m_error.clear();
        m_lastMs = m_timer.elapsed();
        emit changed();
        emitNotice(QStringLiteral("识别完成（%1s，发送 %2×%3）")
                           .arg(m_lastMs / 1000.0, 0, 'f', 1)
                           .arg(sentSize.width())
                           .arg(sentSize.height()),
                   3000);
        if (thenTranslate)
            runTranslate();
    };

#ifdef IMGLOOKING_TEST_HOOKS
    if (m_backend) {
        Request r;
        r.job = Job::Ocr;
        r.image = m_image;
        r.previous = previous;
        r.correction = correction;
        r.lang = m_lang;
        m_backend(r, cb);
        return;
    }
#endif
    Client::instance().ocr(m_image, previous, correction, this, cb);
}

void Session::doTranslate()
{
    const int gen = m_gen;
    const QString src = m_source;
    const QString lang = m_lang;

    auto cb = [this, gen, lang](bool ok, const QString &text) {
        if (gen != m_gen)
            return;
        if (!ok) {
            m_state = State::Failed;
            m_error = text;
            m_lastMs = m_timer.elapsed();
            emit changed();
            emit notice(text, 8000);
            return;
        }
        m_translated = text;
        m_translatedLang = lang;
        m_state = State::Idle;
        m_error.clear();
        m_lastMs = m_timer.elapsed();
        emit changed();
        emitNotice(QStringLiteral("翻译完成（%1s）").arg(m_lastMs / 1000.0, 0, 'f', 1), 3000);
    };

#ifdef IMGLOOKING_TEST_HOOKS
    if (m_backend) {
        Request r;
        r.job = Job::Translate;
        r.text = src;
        r.lang = lang;
        m_backend(r, cb);
        return;
    }
#endif
    Client::instance().translate(src, lang, this, cb);
}

} // namespace ai
