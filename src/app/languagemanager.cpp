// SPDX-License-Identifier: MIT
#include "app/languagemanager.h"

#include "app/settings.h"

#include <QCollator>
#include <QCoreApplication>
#include <QLibraryInfo>
#include <QLocale>
#include <QQmlEngine>
#include <QTranslator>

#include <algorithm>

namespace {

struct LanguageRecord {
    const char* code;
    const char* nativeName;
    const char* englishName;
};

constexpr LanguageRecord kLanguages[] = {
    {"be", "Беларуская", "Belarusian"},
    {"ca", "Català", "Catalan"},
    {"zh_CN", "简体中文", "Chinese (Simplified)"},
    {"zh_TW", "繁體中文", "Chinese (Traditional)"},
    {"cs", "Čeština", "Czech"},
    {"da", "Dansk", "Danish"},
    {"nl", "Nederlands", "Dutch"},
    {"en", "English", "English"},
    {"eo", "Esperanto", "Esperanto"},
    {"es", "Español", "Spanish"},
    {"fi", "Suomi", "Finnish"},
    {"fr", "Français", "French"},
    {"ka", "ქართული", "Georgian"},
    {"de", "Deutsch", "German"},
    {"el", "Ελληνικά", "Greek"},
    {"hu", "Magyar", "Hungarian"},
    {"id", "Bahasa Indonesia", "Indonesian"},
    {"it", "Italiano", "Italian"},
    {"ja", "日本語", "Japanese"},
    {"ko", "한국어", "Korean"},
    {"nb", "Norsk bokmål", "Norwegian Bokmål"},
    {"pl", "Polski", "Polish"},
    {"pt_PT", "Português", "Portuguese"},
    {"pt_BR", "Português (Brasil)", "Portuguese (Brazil)"},
    {"ro", "Română", "Romanian"},
    {"ru", "Русский", "Russian"},
    {"sr", "Српски", "Serbian"},
    {"sv", "Svenska", "Swedish"},
    {"th", "ไทย", "Thai"},
    {"tr", "Türkçe", "Turkish"},
    {"uk", "Українська", "Ukrainian"},
    {"vi", "Tiếng Việt", "Vietnamese"},
};

} // namespace

class LanguageManager::Private {
public:
    Settings* settings = nullptr;
    QQmlEngine* engine = nullptr;
    QString language = QStringLiteral("en");
    int revision = 0;
    QTranslator* appTranslator = nullptr;
    QTranslator* qtTranslator = nullptr;
};

LanguageManager::LanguageManager(Settings* settings,
                                 QQmlEngine* engine,
                                 QObject* parent)
    : QObject(parent)
    , d(new Private)
{
    d->settings = settings;
    d->engine = engine;
    QString stored;
    if (settings)
        stored = settings->value(QStringLiteral("ui/language")).toString();
    if (stored.isEmpty() || !isSupported(stored))
        stored = resolveSystemLanguage();
    d->language = stored;
}

LanguageManager::~LanguageManager()
{
    delete d;
}

QVariantList LanguageManager::languages() const
{
    QVariantList list;
    for (const LanguageRecord& record : kLanguages) {
        QVariantMap entry;
        entry.insert(QStringLiteral("code"), QString::fromLatin1(record.code));
        entry.insert(QStringLiteral("nativeName"), QString::fromUtf8(record.nativeName));
        entry.insert(QStringLiteral("englishName"), QString::fromLatin1(record.englishName));
        list.append(entry);
    }
    return list;
}

QString LanguageManager::language() const
{
    return d->language;
}

void LanguageManager::setLanguage(const QString& code)
{
    if (code == d->language || !isSupported(code))
        return;
    d->language = code;
    if (d->settings)
        d->settings->setValue(QStringLiteral("ui/language"), code);
    d->revision++;
    emit languageChanged();
}

int LanguageManager::revision() const
{
    return d->revision;
}

QString LanguageManager::resolveSystemLanguage()
{
    const QLocale system = QLocale::system();
    const QString name = system.name();
    if (isSupported(name))
        return name;
    const QString language = system.language() == QLocale::Chinese
        ? (system.territory() == QLocale::Taiwan || system.territory() == QLocale::HongKong
               ? QStringLiteral("zh_TW")
               : QStringLiteral("zh_CN"))
        : QLocale::languageToCode(system.language());
    if (isSupported(language))
        return language;
    return QStringLiteral("en");
}

bool LanguageManager::isSupported(const QString& code)
{
    for (const LanguageRecord& record : kLanguages) {
        if (code == QString::fromLatin1(record.code))
            return true;
    }
    return false;
}

QString LanguageManager::nativeNameFor(const QString& code)
{
    for (const LanguageRecord& record : kLanguages) {
        if (code == QString::fromLatin1(record.code))
            return QString::fromUtf8(record.nativeName);
    }
    return QStringLiteral("English");
}

