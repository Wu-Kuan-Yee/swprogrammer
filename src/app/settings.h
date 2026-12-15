// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QSettings>
#include <QString>
#include <QVariant>

#include <memory>

// Thin persistence wrapper around QSettings. The default constructor uses the
// native per-user store for the application organization/name; the explicit
// file constructor makes tests hermetic.
class Settings : public QObject {
    Q_OBJECT

public:
    explicit Settings(QObject* parent = nullptr);
    Settings(const QString& filePath, QSettings::Format format, QObject* parent = nullptr);
    ~Settings() override;

    QVariant value(const QString& key, const QVariant& fallback = {}) const;
    void setValue(const QString& key, const QVariant& value);
    void remove(const QString& key);
    void sync();

signals:
    void changed(const QString& key);

private:
    std::unique_ptr<QSettings> m_settings;
};

