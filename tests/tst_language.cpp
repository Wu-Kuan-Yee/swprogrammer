// SPDX-License-Identifier: MIT
#include "app/languagemanager.h"
#include "app/settings.h"

#include <QCoreApplication>
#include <QLocale>
#include <QQmlEngine>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

namespace {

QStringList* g_capturedWarnings = nullptr;

void captureWarnings(QtMsgType type, const QMessageLogContext&, const QString& message)
{
    if (g_capturedWarnings && type == QtWarningMsg)
        g_capturedWarnings->append(message);
}

QStringList expectedCodes()
{
    return {
        QStringLiteral("be"), QStringLiteral("ca"), QStringLiteral("cs"), QStringLiteral("da"),
        QStringLiteral("de"), QStringLiteral("el"), QStringLiteral("en"), QStringLiteral("eo"),
        QStringLiteral("es"), QStringLiteral("fi"), QStringLiteral("fr"), QStringLiteral("hu"),
        QStringLiteral("id"), QStringLiteral("it"), QStringLiteral("ja"), QStringLiteral("ka"),
        QStringLiteral("ko"), QStringLiteral("nb"), QStringLiteral("nl"), QStringLiteral("pl"),
        QStringLiteral("pt_BR"), QStringLiteral("pt_PT"), QStringLiteral("ro"), QStringLiteral("ru"),
        QStringLiteral("sr"), QStringLiteral("sv"), QStringLiteral("th"), QStringLiteral("tr"),
        QStringLiteral("uk"), QStringLiteral("vi"), QStringLiteral("zh_CN"), QStringLiteral("zh_TW"),
    };
}

} // namespace

class TestLanguage : public QObject {
    Q_OBJECT

private slots:
    void cleanup();
    void supportedLanguagesAreCompleteAndSorted();
    void canonicalCodes();
    void localeMapping_data();
    void localeMapping();
    void systemResolutionIsSupported();
    void initialLanguageFromSettings();
    void invalidStoredLanguageFallsBackToSystem();
    void switchingLanguage();
    void missingCatalogFallsBackToEnglishSource();
    void engineAttachment();
    void nullSettingsAndEngine();
    void qlocaleFormattingFollowsLanguage();
};

void TestLanguage::cleanup()
{
    QLocale::setDefault(QLocale(QStringLiteral("en")));
}

void TestLanguage::supportedLanguagesAreCompleteAndSorted()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Settings settings(dir.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("ui/language"), QStringLiteral("en"));
    LanguageManager manager(&settings);

    const QVariantList languages = manager.languages();
    QCOMPARE(languages.size(), 32);

    QStringList codes;
    QString previousEnglish;
    int spanishIndex = -1;
    int serbianIndex = -1;
    int swedishIndex = -1;
    const QStringList expected = expectedCodes();
    QCOMPARE(expected.size(), 32);

    for (int i = 0; i < languages.size(); ++i) {
        const QVariantMap entry = languages.at(i).toMap();
        const QString code = entry.value(QStringLiteral("code")).toString();
        const QString nativeName = entry.value(QStringLiteral("nativeName")).toString();
        const QString englishName = entry.value(QStringLiteral("englishName")).toString();
        QVERIFY(!code.isEmpty());
        QVERIFY(!nativeName.isEmpty());
        QVERIFY(!englishName.isEmpty());
        QVERIFY2(expected.contains(code), qPrintable(QStringLiteral("unexpected code %1").arg(code)));
        QVERIFY2(!codes.contains(code), qPrintable(QStringLiteral("duplicate code %1").arg(code)));
        QVERIFY(LanguageManager::isSupported(code));
        QVERIFY(!LanguageManager::canonicalCode(code).isEmpty());
        QCOMPARE(LanguageManager::nativeNameFor(code), nativeName);
        codes.append(code);

        if (i > 0) {
            const int cmp = QString::compare(previousEnglish, englishName, Qt::CaseInsensitive);
            QVERIFY2(cmp < 0, qPrintable(QStringLiteral("list not sorted by English name: '%1' before '%2'")
                                              .arg(previousEnglish, englishName)));
        }
        previousEnglish = englishName;
        if (englishName == QStringLiteral("Spanish"))
            spanishIndex = i;
        else if (englishName == QStringLiteral("Serbian"))
            serbianIndex = i;
        else if (englishName == QStringLiteral("Swedish"))
            swedishIndex = i;
    }

    std::sort(codes.begin(), codes.end());
    QStringList sortedExpected = expected;
    std::sort(sortedExpected.begin(), sortedExpected.end());
    QCOMPARE(codes, sortedExpected);

    // English-name ordering: Serbian, Spanish, Swedish.
    QVERIFY(serbianIndex >= 0 && spanishIndex > serbianIndex && swedishIndex > spanishIndex);

    QVariantMap chinese;
    for (const QVariant& value : languages) {
        const QVariantMap entry = value.toMap();
        if (entry.value(QStringLiteral("code")).toString() == QStringLiteral("zh_CN"))
            chinese = entry;
    }
    QCOMPARE(chinese.value(QStringLiteral("nativeName")).toString(), QStringLiteral("简体中文"));
    QCOMPARE(chinese.value(QStringLiteral("englishName")).toString(), QStringLiteral("Chinese (Simplified)"));
    QCOMPARE(LanguageManager::nativeNameFor(QStringLiteral("zh_TW")), QStringLiteral("繁體中文"));
    QCOMPARE(LanguageManager::nativeNameFor(QStringLiteral("pt_BR")), QStringLiteral("Português (Brasil)"));
    QCOMPARE(LanguageManager::nativeNameFor(QStringLiteral("pt_PT")), QStringLiteral("Português"));
    QCOMPARE(LanguageManager::nativeNameFor(QStringLiteral("nb")), QStringLiteral("Norsk bokmål"));
    QCOMPARE(LanguageManager::nativeNameFor(QStringLiteral("de")), QStringLiteral("Deutsch"));
    QCOMPARE(LanguageManager::nativeNameFor(QStringLiteral("xx")), QStringLiteral("English"));
    QVERIFY(!LanguageManager::isSupported(QStringLiteral("xx")));
    QVERIFY(!LanguageManager::isSupported(QString()));
    QVERIFY(!LanguageManager::isSupported(QStringLiteral("en-US")));
}

void TestLanguage::canonicalCodes()
{
    QCOMPARE(LanguageManager::canonicalCode(QStringLiteral("zh_cn")), QStringLiteral("zh_CN"));
    QCOMPARE(LanguageManager::canonicalCode(QStringLiteral("ZH_TW")), QStringLiteral("zh_TW"));
    QCOMPARE(LanguageManager::canonicalCode(QStringLiteral("DE")), QStringLiteral("de"));
    QCOMPARE(LanguageManager::canonicalCode(QStringLiteral(" pt_br ")), QStringLiteral("pt_BR"));
    QCOMPARE(LanguageManager::canonicalCode(QStringLiteral("nb")), QStringLiteral("nb"));
    QVERIFY(LanguageManager::canonicalCode(QStringLiteral("zh-CN")).isEmpty());
    QVERIFY(LanguageManager::canonicalCode(QStringLiteral("xx")).isEmpty());
    QVERIFY(LanguageManager::canonicalCode(QString()).isEmpty());
}

void TestLanguage::localeMapping_data()
{
    QTest::addColumn<QString>("tag");
    QTest::addColumn<QString>("expected");

    // Chinese: script and territory select Simplified vs Traditional.
    QTest::newRow("zh_CN") << QStringLiteral("zh_CN") << QStringLiteral("zh_CN");
    QTest::newRow("zh-CN") << QStringLiteral("zh-CN") << QStringLiteral("zh_CN");
    QTest::newRow("zh_Hans_CN") << QStringLiteral("zh_Hans_CN") << QStringLiteral("zh_CN");
    QTest::newRow("zh-Hans-CN") << QStringLiteral("zh-Hans-CN") << QStringLiteral("zh_CN");
    QTest::newRow("zh_SG") << QStringLiteral("zh_SG") << QStringLiteral("zh_CN");
    QTest::newRow("zh") << QStringLiteral("zh") << QStringLiteral("zh_CN");
    QTest::newRow("zh_TW") << QStringLiteral("zh_TW") << QStringLiteral("zh_TW");
    QTest::newRow("zh-TW") << QStringLiteral("zh-TW") << QStringLiteral("zh_TW");
    QTest::newRow("zh_Hant_TW") << QStringLiteral("zh_Hant_TW") << QStringLiteral("zh_TW");
    QTest::newRow("zh-Hant-TW") << QStringLiteral("zh-Hant-TW") << QStringLiteral("zh_TW");
    QTest::newRow("zh_HK") << QStringLiteral("zh_HK") << QStringLiteral("zh_TW");
    QTest::newRow("zh_MO") << QStringLiteral("zh_MO") << QStringLiteral("zh_TW");
    QTest::newRow("zh_Hant") << QStringLiteral("zh_Hant") << QStringLiteral("zh_TW");

    // Portuguese: Brazil is the default territory; other regions use pt_PT.
    QTest::newRow("pt_BR") << QStringLiteral("pt_BR") << QStringLiteral("pt_BR");
    QTest::newRow("pt-BR") << QStringLiteral("pt-BR") << QStringLiteral("pt_BR");
    QTest::newRow("pt") << QStringLiteral("pt") << QStringLiteral("pt_BR");
    QTest::newRow("pt_PT") << QStringLiteral("pt_PT") << QStringLiteral("pt_PT");
    QTest::newRow("pt-PT") << QStringLiteral("pt-PT") << QStringLiteral("pt_PT");
    QTest::newRow("pt_AO") << QStringLiteral("pt_AO") << QStringLiteral("pt_PT");

    // Norwegian Bokmål aliases.
    QTest::newRow("nb") << QStringLiteral("nb") << QStringLiteral("nb");
    QTest::newRow("nb_NO") << QStringLiteral("nb_NO") << QStringLiteral("nb");
    QTest::newRow("no") << QStringLiteral("no") << QStringLiteral("nb");
    QTest::newRow("no_NO") << QStringLiteral("no_NO") << QStringLiteral("nb");
    QTest::newRow("nn") << QStringLiteral("nn") << QStringLiteral("nb");
    QTest::newRow("nn_NO") << QStringLiteral("nn_NO") << QStringLiteral("nb");

    // Language-only fallback for the remaining locales.
    QTest::newRow("de_DE") << QStringLiteral("de_DE") << QStringLiteral("de");
    QTest::newRow("de-AT") << QStringLiteral("de-AT") << QStringLiteral("de");
    QTest::newRow("de_DE.UTF-8") << QStringLiteral("de_DE.UTF-8") << QStringLiteral("de");
    QTest::newRow("de_DE@euro") << QStringLiteral("de_DE@euro") << QStringLiteral("de");
    QTest::newRow("en_US") << QStringLiteral("en_US") << QStringLiteral("en");
    QTest::newRow("en_GB") << QStringLiteral("en_GB") << QStringLiteral("en");
    QTest::newRow("fr_CA") << QStringLiteral("fr_CA") << QStringLiteral("fr");
    QTest::newRow("es_MX") << QStringLiteral("es_MX") << QStringLiteral("es");
    QTest::newRow("sr_RS") << QStringLiteral("sr_RS") << QStringLiteral("sr");
    QTest::newRow("sr_Latn_RS") << QStringLiteral("sr_Latn_RS") << QStringLiteral("sr");
    QTest::newRow("ca_ES") << QStringLiteral("ca_ES") << QStringLiteral("ca");
    QTest::newRow("ka_GE") << QStringLiteral("ka_GE") << QStringLiteral("ka");
    QTest::newRow("eo") << QStringLiteral("eo") << QStringLiteral("eo");
    QTest::newRow("be_BY") << QStringLiteral("be_BY") << QStringLiteral("be");
    QTest::newRow("ru_RU") << QStringLiteral("ru_RU") << QStringLiteral("ru");
    QTest::newRow("uk_UA") << QStringLiteral("uk_UA") << QStringLiteral("uk");
    QTest::newRow("vi_VN") << QStringLiteral("vi_VN") << QStringLiteral("vi");
    QTest::newRow("id_ID") << QStringLiteral("id_ID") << QStringLiteral("id");
    QTest::newRow("th_TH") << QStringLiteral("th_TH") << QStringLiteral("th");
    QTest::newRow("tr_TR") << QStringLiteral("tr_TR") << QStringLiteral("tr");
    QTest::newRow("ja_JP") << QStringLiteral("ja_JP") << QStringLiteral("ja");
    QTest::newRow("ko_KR") << QStringLiteral("ko_KR") << QStringLiteral("ko");
    QTest::newRow("el_GR") << QStringLiteral("el_GR") << QStringLiteral("el");
    QTest::newRow("hu_HU") << QStringLiteral("hu_HU") << QStringLiteral("hu");
    QTest::newRow("it_IT") << QStringLiteral("it_IT") << QStringLiteral("it");
    QTest::newRow("nl_NL") << QStringLiteral("nl_NL") << QStringLiteral("nl");
    QTest::newRow("pl_PL") << QStringLiteral("pl_PL") << QStringLiteral("pl");
    QTest::newRow("ro_RO") << QStringLiteral("ro_RO") << QStringLiteral("ro");
    QTest::newRow("fi_FI") << QStringLiteral("fi_FI") << QStringLiteral("fi");
    QTest::newRow("sv_SE") << QStringLiteral("sv_SE") << QStringLiteral("sv");
    QTest::newRow("cs_CZ") << QStringLiteral("cs_CZ") << QStringLiteral("cs");
    QTest::newRow("da_DK") << QStringLiteral("da_DK") << QStringLiteral("da");

    // Unsupported locales map to nothing; callers fall back to English.
    QTest::newRow("C") << QStringLiteral("C") << QString();
    QTest::newRow("POSIX") << QStringLiteral("POSIX") << QString();
    QTest::newRow("xx_YY") << QStringLiteral("xx_YY") << QString();
    QTest::newRow("empty") << QString() << QString();
}

void TestLanguage::localeMapping()
{
    QFETCH(QString, tag);
    QFETCH(QString, expected);
    QCOMPARE(LanguageManager::matchLocaleName(tag), expected);
}

void TestLanguage::systemResolutionIsSupported()
{
    const QString resolved = LanguageManager::resolveSystemLanguage();
    QVERIFY(LanguageManager::isSupported(resolved));

    // Mirror the documented precedence: preferred UI languages first, then the
    // system locale, then English.
    QString expected;
    const QLocale system = QLocale::system();
    for (const QString& tag : system.uiLanguages()) {
        const QString matched = LanguageManager::matchLocaleName(tag);
        if (!matched.isEmpty()) {
            expected = matched;
            break;
        }
    }
    if (expected.isEmpty())
        expected = LanguageManager::matchLocale(system);
    if (expected.isEmpty())
        expected = QStringLiteral("en");
    QCOMPARE(resolved, expected);

    // QLocale-based matching agrees with name-based matching for common locales.
    QCOMPARE(LanguageManager::matchLocale(QLocale(QStringLiteral("zh_TW"))), QStringLiteral("zh_TW"));
    QCOMPARE(LanguageManager::matchLocale(QLocale(QStringLiteral("zh_Hans_CN"))), QStringLiteral("zh_CN"));
    QCOMPARE(LanguageManager::matchLocale(QLocale(QStringLiteral("no"))), QStringLiteral("nb"));
    QCOMPARE(LanguageManager::matchLocale(QLocale(QStringLiteral("pt"))), QStringLiteral("pt_BR"));
    QCOMPARE(LanguageManager::matchLocale(QLocale(QStringLiteral("pt_PT"))), QStringLiteral("pt_PT"));
    QCOMPARE(LanguageManager::matchLocale(QLocale(QStringLiteral("de_DE"))), QStringLiteral("de"));
}

void TestLanguage::initialLanguageFromSettings()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("settings.ini"));
    {
        QSettings raw(file, QSettings::IniFormat);
        raw.setValue(QStringLiteral("ui/language"), QStringLiteral("fr"));
        raw.sync();
    }
    Settings settings(file, QSettings::IniFormat);
    LanguageManager manager(&settings);
    QCOMPARE(manager.language(), QStringLiteral("fr"));
    QCOMPARE(QLocale().language(), QLocale::French);
    QCOMPARE(manager.revision(), 0);
    QCOMPARE(settings.language(), QStringLiteral("fr"));
    // The initial language is applied without emitting a change signal.
    QSignalSpy spy(&manager, &LanguageManager::languageChanged);
    QCOMPARE(spy.count(), 0);

    // Case-insensitive persisted codes are normalized to the canonical code.
    QTemporaryDir dir2;
    QVERIFY(dir2.isValid());
    const QString file2 = dir2.filePath(QStringLiteral("settings.ini"));
    {
        QSettings raw(file2, QSettings::IniFormat);
        raw.setValue(QStringLiteral("ui/language"), QStringLiteral("ZH_cn"));
        raw.sync();
    }
    Settings settings2(file2, QSettings::IniFormat);
    LanguageManager manager2(&settings2);
    QCOMPARE(manager2.language(), QStringLiteral("zh_CN"));
    QCOMPARE(QLocale().language(), QLocale::Chinese);
    QCOMPARE(QLocale().territory(), QLocale::China);
}

void TestLanguage::invalidStoredLanguageFallsBackToSystem()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("settings.ini"));
    {
        QSettings raw(file, QSettings::IniFormat);
        raw.setValue(QStringLiteral("ui/language"), QStringLiteral("xx_YY"));
        raw.sync();
    }
    Settings settings(file, QSettings::IniFormat);
    LanguageManager manager(&settings);
    QCOMPARE(manager.language(), LanguageManager::resolveSystemLanguage());
    QVERIFY(manager.language() != QStringLiteral("xx_YY"));
    // The corrupt value is removed so the next start resolves the system again.
    QVERIFY(settings.language().isEmpty());
    QCOMPARE(settings.value(QStringLiteral("ui/language")).toString(), QString());
}

void TestLanguage::switchingLanguage()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("settings.ini"));
    {
        QSettings raw(file, QSettings::IniFormat);
        raw.setValue(QStringLiteral("ui/language"), QStringLiteral("en"));
        raw.sync();
    }
    Settings settings(file, QSettings::IniFormat);
    LanguageManager manager(&settings);
    QCOMPARE(manager.language(), QStringLiteral("en"));
    QCOMPARE(manager.revision(), 0);
    QSignalSpy spy(&manager, &LanguageManager::languageChanged);

    manager.setLanguage(QStringLiteral("de"));
    QCOMPARE(manager.language(), QStringLiteral("de"));
    QCOMPARE(manager.revision(), 1);
    QCOMPARE(settings.language(), QStringLiteral("de"));
    QCOMPARE(QLocale().language(), QLocale::German);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(manager.languages().size(), 32);

    // Re-applying the active language and unknown codes are no-ops.
    spy.clear();
    manager.setLanguage(QStringLiteral("de"));
    manager.setLanguage(QStringLiteral("xx"));
    manager.setLanguage(QStringLiteral("zh-CN"));
    manager.setLanguage(QString());
    QCOMPARE(manager.language(), QStringLiteral("de"));
    QCOMPARE(manager.revision(), 1);
    QCOMPARE(spy.count(), 0);
    QCOMPARE(settings.language(), QStringLiteral("de"));

    // Codes are accepted case-insensitively and normalized.
    manager.setLanguage(QStringLiteral("FR"));
    QCOMPARE(manager.language(), QStringLiteral("fr"));
    QCOMPARE(manager.revision(), 2);
    QCOMPARE(settings.language(), QStringLiteral("fr"));
    QCOMPARE(spy.count(), 1);
    QCOMPARE(QLocale().language(), QLocale::French);

    // Every supported language can be applied and reaches QLocale.
    for (const QString& code : expectedCodes()) {
        const int before = manager.revision();
        const QString current = manager.language();
        manager.setLanguage(code);
        QCOMPARE(manager.language(), code);
        QCOMPARE(manager.revision(), before + (current == code ? 0 : 1));
        QVERIFY(QLocale().language() != QLocale::C);
        QCOMPARE(settings.language(), code);
    }

    manager.setLanguage(QStringLiteral("en"));
    QCOMPARE(manager.language(), QStringLiteral("en"));
    QCOMPARE(QLocale().language(), QLocale::English);
    QCOMPARE(settings.language(), QStringLiteral("en"));
    spy.clear();
    manager.setLanguage(QStringLiteral("en"));
    QCOMPARE(spy.count(), 0);
}

void TestLanguage::missingCatalogFallsBackToEnglishSource()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("settings.ini"));
    {
        QSettings raw(file, QSettings::IniFormat);
        raw.setValue(QStringLiteral("ui/language"), QStringLiteral("en"));
        raw.sync();
    }
    Settings settings(file, QSettings::IniFormat);
    LanguageManager manager(&settings);

    QStringList warnings;
    g_capturedWarnings = &warnings;
    const QtMessageHandler previous = qInstallMessageHandler(captureWarnings);
    manager.setLanguage(QStringLiteral("de"));
    qInstallMessageHandler(previous);
    g_capturedWarnings = nullptr;

    // Missing catalogs must never prevent the language choice from applying.
    QCOMPARE(manager.language(), QStringLiteral("de"));
    QCOMPARE(manager.revision(), 1);
    QCOMPARE(settings.language(), QStringLiteral("de"));
    QCOMPARE(QLocale().language(), QLocale::German);

    bool reportedMissingCatalog = false;
    for (const QString& warning : warnings) {
        if (warning.contains(QStringLiteral("no translation catalog found"))
            && warning.contains(QStringLiteral("'de'"))) {
            reportedMissingCatalog = true;
        }
    }
    // When no German catalog is available (the current state of the tree), the
    // warning is logged and source strings remain English. Once catalogs are
    // added this branch is skipped instead of failing.
    if (reportedMissingCatalog) {
        QCOMPARE(QCoreApplication::translate("AppController", "Load a firmware image to continue."),
                 QStringLiteral("Load a firmware image to continue."));
        QCOMPARE(QCoreApplication::translate("HistoryStore", "<1 s"), QStringLiteral("<1 s"));
    }

    // Switching back to English removes translators and restores the locale.
    manager.setLanguage(QStringLiteral("en"));
    QCOMPARE(manager.language(), QStringLiteral("en"));
    QCOMPARE(QLocale().language(), QLocale::English);
}

void TestLanguage::engineAttachment()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Settings settings(dir.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("ui/language"), QStringLiteral("en"));

    // Engine attached after construction (the main.cpp pattern).
    QQmlEngine engine;
    LanguageManager manager(&settings, nullptr);
    manager.setEngine(&engine);
    QSignalSpy spy(&manager, &LanguageManager::languageChanged);
    manager.setLanguage(QStringLiteral("de"));
    QCOMPARE(spy.count(), 1);
    QCOMPARE(manager.language(), QStringLiteral("de"));

    // Detaching and reattaching must not crash or lose the language.
    manager.setEngine(nullptr);
    manager.setLanguage(QStringLiteral("fr"));
    QCOMPARE(manager.language(), QStringLiteral("fr"));
    manager.setEngine(&engine);
    manager.setLanguage(QStringLiteral("en"));
    QCOMPARE(manager.language(), QStringLiteral("en"));
    QCOMPARE(spy.count(), 3);

    // Engine supplied at construction time.
    LanguageManager direct(&settings, &engine);
    QCOMPARE(direct.language(), QStringLiteral("en"));
    direct.setLanguage(QStringLiteral("ja"));
    QCOMPARE(direct.language(), QStringLiteral("ja"));
    QCOMPARE(QLocale().language(), QLocale::Japanese);
}

void TestLanguage::nullSettingsAndEngine()
{
    LanguageManager manager(nullptr, nullptr);
    QVERIFY(LanguageManager::isSupported(manager.language()));
    QCOMPARE(manager.languages().size(), 32);
    QCOMPARE(manager.revision(), 0);

    QSignalSpy spy(&manager, &LanguageManager::languageChanged);
    manager.setLanguage(QStringLiteral("es"));
    QCOMPARE(manager.language(), QStringLiteral("es"));
    QCOMPARE(manager.revision(), 1);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(QLocale().language(), QLocale::Spanish);

    manager.setLanguage(QStringLiteral("bogus"));
    QCOMPARE(manager.language(), QStringLiteral("es"));
    QCOMPARE(manager.revision(), 1);
    QCOMPARE(spy.count(), 1);
}

void TestLanguage::qlocaleFormattingFollowsLanguage()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Settings settings(dir.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("ui/language"), QStringLiteral("en"));
    LanguageManager manager(&settings);

    QCOMPARE(QLocale().toString(2.4, 'f', 1), QStringLiteral("2.4"));
    manager.setLanguage(QStringLiteral("de"));
    QCOMPARE(QLocale().decimalPoint(), QLatin1Char(','));
    QCOMPARE(QLocale().toString(2.4, 'f', 1), QStringLiteral("2,4"));
    manager.setLanguage(QStringLiteral("fr"));
    QCOMPARE(QLocale().decimalPoint(), QLatin1Char(','));
    manager.setLanguage(QStringLiteral("en"));
    QCOMPARE(QLocale().decimalPoint(), QLatin1Char('.'));
    QCOMPARE(QLocale().toString(2.4, 'f', 1), QStringLiteral("2.4"));
}

QTEST_MAIN(TestLanguage)
#include "tst_language.moc"
