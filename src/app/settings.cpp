// SPDX-License-Identifier: MIT
#include "app/settings.h"

#include <QCoreApplication>
#include <QMetaType>

#include <functional>

namespace {

bool hasControlCharacters(const QString& text)
{
    for (const QChar ch : text) {
        const QChar::Category category = ch.category();
        if (category == QChar::Other_Control || category == QChar::Separator_Line
            || category == QChar::Separator_Paragraph) {
            return true;
        }
    }
    return false;
}

QString readString(const QSettings& settings,
                   const QString& key,
                   const QString& fallback,
                   const std::function<bool(const QString&)>& valid)
{
    const QVariant raw = settings.value(key);
    if (!raw.isValid() || raw.isNull())
        return fallback;
    if (raw.typeId() == QMetaType::QStringList || raw.typeId() == QMetaType::QVariantList)
        return fallback;
    const QString text = raw.toString().trimmed();
    if (text.isEmpty() || (valid && !valid(text)))
        return fallback;
    return text;
}

bool readBool(const QSettings& settings, const QString& key, bool fallback)
{
    const QVariant raw = settings.value(key);
    if (!raw.isValid() || raw.isNull())
        return fallback;
    switch (raw.typeId()) {
    case QMetaType::Bool:
        return raw.toBool();
    case QMetaType::Int:
    case QMetaType::UInt:
    case QMetaType::LongLong:
    case QMetaType::ULongLong: {
        const qlonglong number = raw.toLongLong();
        if (number == 0)
            return false;
        if (number == 1)
            return true;
        return fallback;
    }
    default:
        break;
    }
    const QString text = raw.toString().trimmed().toLower();
    if (text == QStringLiteral("true") || text == QStringLiteral("1") || text == QStringLiteral("yes")
        || text == QStringLiteral("on")) {
        return true;
    }
    if (text == QStringLiteral("false") || text == QStringLiteral("0") || text == QStringLiteral("no")
        || text == QStringLiteral("off")) {
        return false;
    }
    return fallback;
}

int readInt(const QSettings& settings,
            const QString& key,
            int fallback,
            const std::function<bool(int)>& valid)
{
    const QVariant raw = settings.value(key);
    if (!raw.isValid() || raw.isNull())
        return fallback;
    if (raw.typeId() == QMetaType::QString || raw.typeId() == QMetaType::QByteArray) {
        bool ok = false;
        const int parsed = raw.toString().trimmed().toInt(&ok);
        if (!ok || (valid && !valid(parsed)))
            return fallback;
        return parsed;
    }
    bool ok = false;
    const int parsed = raw.toInt(&ok);
    if (!ok || (valid && !valid(parsed)))
        return fallback;
    return parsed;
}

QString normalizedEnum(const QString& value)
{
    return value.trimmed().toLower();
}

bool storedMatches(const QSettings& settings, const QString& key, const QVariant& desired)
{
    const QVariant raw = settings.value(key);
    if (!raw.isValid() || raw.isNull())
        return false;
    if (raw.typeId() == QMetaType::QStringList || raw.typeId() == QMetaType::QVariantList)
        return false;
    return raw.toString().trimmed() == desired.toString();
}

} // namespace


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
    if (!m_settings->contains(key))
        return;
    m_settings->remove(key);
    emit changed(key);
}

void Settings::sync()
{
    m_settings->sync();
}

QString Settings::defaultLanguage()
{
    // An empty value means "follow the system locale on startup".
    return {};
}

QStringList Settings::appearanceModes()
{
    return {QStringLiteral("auto"), QStringLiteral("light"), QStringLiteral("dark")};
}

QStringList Settings::appearanceAccents()
{
    return {QStringLiteral("blue"), QStringLiteral("teal"), QStringLiteral("indigo"), QStringLiteral("amber")};
}

QStringList Settings::appearanceDensities()
{
    return {QStringLiteral("comfortable"), QStringLiteral("compact")};
}

QStringList Settings::appearanceTextSizes()
{
    return {QStringLiteral("normal"), QStringLiteral("large")};
}

QList<int> Settings::baudRates()
{
    return {115200, 230400, 460800, 921600, 57600, 38400, 19200, 9600};
}

int Settings::defaultBaudRate()
{
    return 115200;
}

QStringList Settings::openOcdTransports()
{
    return {QStringLiteral("swd"), QStringLiteral("jtag")};
}

QString Settings::defaultOpenOcdAdapter()
{
    return QStringLiteral("interface/cmsis-dap.cfg");
}

QString Settings::defaultOpenOcdTarget()
{
    return QStringLiteral("target/stm32f4x.cfg");
}

QString Settings::defaultOpenOcdTransport()
{
    return QStringLiteral("swd");
}

bool Settings::isValidOpenOcdConfigName(const QString& value)
{
    if (value.isEmpty() || value.size() > 512)
        return false;
    if (value != value.trimmed())
        return false;
    return !hasControlCharacters(value);
}

bool Settings::isValidOpenOcdExecutable(const QString& value)
{
    if (value.size() > 4096)
        return false;
    return !hasControlCharacters(value);
}

QStringList Settings::knownKeys()
{
    return {
        QString::fromLatin1(SettingsKeys::Language),
        QString::fromLatin1(SettingsKeys::AppearanceMode),
        QString::fromLatin1(SettingsKeys::AppearanceAccent),
        QString::fromLatin1(SettingsKeys::AppearanceDensity),
        QString::fromLatin1(SettingsKeys::AppearanceTextSize),
        QString::fromLatin1(SettingsKeys::AppearanceReduceMotion),
        QString::fromLatin1(SettingsKeys::FlashErase),
        QString::fromLatin1(SettingsKeys::FlashVerify),
        QString::fromLatin1(SettingsKeys::FlashReset),
        QString::fromLatin1(SettingsKeys::FlashBaud),
        QString::fromLatin1(SettingsKeys::OpenOcdAdapter),
        QString::fromLatin1(SettingsKeys::OpenOcdTarget),
        QString::fromLatin1(SettingsKeys::OpenOcdTransport),
        QString::fromLatin1(SettingsKeys::OpenOcdExecutable),
    };
}

QString Settings::language() const
{
    const QVariant raw = m_settings->value(QString::fromLatin1(SettingsKeys::Language));
    if (!raw.isValid() || raw.isNull())
        return {};
    if (raw.typeId() == QMetaType::QStringList || raw.typeId() == QMetaType::QVariantList)
        return {};
    return raw.toString().trimmed();
}

void Settings::setLanguage(const QString& code)
{
    const QString normalized = code.trimmed();
    if (normalized.isEmpty()) {
        remove(QString::fromLatin1(SettingsKeys::Language));
        return;
    }
    if (storedMatches(*m_settings, QString::fromLatin1(SettingsKeys::Language), normalized))
        return;
    setValue(QString::fromLatin1(SettingsKeys::Language), normalized);
}

QString Settings::appearanceMode() const
{
    const QStringList valid = appearanceModes();
    return readString(*m_settings,
                      QString::fromLatin1(SettingsKeys::AppearanceMode),
                      QStringLiteral("auto"),
                      [&valid](const QString& value) { return valid.contains(value); });
}

void Settings::setAppearanceMode(const QString& mode)
{
    const QString normalized = normalizedEnum(mode);
    if (!appearanceModes().contains(normalized))
        return;
    if (storedMatches(*m_settings, QString::fromLatin1(SettingsKeys::AppearanceMode), normalized))
        return;
    setValue(QString::fromLatin1(SettingsKeys::AppearanceMode), normalized);
}

QString Settings::appearanceAccent() const
{
    const QStringList valid = appearanceAccents();
    return readString(*m_settings,
                      QString::fromLatin1(SettingsKeys::AppearanceAccent),
                      QStringLiteral("blue"),
                      [&valid](const QString& value) { return valid.contains(value); });
}

void Settings::setAppearanceAccent(const QString& accent)
{
    const QString normalized = normalizedEnum(accent);
    if (!appearanceAccents().contains(normalized))
        return;
    if (storedMatches(*m_settings, QString::fromLatin1(SettingsKeys::AppearanceAccent), normalized))
        return;
    setValue(QString::fromLatin1(SettingsKeys::AppearanceAccent), normalized);
}

QString Settings::appearanceDensity() const
{
    const QStringList valid = appearanceDensities();
    return readString(*m_settings,
                      QString::fromLatin1(SettingsKeys::AppearanceDensity),
                      QStringLiteral("comfortable"),
                      [&valid](const QString& value) { return valid.contains(value); });
}

void Settings::setAppearanceDensity(const QString& density)
{
    const QString normalized = normalizedEnum(density);
    if (!appearanceDensities().contains(normalized))
        return;
    if (storedMatches(*m_settings, QString::fromLatin1(SettingsKeys::AppearanceDensity), normalized))
        return;
    setValue(QString::fromLatin1(SettingsKeys::AppearanceDensity), normalized);
}

QString Settings::appearanceTextSize() const
{
    const QStringList valid = appearanceTextSizes();
    return readString(*m_settings,
                      QString::fromLatin1(SettingsKeys::AppearanceTextSize),
                      QStringLiteral("normal"),
                      [&valid](const QString& value) { return valid.contains(value); });
}

void Settings::setAppearanceTextSize(const QString& textSize)
{
    const QString normalized = normalizedEnum(textSize);
    if (!appearanceTextSizes().contains(normalized))
        return;
    if (storedMatches(*m_settings, QString::fromLatin1(SettingsKeys::AppearanceTextSize), normalized))
        return;
    setValue(QString::fromLatin1(SettingsKeys::AppearanceTextSize), normalized);
}

bool Settings::appearanceReduceMotion() const
{
    return readBool(*m_settings, QString::fromLatin1(SettingsKeys::AppearanceReduceMotion), false);
}

void Settings::setAppearanceReduceMotion(bool reduceMotion)
{
    if (storedMatches(*m_settings, QString::fromLatin1(SettingsKeys::AppearanceReduceMotion), reduceMotion))
        return;
    setValue(QString::fromLatin1(SettingsKeys::AppearanceReduceMotion), reduceMotion);
}

bool Settings::flashErase() const
{
    return readBool(*m_settings, QString::fromLatin1(SettingsKeys::FlashErase), true);
}

void Settings::setFlashErase(bool value)
{
    if (storedMatches(*m_settings, QString::fromLatin1(SettingsKeys::FlashErase), value))
        return;
    setValue(QString::fromLatin1(SettingsKeys::FlashErase), value);
}

bool Settings::flashVerify() const
{
    return readBool(*m_settings, QString::fromLatin1(SettingsKeys::FlashVerify), true);
}

void Settings::setFlashVerify(bool value)
{
    if (storedMatches(*m_settings, QString::fromLatin1(SettingsKeys::FlashVerify), value))
        return;
    setValue(QString::fromLatin1(SettingsKeys::FlashVerify), value);
}

bool Settings::flashReset() const
{
    return readBool(*m_settings, QString::fromLatin1(SettingsKeys::FlashReset), true);
}

void Settings::setFlashReset(bool value)
{
    if (storedMatches(*m_settings, QString::fromLatin1(SettingsKeys::FlashReset), value))
        return;
    setValue(QString::fromLatin1(SettingsKeys::FlashReset), value);
}

int Settings::flashBaud() const
{
    const QList<int> rates = baudRates();
    return readInt(*m_settings,
                   QString::fromLatin1(SettingsKeys::FlashBaud),
                   defaultBaudRate(),
                   [&rates](int value) { return rates.contains(value); });
}

void Settings::setFlashBaud(int baud)
{
    if (!baudRates().contains(baud))
        return;
    if (storedMatches(*m_settings, QString::fromLatin1(SettingsKeys::FlashBaud), baud))
        return;
    setValue(QString::fromLatin1(SettingsKeys::FlashBaud), baud);
}

QString Settings::openOcdAdapter() const
{
    return readString(*m_settings,
                      QString::fromLatin1(SettingsKeys::OpenOcdAdapter),
                      defaultOpenOcdAdapter(),
                      [](const QString& value) { return isValidOpenOcdConfigName(value); });
}

void Settings::setOpenOcdAdapter(const QString& adapter)
{
    const QString normalized = adapter.trimmed();
    if (!isValidOpenOcdConfigName(normalized))
        return;
    if (storedMatches(*m_settings, QString::fromLatin1(SettingsKeys::OpenOcdAdapter), normalized))
        return;
    setValue(QString::fromLatin1(SettingsKeys::OpenOcdAdapter), normalized);
}

QString Settings::openOcdTarget() const
{
    return readString(*m_settings,
                      QString::fromLatin1(SettingsKeys::OpenOcdTarget),
                      defaultOpenOcdTarget(),
                      [](const QString& value) { return isValidOpenOcdConfigName(value); });
}

void Settings::setOpenOcdTarget(const QString& target)
{
    const QString normalized = target.trimmed();
    if (!isValidOpenOcdConfigName(normalized))
        return;
    if (storedMatches(*m_settings, QString::fromLatin1(SettingsKeys::OpenOcdTarget), normalized))
        return;
    setValue(QString::fromLatin1(SettingsKeys::OpenOcdTarget), normalized);
}

QString Settings::openOcdTransport() const
{
    const QStringList valid = openOcdTransports();
    return readString(*m_settings,
                      QString::fromLatin1(SettingsKeys::OpenOcdTransport),
                      defaultOpenOcdTransport(),
                      [&valid](const QString& value) { return valid.contains(value); });
}

void Settings::setOpenOcdTransport(const QString& transport)
{
    const QString normalized = normalizedEnum(transport);
    if (!openOcdTransports().contains(normalized))
        return;
    if (storedMatches(*m_settings, QString::fromLatin1(SettingsKeys::OpenOcdTransport), normalized))
        return;
    setValue(QString::fromLatin1(SettingsKeys::OpenOcdTransport), normalized);
}

QString Settings::openOcdExecutable() const
{
    const QVariant raw = m_settings->value(QString::fromLatin1(SettingsKeys::OpenOcdExecutable));
    if (!raw.isValid() || raw.isNull())
        return {};
    if (raw.typeId() == QMetaType::QStringList || raw.typeId() == QMetaType::QVariantList)
        return {};
    const QString text = raw.toString().trimmed();
    if (text.isEmpty() || !isValidOpenOcdExecutable(text))
        return {};
    return text;
}

void Settings::setOpenOcdExecutable(const QString& executable)
{
    const QString normalized = executable.trimmed();
    if (!isValidOpenOcdExecutable(normalized))
        return;
    if (normalized.isEmpty()) {
        remove(QString::fromLatin1(SettingsKeys::OpenOcdExecutable));
        return;
    }
    if (storedMatches(*m_settings, QString::fromLatin1(SettingsKeys::OpenOcdExecutable), normalized))
        return;
    setValue(QString::fromLatin1(SettingsKeys::OpenOcdExecutable), normalized);
}

void Settings::resetToDefaults()
{
    for (const QString& key : knownKeys()) {
        if (m_settings->contains(key))
            remove(key);
    }
}
