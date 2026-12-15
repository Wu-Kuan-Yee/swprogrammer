// SPDX-License-Identifier: MIT
#include "app/thememanager.h"

#include "app/settings.h"

#include <QCoreApplication>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QStyleHints>

#include <algorithm>
#include <array>

namespace {

struct AccentColors {
    const char* id;
    QColor lightFill;
    QColor lightHover;
    QColor lightPressed;
    QColor lightSoft;
    QColor lightText;
    QColor darkFill;
    QColor darkHover;
    QColor darkPressed;
    QColor darkSoft;
    QColor darkText;
};

// Accent fills and their hover/pressed states keep at least 4.5:1 contrast
// against the white onAccent label in both modes. Light mode darkens on
// hover/press; dark mode uses darker accent steps so button labels stay
// legible instead of fading into the light label.
const std::array<AccentColors, 4> kAccents = {{
    {"blue", QColor("#1F5FEB"), QColor("#1A53D6"), QColor("#1646B8"), QColor("#E8F0FF"), QColor("#1A53D6"),
     QColor("#2F6FE4"), QColor("#2A65D6"), QColor("#2458BF"), QColor("#1A2B45"), QColor("#82B1FF")},
    {"teal", QColor("#0F7B78"), QColor("#0C6966"), QColor("#0A5856"), QColor("#E2F4F2"), QColor("#0C6966"),
     QColor("#0E7F7C"), QColor("#0C716E"), QColor("#0A6260"), QColor("#113331"), QColor("#5CD6D1")},
    {"indigo", QColor("#4A4FD8"), QColor("#3F44C4"), QColor("#3539AB"), QColor("#ECEDFC"), QColor("#3F44C4"),
     QColor("#4B50D6"), QColor("#4146C8"), QColor("#383DAF"), QColor("#212345"), QColor("#A8ACFF")},
    {"amber", QColor("#A85B00"), QColor("#8F4D00"), QColor("#774000"), QColor("#FFF2DF"), QColor("#8F4D00"),
     QColor("#A35A05"), QColor("#8F4E04"), QColor("#7C4303"), QColor("#352613"), QColor("#F2B45C")},
}};

struct Palette {
    QColor bg;
    QColor surface;
    QColor surfaceAlt;
    QColor surfaceHover;
    QColor surfaceActive;
    QColor border;
    QColor borderStrong;
    QColor textPrimary;
    QColor textSecondary;
    QColor textMuted;
    QColor accent;
    QColor accentHover;
    QColor accentPressed;
    QColor onAccent;
    QColor accentSoft;
    QColor accentText;
    QColor success;
    QColor successSoft;
    QColor warning;
    QColor warningSoft;
    QColor danger;
    QColor dangerSoft;
    QColor focusRing;
    QColor logBackground;
    QColor logText;
    QColor logMuted;
    QColor overlay;
    QColor shadow;
};

Palette makePalette(bool dark, const QString& accentName)
{
    const AccentColors* accent = &kAccents.front();
    for (const AccentColors& candidate : kAccents) {
        if (accentName == QLatin1String(candidate.id)) {
            accent = &candidate;
            break;
        }
    }

    Palette p;
    if (dark) {
        p.bg = QColor("#0E1319");
        p.surface = QColor("#151C25");
        p.surfaceAlt = QColor("#1B2430");
        p.surfaceHover = QColor("#202B39");
        p.surfaceActive = QColor("#263344");
        p.border = QColor("#2A3544");
        p.borderStrong = QColor("#3C4A5E");
        p.textPrimary = QColor("#EDF2F8");
        p.textSecondary = QColor("#A6B2C2");
        p.textMuted = QColor("#7C899A");
        p.accent = accent->darkFill;
        p.accentHover = accent->darkHover;
        p.accentPressed = accent->darkPressed;
        p.onAccent = QColor("#FFFFFF");
        p.accentSoft = accent->darkSoft;
        p.accentText = accent->darkText;
        p.success = QColor("#4FC080");
        p.successSoft = QColor("#143326");
        p.warning = QColor("#F0B35A");
        p.warningSoft = QColor("#3A2A14");
        p.danger = QColor("#F0685E");
        p.dangerSoft = QColor("#3B1F1D");
        p.logBackground = QColor("#0A0F15");
        p.logText = QColor("#DDE6F0");
        p.logMuted = QColor("#7F8DA0");
        p.overlay = QColor(0, 0, 0, 158);
        p.shadow = QColor(0, 0, 0, 115);
    } else {
        p.bg = QColor("#F3F5F8");
        p.surface = QColor("#FFFFFF");
        p.surfaceAlt = QColor("#EEF2F6");
        p.surfaceHover = QColor("#F1F4F8");
        p.surfaceActive = QColor("#E9EEF5");
        p.border = QColor("#DCE3EB");
        p.borderStrong = QColor("#C5CFDB");
        p.textPrimary = QColor("#17212C");
        p.textSecondary = QColor("#566273");
        p.textMuted = QColor("#5F6B7A");
        p.accent = accent->lightFill;
        p.accentHover = accent->lightHover;
        p.accentPressed = accent->lightPressed;
        p.onAccent = QColor("#FFFFFF");
        p.accentSoft = accent->lightSoft;
        p.accentText = accent->lightText;
        p.success = QColor("#157F46");
        p.successSoft = QColor("#E8F6EE");
        p.warning = QColor("#9A5B06");
        p.warningSoft = QColor("#FFF1DB");
        p.danger = QColor("#C2352B");
        p.dangerSoft = QColor("#FDEBE9");
        p.logBackground = QColor("#111820");
        p.logText = QColor("#DDE6F0");
        p.logMuted = QColor("#7F8DA0");
        p.overlay = QColor(10, 16, 24, 115);
        p.shadow = QColor(15, 23, 35, 41);
    }
    p.focusRing = dark ? accent->darkText : accent->lightFill;
    return p;
}

// Qt style hints require a QGuiApplication; unit tests and headless tools may
// construct the theme without one, in which case the defaults stay usable.
QStyleHints* guiStyleHints()
{
    if (!qobject_cast<QGuiApplication*>(QCoreApplication::instance()))
        return nullptr;
    return QGuiApplication::styleHints();
}

bool readSystemDark(QStyleHints* hints)
{
    return hints && hints->colorScheme() == Qt::ColorScheme::Dark;
}

} // namespace

class ThemeManager::Private {
public:
    Settings* settings = nullptr;
    QString mode = QStringLiteral("auto");
    QString accentName = QStringLiteral("blue");
    QString density = QStringLiteral("comfortable");
    QString textSize = QStringLiteral("normal");
    bool reduceMotion = false;
    bool systemDark = false;
    bool applyingSystemScheme = false;
    QString monoFontFamily;
    Palette palette;
};

ThemeManager::ThemeManager(Settings* settings, QObject* parent)
    : QObject(parent)
    , d(new Private)
{
    d->settings = settings;

    if (settings) {
        d->mode = settings->appearanceMode();
        d->accentName = settings->appearanceAccent();
        d->density = settings->appearanceDensity();
        d->textSize = settings->appearanceTextSize();
        d->reduceMotion = settings->appearanceReduceMotion();
    }
    // Defensive re-validation: Settings already falls back on corrupt values,
    // but ThemeManager must stay coherent even when constructed without one.
    if (!Settings::appearanceModes().contains(d->mode))
        d->mode = QStringLiteral("auto");
    if (!Settings::appearanceAccents().contains(d->accentName))
        d->accentName = QStringLiteral("blue");
    if (!Settings::appearanceDensities().contains(d->density))
        d->density = QStringLiteral("comfortable");
    if (!Settings::appearanceTextSizes().contains(d->textSize))
        d->textSize = QStringLiteral("normal");

    if (settings) {
        // Write validated values back: Settings only persists when the stored
        // entry differs, so this repairs corrupt/unknown values while leaving
        // already-valid entries untouched.
        settings->setAppearanceMode(d->mode);
        settings->setAppearanceAccent(d->accentName);
        settings->setAppearanceDensity(d->density);
        settings->setAppearanceTextSize(d->textSize);
        settings->setAppearanceReduceMotion(d->reduceMotion);
    }

    if (qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        d->monoFontFamily = QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
    }
    if (d->monoFontFamily.isEmpty())
        d->monoFontFamily = QStringLiteral("monospace");

    QStyleHints* hints = guiStyleHints();
    d->systemDark = readSystemDark(hints);
    if (hints) {
        connect(hints, &QStyleHints::colorSchemeChanged, this, [this](Qt::ColorScheme scheme) {
            // Ignore echo signals caused by our own setColorScheme()/unset.
            if (d->applyingSystemScheme || d->mode != QStringLiteral("auto"))
                return;
            // An unknown scheme carries no information; keep the last state.
            if (scheme == Qt::ColorScheme::Unknown)
                return;
            const bool dark = scheme == Qt::ColorScheme::Dark;
            if (dark == d->systemDark)
                return;
            d->systemDark = dark;
            d->palette = makePalette(isDark(), d->accentName);
            emit paletteChanged();
        });
    }

    applySystemColorScheme();
    d->palette = makePalette(isDark(), d->accentName);
}

ThemeManager::~ThemeManager()
{
    delete d;
}

void ThemeManager::refreshPalette()
{
    if (d->mode == QStringLiteral("auto")) {
        QStyleHints* hints = guiStyleHints();
        if (hints) {
            const Qt::ColorScheme scheme = hints->colorScheme();
            if (scheme != Qt::ColorScheme::Unknown)
                d->systemDark = scheme == Qt::ColorScheme::Dark;
        }
    }
    d->palette = makePalette(isDark(), d->accentName);
    emit paletteChanged();
}

void ThemeManager::applySystemColorScheme()
{
    QStyleHints* hints = guiStyleHints();
    if (!hints)
        return;
    d->applyingSystemScheme = true;
    if (d->mode == QStringLiteral("light"))
        hints->setColorScheme(Qt::ColorScheme::Light);
    else if (d->mode == QStringLiteral("dark"))
        hints->setColorScheme(Qt::ColorScheme::Dark);
    else
        hints->unsetColorScheme();
    d->applyingSystemScheme = false;
}

QString ThemeManager::mode() const { return d->mode; }

void ThemeManager::setMode(const QString& value)
{
    if (!Settings::appearanceModes().contains(value) || value == d->mode)
        return;
    d->mode = value;
    if (d->settings)
        d->settings->setAppearanceMode(value);
    applySystemColorScheme();
    if (value == QStringLiteral("auto")) {
        // After dropping the override, the style hints report the real system
        // scheme; remember it so later manual switches can restore Auto.
        QStyleHints* hints = guiStyleHints();
        if (hints) {
            const Qt::ColorScheme scheme = hints->colorScheme();
            if (scheme != Qt::ColorScheme::Unknown)
                d->systemDark = scheme == Qt::ColorScheme::Dark;
        }
    }
    d->palette = makePalette(isDark(), d->accentName);
    emit appearanceChanged();
    emit paletteChanged();
}

QString ThemeManager::effectiveMode() const
{
    return isDark() ? QStringLiteral("dark") : QStringLiteral("light");
}

bool ThemeManager::isDark() const
{
    if (d->mode == QStringLiteral("dark"))
        return true;
    if (d->mode == QStringLiteral("light"))
        return false;
    return d->systemDark;
}

QString ThemeManager::accentName() const { return d->accentName; }

void ThemeManager::setAccentName(const QString& value)
{
    if (!Settings::appearanceAccents().contains(value) || value == d->accentName)
        return;
    d->accentName = value;
    if (d->settings)
        d->settings->setAppearanceAccent(value);
    d->palette = makePalette(isDark(), d->accentName);
    emit appearanceChanged();
    emit paletteChanged();
}

QVariantList ThemeManager::accentSwatches() const
{
    QVariantList result;
    const bool dark = isDark();
    for (const AccentColors& accent : kAccents) {
        QVariantMap item;
        item.insert(QStringLiteral("id"), QString::fromLatin1(accent.id));
        item.insert(QStringLiteral("color"), dark ? accent.darkFill : accent.lightFill);
        result.append(item);
    }
    return result;
}

QString ThemeManager::density() const { return d->density; }

void ThemeManager::setDensity(const QString& value)
{
    if (!Settings::appearanceDensities().contains(value) || value == d->density)
        return;
    d->density = value;
    if (d->settings)
        d->settings->setAppearanceDensity(value);
    emit appearanceChanged();
    emit metricsChanged();
}

QString ThemeManager::textSize() const { return d->textSize; }

void ThemeManager::setTextSize(const QString& value)
{
    if (!Settings::appearanceTextSizes().contains(value) || value == d->textSize)
        return;
    d->textSize = value;
    if (d->settings)
        d->settings->setAppearanceTextSize(value);
    emit appearanceChanged();
    emit metricsChanged();
}

bool ThemeManager::reduceMotion() const { return d->reduceMotion; }

void ThemeManager::setReduceMotion(bool value)
{
    if (value == d->reduceMotion)
        return;
    d->reduceMotion = value;
    if (d->settings)
        d->settings->setAppearanceReduceMotion(value);
    emit appearanceChanged();
    emit metricsChanged();
}

int ThemeManager::motionDuration() const { return d->reduceMotion ? 0 : 160; }
int ThemeManager::motionFast() const { return d->reduceMotion ? 0 : 90; }
QString ThemeManager::monoFontFamily() const { return d->monoFontFamily; }

QColor ThemeManager::bg() const { return d->palette.bg; }
QColor ThemeManager::surface() const { return d->palette.surface; }
QColor ThemeManager::surfaceAlt() const { return d->palette.surfaceAlt; }
QColor ThemeManager::surfaceHover() const { return d->palette.surfaceHover; }
QColor ThemeManager::surfaceActive() const { return d->palette.surfaceActive; }
QColor ThemeManager::border() const { return d->palette.border; }
QColor ThemeManager::borderStrong() const { return d->palette.borderStrong; }
QColor ThemeManager::textPrimary() const { return d->palette.textPrimary; }
QColor ThemeManager::textSecondary() const { return d->palette.textSecondary; }
QColor ThemeManager::textMuted() const { return d->palette.textMuted; }
QColor ThemeManager::accent() const { return d->palette.accent; }
QColor ThemeManager::accentHover() const { return d->palette.accentHover; }
QColor ThemeManager::accentPressed() const { return d->palette.accentPressed; }
QColor ThemeManager::onAccent() const { return d->palette.onAccent; }
QColor ThemeManager::accentSoft() const { return d->palette.accentSoft; }
QColor ThemeManager::accentText() const { return d->palette.accentText; }
QColor ThemeManager::success() const { return d->palette.success; }
QColor ThemeManager::successSoft() const { return d->palette.successSoft; }
QColor ThemeManager::warning() const { return d->palette.warning; }
QColor ThemeManager::warningSoft() const { return d->palette.warningSoft; }
QColor ThemeManager::danger() const { return d->palette.danger; }
QColor ThemeManager::dangerSoft() const { return d->palette.dangerSoft; }
QColor ThemeManager::focusRing() const { return d->palette.focusRing; }
QColor ThemeManager::logBackground() const { return d->palette.logBackground; }
QColor ThemeManager::logText() const { return d->palette.logText; }
QColor ThemeManager::logMuted() const { return d->palette.logMuted; }
QColor ThemeManager::overlay() const { return d->palette.overlay; }
QColor ThemeManager::shadow() const { return d->palette.shadow; }

int ThemeManager::spaceXs() const { return 4; }
int ThemeManager::spaceSm() const { return 8; }
int ThemeManager::spaceMd() const { return 12; }
int ThemeManager::spaceLg() const { return 16; }
int ThemeManager::spaceXl() const { return 24; }
int ThemeManager::space2xl() const { return 32; }
int ThemeManager::pagePadding() const { return d->density == QStringLiteral("compact") ? 20 : 28; }
int ThemeManager::cardPadding() const { return d->density == QStringLiteral("compact") ? 16 : 20; }
int ThemeManager::sectionGap() const { return d->density == QStringLiteral("compact") ? 12 : 16; }
int ThemeManager::controlHeight() const { return d->density == QStringLiteral("compact") ? 36 : 40; }
int ThemeManager::buttonHeight() const { return d->density == QStringLiteral("compact") ? 38 : 44; }
int ThemeManager::inputHeight() const { return d->density == QStringLiteral("compact") ? 36 : 40; }
int ThemeManager::touchTarget() const { return 44; }
int ThemeManager::rowMinHeight() const { return d->density == QStringLiteral("compact") ? 42 : 48; }
int ThemeManager::iconSm() const { return 16; }
int ThemeManager::iconMd() const { return 20; }
int ThemeManager::iconLg() const { return 24; }
int ThemeManager::iconXl() const { return 32; }
int ThemeManager::radiusSm() const { return 6; }
int ThemeManager::radiusMd() const { return 10; }
int ThemeManager::radiusLg() const { return 14; }
int ThemeManager::radiusPill() const { return 999; }

int ThemeManager::fontDisplay() const { return d->textSize == QStringLiteral("large") ? 34 : 30; }
int ThemeManager::fontTitle() const { return d->textSize == QStringLiteral("large") ? 28 : 24; }
int ThemeManager::fontSection() const { return d->textSize == QStringLiteral("large") ? 18 : 16; }
int ThemeManager::fontBody() const { return d->textSize == QStringLiteral("large") ? 16 : 14; }
int ThemeManager::fontButton() const { return d->textSize == QStringLiteral("large") ? 16 : 14; }
int ThemeManager::fontSmall() const { return d->textSize == QStringLiteral("large") ? 15 : 13; }
int ThemeManager::fontCaption() const { return d->textSize == QStringLiteral("large") ? 14 : 12; }
int ThemeManager::fontMono() const { return d->textSize == QStringLiteral("large") ? 15 : 13; }

void ThemeManager::resetDefaults()
{
    d->mode = QStringLiteral("auto");
    d->accentName = QStringLiteral("blue");
    d->density = QStringLiteral("comfortable");
    d->textSize = QStringLiteral("normal");
    d->reduceMotion = false;
    if (d->settings) {
        d->settings->remove(QString::fromLatin1(SettingsKeys::AppearanceMode));
        d->settings->remove(QString::fromLatin1(SettingsKeys::AppearanceAccent));
        d->settings->remove(QString::fromLatin1(SettingsKeys::AppearanceDensity));
        d->settings->remove(QString::fromLatin1(SettingsKeys::AppearanceTextSize));
        d->settings->remove(QString::fromLatin1(SettingsKeys::AppearanceReduceMotion));
    }
    applySystemColorScheme();
    if (d->mode == QStringLiteral("auto")) {
        QStyleHints* hints = guiStyleHints();
        if (hints) {
            const Qt::ColorScheme scheme = hints->colorScheme();
            if (scheme != Qt::ColorScheme::Unknown)
                d->systemDark = scheme == Qt::ColorScheme::Dark;
        }
    }
    d->palette = makePalette(isDark(), d->accentName);
    emit appearanceChanged();
    emit paletteChanged();
    emit metricsChanged();
}
