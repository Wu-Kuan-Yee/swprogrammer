// SPDX-License-Identifier: MIT
#include "app/settings.h"
#include "app/thememanager.h"

#include <QColor>
#include <QGuiApplication>
#include <QSettings>
#include <QSignalSpy>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QtTest>

#include <cmath>

namespace {

QString hex(const QColor& color)
{
    return color.name(QColor::HexRgb).toUpper();
}

double linearChannel(double value)
{
    return value <= 0.03928 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
}

double luminance(const QColor& color)
{
    return 0.2126 * linearChannel(color.redF()) + 0.7152 * linearChannel(color.greenF())
        + 0.0722 * linearChannel(color.blueF());
}

double contrastRatio(const QColor& foreground, const QColor& background)
{
    const double a = luminance(foreground);
    const double b = luminance(background);
    const double lighter = qMax(a, b);
    const double darker = qMin(a, b);
    return (lighter + 0.05) / (darker + 0.05);
}

// Restores the platform color scheme after a test that overrides it.
struct SchemeGuard {
    QStyleHints* hints = QGuiApplication::styleHints();
    Qt::ColorScheme original = hints ? hints->colorScheme() : Qt::ColorScheme::Unknown;

    ~SchemeGuard()
    {
        if (!hints)
            return;
        if (original == Qt::ColorScheme::Unknown)
            hints->unsetColorScheme();
        else
            hints->setColorScheme(original);
    }
};

// Reports whether the platform honours QStyleHints::setColorScheme (offscreen
// does not; macOS/Windows do).
bool platformHonoursSchemeOverride()
{
    SchemeGuard guard;
    if (!guard.hints)
        return false;
    guard.hints->setColorScheme(Qt::ColorScheme::Dark);
    return guard.hints->colorScheme() == Qt::ColorScheme::Dark;
}

} // namespace

class TestTheme : public QObject {
    Q_OBJECT

private slots:
    void defaults();
    void lightPaletteTokens();
    void darkPaletteTokens();
    void modeSwitching();
    void autoModeFollowsSystemScheme();
    void manualModeOverridesSystemScheme();
    void autoModeTracksExternalSchemeChange();
    void accentSelectionAndSwatches();
    void accentContrast();
    void metricsAndTypography();
    void reduceMotion();
    void persistenceRoundTrip();
    void corruptSettingsFallBackToDefaults();
    void resetDefaults();
    void worksWithoutSettingsOrGuiApplication();
};

void TestTheme::defaults()
{
    ThemeManager theme(nullptr);
    QCOMPARE(theme.mode(), QStringLiteral("auto"));
    QCOMPARE(theme.accentName(), QStringLiteral("blue"));
    QCOMPARE(theme.density(), QStringLiteral("comfortable"));
    QCOMPARE(theme.textSize(), QStringLiteral("normal"));
    QCOMPARE(theme.reduceMotion(), false);
    QCOMPARE(theme.motionDuration(), 160);
    QCOMPARE(theme.motionFast(), 90);
    QVERIFY(!theme.monoFontFamily().isEmpty());
    QCOMPARE(theme.touchTarget(), 44);
    QVERIFY(theme.effectiveMode() == QStringLiteral("light") || theme.effectiveMode() == QStringLiteral("dark"));
    QCOMPARE(theme.isDark(), theme.effectiveMode() == QStringLiteral("dark"));

    const QVariantList swatches = theme.accentSwatches();
    QCOMPARE(swatches.size(), 4);
    const QStringList expectedIds = {QStringLiteral("blue"), QStringLiteral("teal"), QStringLiteral("indigo"),
                                     QStringLiteral("amber")};
    for (int i = 0; i < expectedIds.size(); ++i) {
        const QVariantMap swatch = swatches.at(i).toMap();
        QCOMPARE(swatch.value(QStringLiteral("id")).toString(), expectedIds.at(i));
        QVERIFY(swatch.value(QStringLiteral("color")).value<QColor>().isValid());
    }
}

void TestTheme::lightPaletteTokens()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    Settings settings(dir.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    ThemeManager theme(&settings);
    theme.setMode(QStringLiteral("light"));
    QCOMPARE(theme.effectiveMode(), QStringLiteral("light"));
    QVERIFY(!theme.isDark());

    // Values documented in docs/design.md.
    QCOMPARE(hex(theme.bg()), QStringLiteral("#F3F5F8"));
    QCOMPARE(hex(theme.surface()), QStringLiteral("#FFFFFF"));
    QCOMPARE(hex(theme.surfaceAlt()), QStringLiteral("#EEF2F6"));
    QCOMPARE(hex(theme.surfaceHover()), QStringLiteral("#F1F4F8"));
    QCOMPARE(hex(theme.surfaceActive()), QStringLiteral("#E9EEF5"));
    QCOMPARE(hex(theme.border()), QStringLiteral("#DCE3EB"));
    QCOMPARE(hex(theme.borderStrong()), QStringLiteral("#C5CFDB"));
    QCOMPARE(hex(theme.textPrimary()), QStringLiteral("#17212C"));
    QCOMPARE(hex(theme.textSecondary()), QStringLiteral("#566273"));
    QCOMPARE(hex(theme.textMuted()), QStringLiteral("#7C8897"));
    QCOMPARE(hex(theme.accent()), QStringLiteral("#1F5FEB"));
    QCOMPARE(hex(theme.onAccent()), QStringLiteral("#FFFFFF"));

    // Accent states are distinct and remain legible with white labels.
    QVERIFY(theme.accent() != theme.accentHover());
    QVERIFY(theme.accentHover() != theme.accentPressed());
    QVERIFY(theme.accentSoft() != theme.surface());
    QVERIFY(theme.accentText() != theme.accent());
    QVERIFY(theme.success() != theme.warning());
    QVERIFY(theme.warning() != theme.danger());
    QVERIFY(theme.successSoft() != theme.surface());
    QVERIFY(theme.overlay().alpha() > 0 && theme.overlay().alpha() < 255);
    QVERIFY(theme.shadow().alpha() > 0 && theme.shadow().alpha() < 255);
    QVERIFY(theme.logBackground() != theme.surface());
    QVERIFY(theme.logText() != theme.logBackground());
}

void TestTheme::darkPaletteTokens()
{
    ThemeManager theme(nullptr);
    theme.setMode(QStringLiteral("dark"));
    QCOMPARE(theme.effectiveMode(), QStringLiteral("dark"));
    QVERIFY(theme.isDark());

    QCOMPARE(hex(theme.bg()), QStringLiteral("#0E1319"));
    QCOMPARE(hex(theme.surface()), QStringLiteral("#151C25"));
    QCOMPARE(hex(theme.surfaceAlt()), QStringLiteral("#1B2430"));
    QCOMPARE(hex(theme.surfaceHover()), QStringLiteral("#202B39"));
    QCOMPARE(hex(theme.surfaceActive()), QStringLiteral("#263344"));
    QCOMPARE(hex(theme.border()), QStringLiteral("#2A3544"));
    QCOMPARE(hex(theme.borderStrong()), QStringLiteral("#3C4A5E"));
    QCOMPARE(hex(theme.textPrimary()), QStringLiteral("#EDF2F8"));
    QCOMPARE(hex(theme.textSecondary()), QStringLiteral("#A6B2C2"));
    QCOMPARE(hex(theme.textMuted()), QStringLiteral("#7C899A"));
    QCOMPARE(hex(theme.accent()), QStringLiteral("#2F6FE4"));
    QCOMPARE(hex(theme.onAccent()), QStringLiteral("#FFFFFF"));
    QVERIFY(theme.accentSoft() != theme.surface());
    QVERIFY(theme.overlay().alpha() > 0 && theme.overlay().alpha() < 255);
    QVERIFY(theme.shadow().alpha() > 0 && theme.shadow().alpha() < 255);
}

void TestTheme::modeSwitching()
{
    ThemeManager theme(nullptr);
    QSignalSpy appearanceSpy(&theme, &ThemeManager::appearanceChanged);
    QSignalSpy paletteSpy(&theme, &ThemeManager::paletteChanged);
    QSignalSpy metricsSpy(&theme, &ThemeManager::metricsChanged);

    theme.setMode(QStringLiteral("dark"));
    QCOMPARE(theme.effectiveMode(), QStringLiteral("dark"));
    QVERIFY(theme.isDark());
    QCOMPARE(appearanceSpy.count(), 1);
    QCOMPARE(paletteSpy.count(), 1);
    QCOMPARE(metricsSpy.count(), 0);

    // Re-applying the current mode and unknown modes are no-ops.
    theme.setMode(QStringLiteral("dark"));
    theme.setMode(QStringLiteral("neon"));
    theme.setMode(QString());
    QCOMPARE(appearanceSpy.count(), 1);
    QCOMPARE(paletteSpy.count(), 1);

    theme.setMode(QStringLiteral("light"));
    QCOMPARE(theme.effectiveMode(), QStringLiteral("light"));
    QVERIFY(!theme.isDark());
    QCOMPARE(appearanceSpy.count(), 2);
    QCOMPARE(paletteSpy.count(), 2);

    // Auto resolves to a concrete mode and stays internally consistent.
    theme.setMode(QStringLiteral("auto"));
    QCOMPARE(theme.mode(), QStringLiteral("auto"));
    QCOMPARE(theme.effectiveMode(), theme.isDark() ? QStringLiteral("dark") : QStringLiteral("light"));
    const QString expectedBg = theme.isDark() ? QStringLiteral("#0E1319") : QStringLiteral("#F3F5F8");
    QCOMPARE(hex(theme.bg()), expectedBg);
    QCOMPARE(appearanceSpy.count(), 3);
    QCOMPARE(paletteSpy.count(), 3);
}

void TestTheme::autoModeFollowsSystemScheme()
{
    SchemeGuard guard;
    QVERIFY(guard.hints);
    const Qt::ColorScheme systemScheme = guard.original;

    ThemeManager theme(nullptr);
    QCOMPARE(theme.mode(), QStringLiteral("auto"));
    // Constructing in Auto mode must not leave a forced override behind.
    QCOMPARE(guard.hints->colorScheme(), systemScheme);
    QCOMPARE(theme.isDark(), systemScheme == Qt::ColorScheme::Dark);

    if (systemScheme != Qt::ColorScheme::Unknown) {
        QSignalSpy paletteSpy(&theme, &ThemeManager::paletteChanged);
        theme.setMode(QStringLiteral("dark"));
        QCOMPARE(guard.hints->colorScheme(), Qt::ColorScheme::Dark);
        QVERIFY(theme.isDark());
        theme.setMode(QStringLiteral("light"));
        QCOMPARE(guard.hints->colorScheme(), Qt::ColorScheme::Light);
        QVERIFY(!theme.isDark());
        theme.setMode(QStringLiteral("auto"));
        QCOMPARE(guard.hints->colorScheme(), systemScheme);
        QCOMPARE(theme.isDark(), systemScheme == Qt::ColorScheme::Dark);
        QVERIFY(paletteSpy.count() >= 3);
    }
}

void TestTheme::manualModeOverridesSystemScheme()
{
    SchemeGuard guard;
    QVERIFY(guard.hints);
    ThemeManager theme(nullptr);

    theme.setMode(QStringLiteral("dark"));
    if (guard.hints->colorScheme() != Qt::ColorScheme::Unknown)
        QCOMPARE(guard.hints->colorScheme(), Qt::ColorScheme::Dark);
    theme.setMode(QStringLiteral("light"));
    if (guard.hints->colorScheme() != Qt::ColorScheme::Unknown)
        QCOMPARE(guard.hints->colorScheme(), Qt::ColorScheme::Light);

    // In a manual mode an external scheme change must not flip the palette.
    if (platformHonoursSchemeOverride()) {
        theme.setMode(QStringLiteral("dark"));
        QVERIFY(theme.isDark());
        guard.hints->setColorScheme(Qt::ColorScheme::Light);
        QTRY_VERIFY(!theme.isDark());
        theme.setMode(QStringLiteral("dark"));
        guard.hints->setColorScheme(Qt::ColorScheme::Light);
        QTest::qWait(30);
        QVERIFY(theme.isDark());
        QCOMPARE(theme.effectiveMode(), QStringLiteral("dark"));
    }
}

void TestTheme::autoModeTracksExternalSchemeChange()
{
    SchemeGuard guard;
    QVERIFY(guard.hints);
    ThemeManager theme(nullptr);
    QCOMPARE(theme.mode(), QStringLiteral("auto"));
    QSignalSpy paletteSpy(&theme, &ThemeManager::paletteChanged);

    guard.hints->setColorScheme(Qt::ColorScheme::Dark);
    const bool honours = guard.hints->colorScheme() == Qt::ColorScheme::Dark;
    if (honours) {
        QTRY_VERIFY(theme.isDark());
        QCOMPARE(theme.effectiveMode(), QStringLiteral("dark"));
        QCOMPARE(hex(theme.bg()), QStringLiteral("#0E1319"));
        QVERIFY(paletteSpy.count() >= 1);
    }

    guard.hints->setColorScheme(Qt::ColorScheme::Light);
    const bool honoursLight = guard.hints->colorScheme() == Qt::ColorScheme::Light;
    if (honoursLight) {
        QTRY_VERIFY(!theme.isDark());
        QCOMPARE(theme.effectiveMode(), QStringLiteral("light"));
        QCOMPARE(hex(theme.bg()), QStringLiteral("#F3F5F8"));
    }

    // Returning control to the platform restores the system scheme and the
    // palette follows it.
    guard.hints->unsetColorScheme();
    QTRY_COMPARE(theme.isDark(), guard.hints->colorScheme() == Qt::ColorScheme::Dark);
    if (honours && honoursLight)
        QVERIFY(paletteSpy.count() >= 2);
}

void TestTheme::accentSelectionAndSwatches()
{
    ThemeManager theme(nullptr);
    QSignalSpy appearanceSpy(&theme, &ThemeManager::appearanceChanged);
    QSignalSpy paletteSpy(&theme, &ThemeManager::paletteChanged);

    struct Expected {
        const char* id;
        const char* light;
        const char* dark;
    };
    const Expected accents[] = {
        {"blue", "#1F5FEB", "#2F6FE4"},
        {"teal", "#0F7B78", "#0E7F7C"},
        {"indigo", "#4A4FD8", "#4B50D6"},
        {"amber", "#A85B00", "#A35A05"},
    };

    for (const Expected& accent : accents) {
        const QString id = QString::fromLatin1(accent.id);
        theme.setMode(QStringLiteral("light"));
        theme.setAccentName(id);
        QCOMPARE(theme.accentName(), id);
        QCOMPARE(hex(theme.accent()), QString::fromLatin1(accent.light).toUpper());

        theme.setMode(QStringLiteral("dark"));
        QCOMPARE(hex(theme.accent()), QString::fromLatin1(accent.dark).toUpper());

        const QVariantList swatches = theme.accentSwatches();
        QCOMPARE(swatches.size(), 4);
        for (const QVariant& value : swatches) {
            const QVariantMap swatch = value.toMap();
            if (swatch.value(QStringLiteral("id")).toString() == id) {
                QCOMPARE(hex(swatch.value(QStringLiteral("color")).value<QColor>()),
                         QString::fromLatin1(accent.dark).toUpper());
            }
        }
    }

    const int appearanceBefore = appearanceSpy.count();
    const int paletteBefore = paletteSpy.count();
    theme.setAccentName(QStringLiteral("chartreuse"));
    theme.setAccentName(QString());
    QCOMPARE(theme.accentName(), QStringLiteral("amber"));
    QCOMPARE(appearanceSpy.count(), appearanceBefore);
    QCOMPARE(paletteSpy.count(), paletteBefore);

    theme.setAccentName(QStringLiteral("teal"));
    QCOMPARE(appearanceSpy.count(), appearanceBefore + 1);
    QCOMPARE(paletteSpy.count(), paletteBefore + 1);
}

void TestTheme::accentContrast()
{
    ThemeManager theme(nullptr);
    QVERIFY(theme.accentName() == QStringLiteral("blue"));
    for (const QString& mode : {QStringLiteral("light"), QStringLiteral("dark")}) {
        theme.setMode(mode);
        for (const QString& accent : Settings::appearanceAccents()) {
            theme.setAccentName(accent);
            const QString label = mode + QLatin1Char('/') + accent;

            QVERIFY2(contrastRatio(theme.accent(), theme.onAccent()) >= 4.5,
                     qPrintable(label + QStringLiteral(" accent/onAccent")));
            QVERIFY2(contrastRatio(theme.accentHover(), theme.onAccent()) >= 4.5,
                     qPrintable(label + QStringLiteral(" accentHover/onAccent")));
            QVERIFY2(contrastRatio(theme.accentPressed(), theme.onAccent()) >= 4.5,
                     qPrintable(label + QStringLiteral(" accentPressed/onAccent")));
            QVERIFY2(contrastRatio(theme.accentText(), theme.surface()) >= 4.5,
                     qPrintable(label + QStringLiteral(" accentText/surface")));
            QVERIFY2(contrastRatio(theme.accentText(), theme.surfaceAlt()) >= 4.5,
                     qPrintable(label + QStringLiteral(" accentText/surfaceAlt")));
            QVERIFY2(contrastRatio(theme.accentText(), theme.accentSoft()) >= 4.5,
                     qPrintable(label + QStringLiteral(" accentText/accentSoft")));
            QVERIFY2(contrastRatio(theme.focusRing(), theme.bg()) >= 4.5,
                     qPrintable(label + QStringLiteral(" focusRing/bg")));
        }

        QVERIFY2(contrastRatio(theme.textPrimary(), theme.bg()) >= 7.0,
                 qPrintable(mode + QStringLiteral(" textPrimary/bg")));
        QVERIFY2(contrastRatio(theme.textPrimary(), theme.surface()) >= 7.0,
                 qPrintable(mode + QStringLiteral(" textPrimary/surface")));
        QVERIFY2(contrastRatio(theme.textSecondary(), theme.surface()) >= 4.5,
                 qPrintable(mode + QStringLiteral(" textSecondary/surface")));
        QVERIFY2(contrastRatio(theme.textSecondary(), theme.bg()) >= 4.5,
                 qPrintable(mode + QStringLiteral(" textSecondary/bg")));
        QVERIFY2(contrastRatio(theme.textMuted(), theme.surface()) >= 3.0,
                 qPrintable(mode + QStringLiteral(" textMuted/surface")));
        QVERIFY2(contrastRatio(theme.textMuted(), theme.bg()) >= 3.0,
                 qPrintable(mode + QStringLiteral(" textMuted/bg")));

        QVERIFY2(contrastRatio(theme.success(), theme.surface()) >= 4.5,
                 qPrintable(mode + QStringLiteral(" success/surface")));
        QVERIFY2(contrastRatio(theme.warning(), theme.surface()) >= 4.5,
                 qPrintable(mode + QStringLiteral(" warning/surface")));
        QVERIFY2(contrastRatio(theme.danger(), theme.surface()) >= 4.5,
                 qPrintable(mode + QStringLiteral(" danger/surface")));
        QVERIFY2(contrastRatio(theme.success(), theme.successSoft()) >= 4.5,
                 qPrintable(mode + QStringLiteral(" success/successSoft")));
        QVERIFY2(contrastRatio(theme.warning(), theme.warningSoft()) >= 4.5,
                 qPrintable(mode + QStringLiteral(" warning/warningSoft")));
        QVERIFY2(contrastRatio(theme.danger(), theme.dangerSoft()) >= 4.5,
                 qPrintable(mode + QStringLiteral(" danger/dangerSoft")));

        QVERIFY2(contrastRatio(theme.logText(), theme.logBackground()) >= 7.0,
                 qPrintable(mode + QStringLiteral(" logText/logBackground")));
        QVERIFY2(contrastRatio(theme.logMuted(), theme.logBackground()) >= 4.5,
                 qPrintable(mode + QStringLiteral(" logMuted/logBackground")));
    }
}

void TestTheme::metricsAndTypography()
{
    ThemeManager theme(nullptr);
    QSignalSpy appearanceSpy(&theme, &ThemeManager::appearanceChanged);
    QSignalSpy metricsSpy(&theme, &ThemeManager::metricsChanged);
    QSignalSpy paletteSpy(&theme, &ThemeManager::paletteChanged);

    // Comfortable / normal defaults from docs/design.md.
    QCOMPARE(theme.spaceXs(), 4);
    QCOMPARE(theme.spaceSm(), 8);
    QCOMPARE(theme.spaceMd(), 12);
    QCOMPARE(theme.spaceLg(), 16);
    QCOMPARE(theme.spaceXl(), 24);
    QCOMPARE(theme.space2xl(), 32);
    QCOMPARE(theme.pagePadding(), 28);
    QCOMPARE(theme.cardPadding(), 20);
    QCOMPARE(theme.sectionGap(), 16);
    QCOMPARE(theme.controlHeight(), 40);
    QCOMPARE(theme.buttonHeight(), 44);
    QCOMPARE(theme.inputHeight(), 40);
    QCOMPARE(theme.touchTarget(), 44);
    QCOMPARE(theme.rowMinHeight(), 48);
    QCOMPARE(theme.iconSm(), 16);
    QCOMPARE(theme.iconMd(), 20);
    QCOMPARE(theme.iconLg(), 24);
    QCOMPARE(theme.iconXl(), 32);
    QCOMPARE(theme.radiusSm(), 6);
    QCOMPARE(theme.radiusMd(), 10);
    QCOMPARE(theme.radiusLg(), 14);
    QCOMPARE(theme.radiusPill(), 999);
    QCOMPARE(theme.fontDisplay(), 30);
    QCOMPARE(theme.fontTitle(), 24);
    QCOMPARE(theme.fontSection(), 16);
    QCOMPARE(theme.fontBody(), 14);
    QCOMPARE(theme.fontButton(), 14);
    QCOMPARE(theme.fontSmall(), 13);
    QCOMPARE(theme.fontCaption(), 12);
    QCOMPARE(theme.fontMono(), 13);

    theme.setDensity(QStringLiteral("compact"));
    QCOMPARE(theme.density(), QStringLiteral("compact"));
    QCOMPARE(theme.pagePadding(), 20);
    QCOMPARE(theme.cardPadding(), 16);
    QCOMPARE(theme.sectionGap(), 12);
    QCOMPARE(theme.controlHeight(), 36);
    QCOMPARE(theme.buttonHeight(), 38);
    QCOMPARE(theme.inputHeight(), 36);
    QCOMPARE(theme.touchTarget(), 44);
    QCOMPARE(theme.rowMinHeight(), 42);
    QCOMPARE(theme.spaceLg(), 16);
    QCOMPARE(theme.iconLg(), 24);
    QCOMPARE(theme.radiusMd(), 10);
    QCOMPARE(appearanceSpy.count(), 1);
    QCOMPARE(metricsSpy.count(), 1);
    QCOMPARE(paletteSpy.count(), 0);

    theme.setTextSize(QStringLiteral("large"));
    QCOMPARE(theme.textSize(), QStringLiteral("large"));
    QCOMPARE(theme.fontDisplay(), 34);
    QCOMPARE(theme.fontTitle(), 28);
    QCOMPARE(theme.fontSection(), 18);
    QCOMPARE(theme.fontBody(), 16);
    QCOMPARE(theme.fontButton(), 16);
    QCOMPARE(theme.fontSmall(), 15);
    QCOMPARE(theme.fontCaption(), 14);
    QCOMPARE(theme.fontMono(), 15);
    // Density tokens are independent of text size.
    QCOMPARE(theme.pagePadding(), 20);
    QCOMPARE(appearanceSpy.count(), 2);
    QCOMPARE(metricsSpy.count(), 2);

    theme.setDensity(QStringLiteral("tiny"));
    theme.setTextSize(QStringLiteral("huge"));
    QCOMPARE(theme.density(), QStringLiteral("compact"));
    QCOMPARE(theme.textSize(), QStringLiteral("large"));
    QCOMPARE(appearanceSpy.count(), 2);
    QCOMPARE(metricsSpy.count(), 2);
}

void TestTheme::reduceMotion()
{
    ThemeManager theme(nullptr);
    QSignalSpy appearanceSpy(&theme, &ThemeManager::appearanceChanged);
    QSignalSpy metricsSpy(&theme, &ThemeManager::metricsChanged);

    QCOMPARE(theme.reduceMotion(), false);
    QCOMPARE(theme.motionDuration(), 160);
    QCOMPARE(theme.motionFast(), 90);

    theme.setReduceMotion(true);
    QCOMPARE(theme.reduceMotion(), true);
    QCOMPARE(theme.motionDuration(), 0);
    QCOMPARE(theme.motionFast(), 0);
    QCOMPARE(appearanceSpy.count(), 1);
    QCOMPARE(metricsSpy.count(), 1);

    theme.setReduceMotion(true);
    QCOMPARE(appearanceSpy.count(), 1);

    theme.setReduceMotion(false);
    QCOMPARE(theme.motionDuration(), 160);
    QCOMPARE(theme.motionFast(), 90);
    QCOMPARE(appearanceSpy.count(), 2);
    QCOMPARE(metricsSpy.count(), 2);
}

void TestTheme::persistenceRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("settings.ini"));

    {
        Settings settings(file, QSettings::IniFormat);
        ThemeManager theme(&settings);
        theme.setMode(QStringLiteral("dark"));
        theme.setAccentName(QStringLiteral("indigo"));
        theme.setDensity(QStringLiteral("compact"));
        theme.setTextSize(QStringLiteral("large"));
        theme.setReduceMotion(true);

        QCOMPARE(settings.appearanceMode(), QStringLiteral("dark"));
        QCOMPARE(settings.appearanceAccent(), QStringLiteral("indigo"));
        QCOMPARE(settings.appearanceDensity(), QStringLiteral("compact"));
        QCOMPARE(settings.appearanceTextSize(), QStringLiteral("large"));
        QCOMPARE(settings.appearanceReduceMotion(), true);
        settings.sync();

        ThemeManager restored(&settings);
        QCOMPARE(restored.mode(), QStringLiteral("dark"));
        QCOMPARE(restored.accentName(), QStringLiteral("indigo"));
        QCOMPARE(restored.density(), QStringLiteral("compact"));
        QCOMPARE(restored.textSize(), QStringLiteral("large"));
        QCOMPARE(restored.reduceMotion(), true);
        QVERIFY(restored.isDark());
        QCOMPARE(hex(restored.accent()), QStringLiteral("#4B50D6"));
        QCOMPARE(hex(restored.bg()), QStringLiteral("#0E1319"));
        QCOMPARE(restored.motionDuration(), 0);
        QCOMPARE(restored.pagePadding(), 20);
        QCOMPARE(restored.fontBody(), 16);
    }

    // A fresh process (new Settings instance) sees the same persisted values.
    {
        Settings settings(file, QSettings::IniFormat);
        ThemeManager theme(&settings);
        QCOMPARE(theme.mode(), QStringLiteral("dark"));
        QCOMPARE(theme.accentName(), QStringLiteral("indigo"));
        QCOMPARE(theme.density(), QStringLiteral("compact"));
        QCOMPARE(theme.textSize(), QStringLiteral("large"));
        QCOMPARE(theme.reduceMotion(), true);
    }
}

void TestTheme::corruptSettingsFallBackToDefaults()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("settings.ini"));
    {
        QSettings raw(file, QSettings::IniFormat);
        raw.setValue(QStringLiteral("appearance/mode"), QStringLiteral("neon"));
        raw.setValue(QStringLiteral("appearance/accent"), 42);
        raw.setValue(QStringLiteral("appearance/density"), QStringLiteral("tiny"));
        raw.setValue(QStringLiteral("appearance/textSize"), QStringLiteral("huge"));
        raw.setValue(QStringLiteral("appearance/reduceMotion"), QStringLiteral("sometimes"));
        raw.sync();
    }
    Settings settings(file, QSettings::IniFormat);
    ThemeManager theme(&settings);
    QCOMPARE(theme.mode(), QStringLiteral("auto"));
    QCOMPARE(theme.accentName(), QStringLiteral("blue"));
    QCOMPARE(theme.density(), QStringLiteral("comfortable"));
    QCOMPARE(theme.textSize(), QStringLiteral("normal"));
    QCOMPARE(theme.reduceMotion(), false);

    // Setting a default over a corrupt value cleans up the stored entry.
    theme.setMode(QStringLiteral("auto"));
    theme.setAccentName(QStringLiteral("blue"));
    settings.sync();
    {
        QSettings raw(file, QSettings::IniFormat);
        QCOMPARE(raw.value(QStringLiteral("appearance/mode")).toString(), QStringLiteral("auto"));
        QCOMPARE(raw.value(QStringLiteral("appearance/accent")).toString(), QStringLiteral("blue"));
    }
}

void TestTheme::resetDefaults()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("settings.ini"));
    Settings settings(file, QSettings::IniFormat);
    ThemeManager theme(&settings);
    theme.setMode(QStringLiteral("dark"));
    theme.setAccentName(QStringLiteral("amber"));
    theme.setDensity(QStringLiteral("compact"));
    theme.setTextSize(QStringLiteral("large"));
    theme.setReduceMotion(true);
    settings.sync();

    QSignalSpy appearanceSpy(&theme, &ThemeManager::appearanceChanged);
    QSignalSpy paletteSpy(&theme, &ThemeManager::paletteChanged);
    QSignalSpy metricsSpy(&theme, &ThemeManager::metricsChanged);

    theme.resetDefaults();
    QCOMPARE(theme.mode(), QStringLiteral("auto"));
    QCOMPARE(theme.accentName(), QStringLiteral("blue"));
    QCOMPARE(theme.density(), QStringLiteral("comfortable"));
    QCOMPARE(theme.textSize(), QStringLiteral("normal"));
    QCOMPARE(theme.reduceMotion(), false);
    QCOMPARE(theme.motionDuration(), 160);
    QCOMPARE(theme.pagePadding(), 28);
    QCOMPARE(theme.fontBody(), 14);
    QCOMPARE(theme.effectiveMode(), theme.isDark() ? QStringLiteral("dark") : QStringLiteral("light"));
    QCOMPARE(hex(theme.accent()), theme.isDark() ? QStringLiteral("#2F6FE4") : QStringLiteral("#1F5FEB"));
    QCOMPARE(appearanceSpy.count(), 1);
    QCOMPARE(paletteSpy.count(), 1);
    QCOMPARE(metricsSpy.count(), 1);

    settings.sync();
    {
        QSettings raw(file, QSettings::IniFormat);
        QVERIFY(!raw.contains(QStringLiteral("appearance/mode")));
        QVERIFY(!raw.contains(QStringLiteral("appearance/accent")));
        QVERIFY(!raw.contains(QStringLiteral("appearance/density")));
        QVERIFY(!raw.contains(QStringLiteral("appearance/textSize")));
        QVERIFY(!raw.contains(QStringLiteral("appearance/reduceMotion")));
    }
    ThemeManager fresh(&settings);
    QCOMPARE(fresh.mode(), QStringLiteral("auto"));
    QCOMPARE(fresh.accentName(), QStringLiteral("blue"));
    QCOMPARE(fresh.density(), QStringLiteral("comfortable"));
    QCOMPARE(fresh.textSize(), QStringLiteral("normal"));
    QCOMPARE(fresh.reduceMotion(), false);
}

void TestTheme::worksWithoutSettingsOrGuiApplication()
{
    // Null settings must not crash and changes must still apply in memory.
    ThemeManager theme(nullptr);
    theme.setMode(QStringLiteral("dark"));
    theme.setAccentName(QStringLiteral("teal"));
    theme.setDensity(QStringLiteral("compact"));
    theme.setTextSize(QStringLiteral("large"));
    theme.setReduceMotion(true);
    QVERIFY(theme.isDark());
    QCOMPARE(theme.accentName(), QStringLiteral("teal"));
    QCOMPARE(theme.density(), QStringLiteral("compact"));
    QCOMPARE(theme.textSize(), QStringLiteral("large"));
    QCOMPARE(theme.motionDuration(), 0);
    theme.resetDefaults();
    QCOMPARE(theme.mode(), QStringLiteral("auto"));
    QCOMPARE(theme.accentName(), QStringLiteral("blue"));
    QVERIFY(!theme.monoFontFamily().isEmpty());
}

QTEST_MAIN(TestTheme)
#include "tst_theme.moc"
