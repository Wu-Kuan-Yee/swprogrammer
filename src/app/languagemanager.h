// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>

class QQmlEngine;
class Settings;

// Loads embedded Qt translation catalogs, updates QLocale, and asks the QML
// engine to re-evaluate translations. See docs/qml-api.md for the QML contract.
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

    static QString resolveSystemLanguage();
    static bool isSupported(const QString& code);
    static QString nativeNameFor(const QString& code);

signals:
    void languageChanged();

private:
    class Private;
    Private* d;
};

