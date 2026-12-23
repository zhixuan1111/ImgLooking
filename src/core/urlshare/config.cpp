#include "core/urlshare/config.h"

#include <QSettings>

namespace urlshare
{
namespace
{

QSettings *store()
{
    static QSettings s(QStringLiteral("ImgLooking"), QStringLiteral("ImgLooking"));
    return &s;
}

} // namespace

Settings loadSettings()
{
    QSettings *st = store();
    Settings s;
    s.port = st->value(QStringLiteral("urlshare/port"), 49300).toInt();
    if (s.port < 1024 || s.port > 65535)
        s.port = 49300;
    s.publicBase = st->value(QStringLiteral("urlshare/publicBase")).toString().trimmed();
    while (s.publicBase.endsWith(QLatin1Char('/')))
        s.publicBase.chop(1);
    s.serviceEnabled = st->value(QStringLiteral("urlshare/serviceEnabled"), true).toBool();
    s.shareMode = st->value(QStringLiteral("urlshare/shareMode"), ShareFolder).toInt();
    if (s.shareMode != SharePerImage && s.shareMode != ShareFolder)
        s.shareMode = ShareFolder;
    s.linkStyle = st->value(QStringLiteral("urlshare/linkStyle"), LinkRaw).toInt();
    if (s.linkStyle != LinkViewer && s.linkStyle != LinkRaw)
        s.linkStyle = LinkRaw;

    s.expiryHours = st->value(QStringLiteral("urlshare/expiryHours"), 24).toInt();
    if (s.expiryHours != 1 && s.expiryHours != 24 && s.expiryHours != 168)
        s.expiryHours = 24;
    s.maxSizeMb = st->value(QStringLiteral("urlshare/maxSizeMb"), 20).toInt();
    if (s.maxSizeMb != 5 && s.maxSizeMb != 10 && s.maxSizeMb != 20 && s.maxSizeMb != 50)
        s.maxSizeMb = 20;

    s.keepOldOnRegen = st->value(QStringLiteral("urlshare/keepOld"), false).toBool();
    s.stripExif = st->value(QStringLiteral("urlshare/stripExif"), true).toBool();
    s.markdownCopy = st->value(QStringLiteral("urlshare/markdownCopy"), false).toBool();
    s.rememberRecords = st->value(QStringLiteral("urlshare/remember"), true).toBool();
    s.firstConfirmDone = st->value(QStringLiteral("urlshare/firstConfirmDone"), false).toBool();
    return s;
}

void saveSettings(const Settings &s)
{
    QSettings *st = store();
    st->setValue(QStringLiteral("urlshare/port"), qBound(1024, s.port, 65535));
    st->setValue(QStringLiteral("urlshare/publicBase"), s.publicBase.trimmed());
    st->setValue(QStringLiteral("urlshare/serviceEnabled"), s.serviceEnabled);
    st->setValue(QStringLiteral("urlshare/shareMode"), s.shareMode);
    st->setValue(QStringLiteral("urlshare/linkStyle"), s.linkStyle);
    st->setValue(QStringLiteral("urlshare/expiryHours"), s.expiryHours);
    st->setValue(QStringLiteral("urlshare/maxSizeMb"), s.maxSizeMb);
    st->setValue(QStringLiteral("urlshare/keepOld"), s.keepOldOnRegen);
    st->setValue(QStringLiteral("urlshare/stripExif"), s.stripExif);
    st->setValue(QStringLiteral("urlshare/markdownCopy"), s.markdownCopy);
    st->setValue(QStringLiteral("urlshare/remember"), s.rememberRecords);
    st->setValue(QStringLiteral("urlshare/firstConfirmDone"), s.firstConfirmDone);
}

} // namespace urlshare
