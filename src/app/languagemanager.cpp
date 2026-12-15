// SPDX-License-Identifier: MIT
#include "app/languagemanager.h"

#include "app/settings.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLibraryInfo>
#include <QLocale>
#include <QPointer>
#include <QQmlEngine>
#include <QTranslator>

#include <algorithm>

namespace {

struct LanguageRecord {
    const char* code;
    const char* nativeName;
    const char* englishName;
};

// Keep this table in sync with docs/design.md (32 languages). The public list
// is sorted by English name; canonical lookup does not depend on table order.
constexpr LanguageRecord kLanguageRecords[] = {
    {"be", "Беларуская", "Belarusian"},
    {"ca", "Català", "Catalan"},
    {"cs", "Čeština", "Czech"},
    {"da", "Dansk", "Danish"},
    {"de", "Deutsch", "German"},
    {"el", "Ελληνικά", "Greek"},
    {"en", "English", "English"},
    {"eo", "Esperanto", "Esperanto"},
    {"es", "Español", "Spanish"},
    {"fi", "Suomi", "Finnish"},
    {"fr", "Français", "French"},
    {"hu", "Magyar", "Hungarian"},
    {"id", "Bahasa Indonesia", "Indonesian"},
    {"it", "Italiano", "Italian"},
    {"ja", "日本語", "Japanese"},
    {"ka", "ქართული", "Georgian"},
    {"ko", "한국어", "Korean"},
    {"nb", "Norsk bokmål", "Norwegian Bokmål"},
    {"nl", "Nederlands", "Dutch"},
    {"pl", "Polski", "Polish"},
    {"pt_BR", "Português (Brasil)", "Portuguese (Brazil)"},
    {"pt_PT", "Português", "Portuguese"},
    {"ro", "Română", "Romanian"},
    {"ru", "Русский", "Russian"},
    {"sr", "Српски", "Serbian"},
    {"sv", "Svenska", "Swedish"},
    {"th", "ไทย", "Thai"},
    {"tr", "Türkçe", "Turkish"},
    {"uk", "Українська", "Ukrainian"},
    {"vi", "Tiếng Việt", "Vietnamese"},
    {"zh_CN", "简体中文", "Chinese (Simplified)"},
    {"zh_TW", "繁體中文", "Chinese (Traditional)"},
};

const QList<LanguageRecord>& sortedLanguages()
{
    static const QList<LanguageRecord> sorted = [] {
        QList<LanguageRecord> list;
        for (const LanguageRecord& record : kLanguageRecords)
            list.append(record);
        std::stable_sort(list.begin(), list.end(), [](const LanguageRecord& a, const LanguageRecord& b) {
            const QString left = QString::fromLatin1(a.englishName);
            const QString right = QString::fromLatin1(b.englishName);
            const int insensitive = QString::compare(left, right, Qt::CaseInsensitive);
            if (insensitive != 0)
                return insensitive < 0;
            return QString::compare(left, right, Qt::CaseSensitive) < 0;
        });
        return list;
    }();
    return sorted;
}

QString stripLocaleSuffix(QString tag)
{
    tag = tag.trimmed();
    int cut = tag.indexOf(QLatin1Char('.'));
    const int at = tag.indexOf(QLatin1Char('@'));
    if (at >= 0 && (cut < 0 || at < cut))
        cut = at;
    if (cut >= 0)
        tag.truncate(cut);
    tag.replace(QLatin1Char('-'), QLatin1Char('_'));
    return tag;
}

QString languagePart(const QString& code)
{
    return code.section(QLatin1Char('_'), 0, 0);
}

} // namespace

class LanguageManager::Private {
public:
    Settings* settings = nullptr;
    QPointer<QQmlEngine> engine;
    QString language = QStringLiteral("en");
    int revision = 0;
    QTranslator* appTranslator = nullptr;
    QTranslator* qtTranslator = nullptr;

    void removeTranslators();
    void applyLanguage(LanguageManager* manager, const QString& code);
    QTranslator* loadAppTranslator(LanguageManager* manager, const QString& code) const;
    QTranslator* loadQtTranslator(LanguageManager* manager, const QString& code) const;
};

void LanguageManager::Private::removeTranslators()
{
    if (QCoreApplication::instance()) {
        if (appTranslator)
            QCoreApplication::removeTranslator(appTranslator);
        if (qtTranslator)
            QCoreApplication::removeTranslator(qtTranslator);
    }
    delete appTranslator;
    appTranslator = nullptr;
    delete qtTranslator;
    qtTranslator = nullptr;
}

QTranslator* LanguageManager::Private::loadAppTranslator(LanguageManager* manager, const QString& code) const
{
    QStringList candidates;
    candidates.append(QStringLiteral(":/i18n/swprogrammer_%1.qm").arg(code));
    const QString translationsDir = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
    if (!translationsDir.isEmpty())
        candidates.append(QDir(translationsDir).filePath(QStringLiteral("swprogrammer_%1.qm").arg(code)));
    const QString appDir = QCoreApplication::applicationDirPath();
    if (!appDir.isEmpty())
        candidates.append(QDir(appDir).filePath(QStringLiteral("translations/swprogrammer_%1.qm").arg(code)));

    for (const QString& path : candidates) {
        auto* translator = new QTranslator(manager);
        if (translator->load(path))
            return translator;
        delete translator;
    }
    return nullptr;
}

QTranslator* LanguageManager::Private::loadQtTranslator(LanguageManager* manager, const QString& code) const
{
    const QString translationsDir = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
    if (translationsDir.isEmpty())
        return nullptr;

    QStringList locales;
    locales.append(code);
    const QString base = languagePart(code);
    if (base != code)
        locales.append(base);
    // Norwegian Bokmål is shipped as nb/no in Qt's own catalogs depending on
    // the Qt release; try the common aliases as a last resort.
    if (base == QStringLiteral("nb")) {
        locales.append(QStringLiteral("nb_NO"));
        locales.append(QStringLiteral("no"));
    }
    locales.removeDuplicates();

    for (const QString& locale : locales) {
        const QStringList names = {
            QStringLiteral("qtbase_%1.qm").arg(locale),
            QStringLiteral("qt_%1.qm").arg(locale),
        };
        for (const QString& name : names) {
            const QString path = QDir(translationsDir).filePath(name);
            if (!QFileInfo::exists(path))
                continue;
            auto* translator = new QTranslator(manager);
            if (translator->load(path))
                return translator;
            delete translator;
        }
    }
    return nullptr;
}

void LanguageManager::Private::applyLanguage(LanguageManager* manager, const QString& code)
{
    removeTranslators();

    if (code != QStringLiteral("en") && QCoreApplication::instance()) {
        QTranslator* app = loadAppTranslator(manager, code);
        QTranslator* qt = loadQtTranslator(manager, code);
        if (qt) {
            QCoreApplication::installTranslator(qt);
            qtTranslator = qt;
        }
        if (app) {
            QCoreApplication::installTranslator(app);
            appTranslator = app;
        } else {
            qWarning("LanguageManager: no translation catalog found for '%s'; using English source strings",
                     qPrintable(code));
        }
    }

    // The application locale drives date/time, number, and size formatting in
    // models and QML even when a catalog is missing.
    QLocale::setDefault(QLocale(code));

    if (!engine.isNull())
        engine->retranslate();
}

LanguageManager::LanguageManager(Settings* settings,
                                 QQmlEngine* engine,
                                 QObject* parent)
    : QObject(parent)
    , d(new Private)
{
    d->settings = settings;
    d->engine = engine;

    const QString stored = settings ? settings->language() : QString();
    QString initial = canonicalCode(stored);
    if (initial.isEmpty()) {
        if (!stored.isEmpty()) {
            qWarning("LanguageManager: unsupported persisted language '%s'; resolving the system language",
                     qPrintable(stored));
            if (settings)
                settings->remove(QString::fromLatin1(SettingsKeys::Language));
        }
        initial = resolveSystemLanguage();
    }
    d->language = initial;
    d->applyLanguage(this, initial);
}

LanguageManager::~LanguageManager()
{
    d->removeTranslators();
    delete d;
}

void LanguageManager::setEngine(QQmlEngine* engine)
{
    d->engine = engine;
}

QVariantList LanguageManager::languages() const
{
    QVariantList list;
    const QList<LanguageRecord>& records = sortedLanguages();
    list.reserve(records.size());
    for (const LanguageRecord& record : records) {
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
    const QString canonical = canonicalCode(code);
    if (canonical.isEmpty() || canonical == d->language)
        return;
    d->language = canonical;
    d->applyLanguage(this, canonical);
    if (d->settings)
        d->settings->setLanguage(canonical);
    ++d->revision;
    emit languageChanged();
}

int LanguageManager::revision() const
{
    return d->revision;
}

QString LanguageManager::resolveSystemLanguage()
{
    const QLocale system = QLocale::system();
    const QStringList uiLanguages = system.uiLanguages();
    for (const QString& tag : uiLanguages) {
        const QString code = matchLocaleName(tag);
        if (!code.isEmpty())
            return code;
    }
    const QString byName = matchLocale(system);
    if (!byName.isEmpty())
        return byName;
    return QStringLiteral("en");
}

bool LanguageManager::isSupported(const QString& code)
{
    return !canonicalCode(code).isEmpty();
}

QString LanguageManager::nativeNameFor(const QString& code)
{
    const QString canonical = canonicalCode(code);
    if (!canonical.isEmpty()) {
        for (const LanguageRecord& record : kLanguageRecords) {
            if (canonical == QLatin1String(record.code))
                return QString::fromUtf8(record.nativeName);
        }
    }
    return QStringLiteral("English");
}

QString LanguageManager::canonicalCode(const QString& code)
{
    const QString trimmed = code.trimmed();
    if (trimmed.isEmpty())
        return {};
    for (const LanguageRecord& record : kLanguageRecords) {
        if (trimmed.compare(QLatin1String(record.code), Qt::CaseInsensitive) == 0)
            return QString::fromLatin1(record.code);
    }
    return {};
}

QString LanguageManager::matchLocale(const QLocale& locale)
{
    const QString name = locale.name();
    if (!name.isEmpty() && name != QStringLiteral("C")) {
        const QString matched = matchLocaleName(name);
        if (!matched.isEmpty())
            return matched;
    }
    const QString byLanguage = QLocale::languageToCode(locale.language());
    if (!byLanguage.isEmpty())
        return matchLocaleName(byLanguage);
    return {};
}

QString LanguageManager::matchLocaleName(const QString& localeName)
{
    const QString normalized = stripLocaleSuffix(localeName);
    if (normalized.isEmpty() || normalized.compare(QStringLiteral("C"), Qt::CaseInsensitive) == 0
        || normalized.compare(QStringLiteral("POSIX"), Qt::CaseInsensitive) == 0) {
        return {};
    }

    // Exact language codes win, so pt_BR/pt_PT, zh_CN/zh_TW, and nb resolve
    // without guessing from territory.
    const QString exact = canonicalCode(normalized);
    if (!exact.isEmpty())
        return exact;

    const QStringList parts = normalized.split(QLatin1Char('_'), Qt::SkipEmptyParts);
    if (parts.isEmpty())
        return {};
    const QString language = parts.first().toLower();
    QString script;
    QString territory;
    for (int i = 1; i < parts.size(); ++i) {
        const QString part = parts.at(i);
        if (part.size() == 4 && part.at(0).isLetter() && script.isEmpty()) {
            script = part.toLower();
        } else if (part.size() == 2 && part.at(0).isLetter()) {
            territory = part.toUpper();
        } else if (part.size() == 3 && part.at(0).isDigit()) {
            territory = part;
        }
    }

    if (language == QStringLiteral("zh")) {
        if (script == QStringLiteral("hant") || territory == QStringLiteral("TW")
            || territory == QStringLiteral("HK") || territory == QStringLiteral("MO")) {
            return QStringLiteral("zh_TW");
        }
        return QStringLiteral("zh_CN");
    }
    if (language == QStringLiteral("pt")) {
        // Brazil is the default territory for plain "pt" (matching QLocale);
        // Portugal, Africa, and Timor-Leste follow European orthography.
        if (territory == QStringLiteral("BR") || territory.isEmpty())
            return QStringLiteral("pt_BR");
        return QStringLiteral("pt_PT");
    }
    if (language == QStringLiteral("nb") || language == QStringLiteral("no")
        || language == QStringLiteral("nn")) {
        return QStringLiteral("nb");
    }

    const QString byLanguage = canonicalCode(language);
    if (!byLanguage.isEmpty())
        return byLanguage;
    return {};
}
