// SPDX-License-Identifier: MIT
#pragma once

#include <QList>
#include <QObject>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <memory>

// Persisted setting keys. UI state, appearance, flashing defaults, and the
// OpenOCD configuration all live under one of these keys so that resetting
// settings and validating stored values stay in one place.
namespace SettingsKeys {
inline constexpr auto Language = "ui/language";
inline constexpr auto AppearanceMode = "appearance/mode";
inline constexpr auto AppearanceAccent = "appearance/accent";
inline constexpr auto AppearanceDensity = "appearance/density";
inline constexpr auto AppearanceTextSize = "appearance/textSize";
inline constexpr auto AppearanceReduceMotion = "appearance/reduceMotion";
inline constexpr auto FlashErase = "flash/erase";
inline constexpr auto FlashVerify = "flash/verify";
inline constexpr auto FlashReset = "flash/reset";
inline constexpr auto FlashBaud = "flash/baud";
inline constexpr auto OpenOcdAdapter = "openocd/adapter";
inline constexpr auto OpenOcdTarget = "openocd/target";
inline constexpr auto OpenOcdTransport = "openocd/transport";
inline constexpr auto OpenOcdExecutable = "openocd/executable";
} // namespace SettingsKeys

// Thin persistence wrapper around QSettings. The default constructor uses the
// native per-user store for the application organization/name; the explicit
// file constructor makes tests hermetic.
//
// The typed accessors below are the public surface used by the application
// layer. They validate stored values and silently fall back to documented
// defaults when a key is missing, has the wrong type, or holds an unknown
// value, so a hand-edited or partially written settings file cannot put the
// UI into an invalid state.
class Settings : public QObject {
    Q_OBJECT

public:
    explicit Settings(QObject* parent = nullptr);
    Settings(const QString& filePath, QSettings::Format format, QObject* parent = nullptr);
    ~Settings() override;

    // Raw access, kept for callers that need keys outside the known set.
    QVariant value(const QString& key, const QVariant& fallback = {}) const;
    void setValue(const QString& key, const QVariant& value);
    void remove(const QString& key);
    void sync();

    // Documented defaults and value sets. Shared with ThemeManager and
    // AppController so validation and the QML-facing option lists agree.
    static QString defaultLanguage();
    static QStringList appearanceModes();
    static QStringList appearanceAccents();
    static QStringList appearanceDensities();
    static QStringList appearanceTextSizes();
    static QList<int> baudRates();
    static int defaultBaudRate();
    static QStringList openOcdTransports();
    static QString defaultOpenOcdAdapter();
    static QString defaultOpenOcdTarget();
    static QString defaultOpenOcdTransport();
    static bool isValidOpenOcdConfigName(const QString& value);
    static bool isValidOpenOcdExecutable(const QString& value);
    static QStringList knownKeys();

    // ui/language. Returns a trimmed code, or an empty string when unset.
    // Callers validate the code against the supported language list.
    QString language() const;
    void setLanguage(const QString& code);

    // appearance/*
    QString appearanceMode() const;
    void setAppearanceMode(const QString& mode);
    QString appearanceAccent() const;
    void setAppearanceAccent(const QString& accent);
    QString appearanceDensity() const;
    void setAppearanceDensity(const QString& density);
    QString appearanceTextSize() const;
    void setAppearanceTextSize(const QString& textSize);
    bool appearanceReduceMotion() const;
    void setAppearanceReduceMotion(bool reduceMotion);

    // flash/*
    bool flashErase() const;
    void setFlashErase(bool value);
    bool flashVerify() const;
    void setFlashVerify(bool value);
    bool flashReset() const;
    void setFlashReset(bool value);
    int flashBaud() const;
    void setFlashBaud(int baud);

    // openocd/*
    QString openOcdAdapter() const;
    void setOpenOcdAdapter(const QString& adapter);
    QString openOcdTarget() const;
    void setOpenOcdTarget(const QString& target);
    QString openOcdTransport() const;
    void setOpenOcdTransport(const QString& transport);
    QString openOcdExecutable() const;
    void setOpenOcdExecutable(const QString& executable);

    // Removes every known key so the next read returns defaults. Unknown
    // keys are left untouched.
    void resetToDefaults();

signals:
    void changed(const QString& key);

private:
    std::unique_ptr<QSettings> m_settings;
};
