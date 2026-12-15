// SPDX-License-Identifier: MIT
#include "app/settings.h"

#include <QCoreApplication>

Settings::Settings(QObject* parent)
    : QObject(parent)
    , m_settings(std::make_unique<QSettings>(QStringLiteral("SWProgrammer"), QStringLiteral("SWProgrammer")))
{
}

Settings::Settings(const QString& filePath, QSettings::Format format, QObject* parent)
    : QObject(parent)
    , m_settings(std::make_unique<QSettings>(filePath, format))
{
}

Settings::~Settings() = default;

QVariant Settings::value(const QString& key, const QVariant& fallback) const
{
    return m_settings->value(key, fallback);
}

void Settings::setValue(const QString& key, const QVariant& value)
{
    m_settings->setValue(key, value);
    emit changed(key);
}

void Settings::remove(const QString& key)
{
    m_settings->remove(key);
    emit changed(key);
}

void Settings::sync()
{
    m_settings->sync();
}

