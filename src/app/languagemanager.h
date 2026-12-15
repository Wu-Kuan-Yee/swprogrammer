// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>

class QLocale;
class QQmlEngine;
class Settings;

// Loads embedded Qt translation catalogs, updates QLocale, and asks the QML
// engine to re-evaluate translations. See docs/qml-api.md for the QML contract.
//
// The manager can be constructed before the QML engine exists (so the initial
// translator and locale are already active when QML first loads) and attached
// to the engine afterwards with setEngine(). This lets main() and tooling
// destroy the QML engine before the application layer during teardown.
class LanguageManager : public QObject {
    Q_OBJECT

    Q_PROPERTY(QVariantList languages READ languages CONSTANT)
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY languageChanged)
    Q_PROPERTY(int revision READ revision NOTIFY languageChanged)

public:
    explicit LanguageManager(Settings* settings,
                             QQmlEngine* engine = nullptr,
                             QObject* parent = nullptr);
    ~LanguageManager() override;

    QVariantList languages() const;
    QString language() const;
    void setLanguage(const QString& code);
    int revision() const;

    // Attaches (or detaches, with nullptr) the engine used for retranslate().
    // The engine is tracked with a QPointer so destroying it first is safe.
    void setEngine(QQmlEngine* engine);

    static QString resolveSystemLanguage();
    static bool isSupported(const QString& code);
    static QString nativeNameFor(const QString& code);

    // Returns the canonical supported code for an exact (case-insensitive)
    // language code, or an empty string when the code is unknown.
    static QString canonicalCode(const QString& code);
    // Maps a locale or locale tag such as "zh-Hans-CN", "pt_BR", or "no_NO"
    // to the best supported language code, or an empty string when none fits.
    static QString matchLocale(const QLocale& locale);
    static QString matchLocaleName(const QString& localeName);

signals:
    void languageChanged();

private:
    class Private;
    Private* d;
};
