// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QObject>
#include <QString>
#include <QVariantList>

class Settings;

// Resolves appearance preferences into semantic design tokens consumed by QML
// as the `theme` context property. See docs/design.md for token intent and
// docs/qml-api.md for the binding contract.
class ThemeManager : public QObject {
    Q_OBJECT

    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY appearanceChanged)
    Q_PROPERTY(QString effectiveMode READ effectiveMode NOTIFY paletteChanged)
    Q_PROPERTY(bool isDark READ isDark NOTIFY paletteChanged)
    Q_PROPERTY(QString accentName READ accentName WRITE setAccentName NOTIFY appearanceChanged)
    Q_PROPERTY(QVariantList accentSwatches READ accentSwatches NOTIFY paletteChanged)
    Q_PROPERTY(QString density READ density WRITE setDensity NOTIFY appearanceChanged)
    Q_PROPERTY(QString textSize READ textSize WRITE setTextSize NOTIFY appearanceChanged)
    Q_PROPERTY(bool reduceMotion READ reduceMotion WRITE setReduceMotion NOTIFY appearanceChanged)
    Q_PROPERTY(int motionDuration READ motionDuration NOTIFY metricsChanged)
    Q_PROPERTY(int motionFast READ motionFast NOTIFY metricsChanged)
    Q_PROPERTY(QString monoFontFamily READ monoFontFamily NOTIFY metricsChanged)

    // Colour roles
    Q_PROPERTY(QColor bg READ bg NOTIFY paletteChanged)
    Q_PROPERTY(QColor surface READ surface NOTIFY paletteChanged)
    Q_PROPERTY(QColor surfaceAlt READ surfaceAlt NOTIFY paletteChanged)
    Q_PROPERTY(QColor surfaceHover READ surfaceHover NOTIFY paletteChanged)
    Q_PROPERTY(QColor surfaceActive READ surfaceActive NOTIFY paletteChanged)
    Q_PROPERTY(QColor border READ border NOTIFY paletteChanged)
    Q_PROPERTY(QColor borderStrong READ borderStrong NOTIFY paletteChanged)
    Q_PROPERTY(QColor textPrimary READ textPrimary NOTIFY paletteChanged)
    Q_PROPERTY(QColor textSecondary READ textSecondary NOTIFY paletteChanged)
    Q_PROPERTY(QColor textMuted READ textMuted NOTIFY paletteChanged)
    Q_PROPERTY(QColor accent READ accent NOTIFY paletteChanged)
    Q_PROPERTY(QColor accentHover READ accentHover NOTIFY paletteChanged)
    Q_PROPERTY(QColor accentPressed READ accentPressed NOTIFY paletteChanged)
    Q_PROPERTY(QColor onAccent READ onAccent NOTIFY paletteChanged)
    Q_PROPERTY(QColor accentSoft READ accentSoft NOTIFY paletteChanged)
    Q_PROPERTY(QColor accentText READ accentText NOTIFY paletteChanged)
    Q_PROPERTY(QColor success READ success NOTIFY paletteChanged)
    Q_PROPERTY(QColor successSoft READ successSoft NOTIFY paletteChanged)
    Q_PROPERTY(QColor warning READ warning NOTIFY paletteChanged)
    Q_PROPERTY(QColor warningSoft READ warningSoft NOTIFY paletteChanged)
    Q_PROPERTY(QColor danger READ danger NOTIFY paletteChanged)
    Q_PROPERTY(QColor dangerSoft READ dangerSoft NOTIFY paletteChanged)
    Q_PROPERTY(QColor focusRing READ focusRing NOTIFY paletteChanged)
    Q_PROPERTY(QColor logBackground READ logBackground NOTIFY paletteChanged)
    Q_PROPERTY(QColor logText READ logText NOTIFY paletteChanged)
    Q_PROPERTY(QColor logMuted READ logMuted NOTIFY paletteChanged)
    Q_PROPERTY(QColor overlay READ overlay NOTIFY paletteChanged)
    Q_PROPERTY(QColor shadow READ shadow NOTIFY paletteChanged)

    // Spacing and shape
    Q_PROPERTY(int spaceXs READ spaceXs NOTIFY metricsChanged)
    Q_PROPERTY(int spaceSm READ spaceSm NOTIFY metricsChanged)
    Q_PROPERTY(int spaceMd READ spaceMd NOTIFY metricsChanged)
    Q_PROPERTY(int spaceLg READ spaceLg NOTIFY metricsChanged)
    Q_PROPERTY(int spaceXl READ spaceXl NOTIFY metricsChanged)
    Q_PROPERTY(int space2xl READ space2xl NOTIFY metricsChanged)
    Q_PROPERTY(int pagePadding READ pagePadding NOTIFY metricsChanged)
    Q_PROPERTY(int cardPadding READ cardPadding NOTIFY metricsChanged)
    Q_PROPERTY(int sectionGap READ sectionGap NOTIFY metricsChanged)
    Q_PROPERTY(int controlHeight READ controlHeight NOTIFY metricsChanged)
    Q_PROPERTY(int buttonHeight READ buttonHeight NOTIFY metricsChanged)
    Q_PROPERTY(int inputHeight READ inputHeight NOTIFY metricsChanged)
    Q_PROPERTY(int touchTarget READ touchTarget NOTIFY metricsChanged)
    Q_PROPERTY(int rowMinHeight READ rowMinHeight NOTIFY metricsChanged)
    Q_PROPERTY(int iconSm READ iconSm NOTIFY metricsChanged)
    Q_PROPERTY(int iconMd READ iconMd NOTIFY metricsChanged)
    Q_PROPERTY(int iconLg READ iconLg NOTIFY metricsChanged)
    Q_PROPERTY(int iconXl READ iconXl NOTIFY metricsChanged)
    Q_PROPERTY(int radiusSm READ radiusSm NOTIFY metricsChanged)
    Q_PROPERTY(int radiusMd READ radiusMd NOTIFY metricsChanged)
    Q_PROPERTY(int radiusLg READ radiusLg NOTIFY metricsChanged)
    Q_PROPERTY(int radiusPill READ radiusPill NOTIFY metricsChanged)

    // Typography (pixel sizes)
    Q_PROPERTY(int fontDisplay READ fontDisplay NOTIFY metricsChanged)
    Q_PROPERTY(int fontTitle READ fontTitle NOTIFY metricsChanged)
    Q_PROPERTY(int fontSection READ fontSection NOTIFY metricsChanged)
    Q_PROPERTY(int fontBody READ fontBody NOTIFY metricsChanged)
    Q_PROPERTY(int fontButton READ fontButton NOTIFY metricsChanged)
    Q_PROPERTY(int fontSmall READ fontSmall NOTIFY metricsChanged)
    Q_PROPERTY(int fontCaption READ fontCaption NOTIFY metricsChanged)
    Q_PROPERTY(int fontMono READ fontMono NOTIFY metricsChanged)

public:
    explicit ThemeManager(Settings* settings, QObject* parent = nullptr);
    ~ThemeManager() override;

    QString mode() const;
    void setMode(const QString& value);
    QString effectiveMode() const;
    bool isDark() const;
    QString accentName() const;
    void setAccentName(const QString& value);
    QVariantList accentSwatches() const;
    QString density() const;
    void setDensity(const QString& value);
    QString textSize() const;
    void setTextSize(const QString& value);
    bool reduceMotion() const;
    void setReduceMotion(bool value);
    int motionDuration() const;
    int motionFast() const;
    QString monoFontFamily() const;

    QColor bg() const;
    QColor surface() const;
    QColor surfaceAlt() const;
    QColor surfaceHover() const;
    QColor surfaceActive() const;
    QColor border() const;
    QColor borderStrong() const;
    QColor textPrimary() const;
    QColor textSecondary() const;
    QColor textMuted() const;
    QColor accent() const;
    QColor accentHover() const;
    QColor accentPressed() const;
    QColor onAccent() const;
    QColor accentSoft() const;
    QColor accentText() const;
    QColor success() const;
    QColor successSoft() const;
    QColor warning() const;
    QColor warningSoft() const;
    QColor danger() const;
    QColor dangerSoft() const;
    QColor focusRing() const;
    QColor logBackground() const;
    QColor logText() const;
    QColor logMuted() const;
    QColor overlay() const;
    QColor shadow() const;

    int spaceXs() const;
    int spaceSm() const;
    int spaceMd() const;
    int spaceLg() const;
    int spaceXl() const;
    int space2xl() const;
    int pagePadding() const;
    int cardPadding() const;
    int sectionGap() const;
    int controlHeight() const;
    int buttonHeight() const;
    int inputHeight() const;
    int touchTarget() const;
    int rowMinHeight() const;
    int iconSm() const;
    int iconMd() const;
    int iconLg() const;
    int iconXl() const;
    int radiusSm() const;
    int radiusMd() const;
    int radiusLg() const;
    int radiusPill() const;

    int fontDisplay() const;
    int fontTitle() const;
    int fontSection() const;
    int fontBody() const;
    int fontButton() const;
    int fontSmall() const;
    int fontCaption() const;
    int fontMono() const;

    // Restores appearance preferences to defaults (used by resetSettings).
    Q_INVOKABLE void resetDefaults();

signals:
    void appearanceChanged();
    void paletteChanged();
    void metricsChanged();

private:
    void refreshPalette();
    void applySystemColorScheme();
    void persist(const QString& key, const QVariant& value);

    class Private;
    Private* d;
};
