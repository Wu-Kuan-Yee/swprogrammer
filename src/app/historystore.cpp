// SPDX-License-Identifier: MIT
#include "app/historystore.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLocale>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

#include <cmath>
#include <limits>

namespace {

// A history file only holds a few hundred small records; anything larger is
// treated as corrupt rather than read into memory.
constexpr qint64 kMaxHistoryFileBytes = 8LL * 1024 * 1024;
constexpr int kSha256ShortLength = 12;

bool isValidStatus(const QString& status)
{
    return status == QStringLiteral("success") || status == QStringLiteral("failed")
        || status == QStringLiteral("cancelled");
}

QString localizedWhenText(qint64 timestampMs)
{
    const QDateTime local = QDateTime::fromMSecsSinceEpoch(timestampMs).toLocalTime();
    const QLocale locale;
    const QString date = locale.toString(local.date(), QLocale::ShortFormat);
    const QString time = locale.toString(local.time(), QLocale::ShortFormat);
    if (date.isEmpty())
        return time;
    if (time.isEmpty())
        return date;
    return date + QLatin1Char(' ') + time;
}

QString localizedDurationText(qint64 durationMs)
{
    const QLocale locale;
    const qint64 clamped = qMax<qint64>(0, durationMs);
    if (clamped < 1000)
        return QCoreApplication::translate("HistoryStore", "<1 s");
    if (clamped < 60000) {
        const qint64 tenths = (clamped + 50) / 100;
        if (tenths < 600) {
            const double seconds = static_cast<double>(tenths) / 10.0;
            return QCoreApplication::translate("HistoryStore", "%1 s").arg(locale.toString(seconds, 'f', 1));
        }
    }
    if (clamped < 3600000) {
        const qint64 totalSeconds = clamped / 1000;
        const qint64 minutes = totalSeconds / 60;
        const qint64 seconds = totalSeconds % 60;
        if (seconds == 0)
            return QCoreApplication::translate("HistoryStore", "%1 min").arg(locale.toString(minutes));
        return QCoreApplication::translate("HistoryStore", "%1 min %2 s").arg(locale.toString(minutes), locale.toString(seconds));
    }
    const qint64 totalMinutes = clamped / 60000;
    const qint64 hours = totalMinutes / 60;
    const qint64 minutes = totalMinutes % 60;
    if (minutes == 0)
        return QCoreApplication::translate("HistoryStore", "%1 h").arg(locale.toString(hours));
    return QCoreApplication::translate("HistoryStore", "%1 h %2 min").arg(locale.toString(hours), locale.toString(minutes));
}

QString localizedSizeText(qint64 sizeBytes)
{
    const QLocale locale;
    const qint64 clamped = qMax<qint64>(0, sizeBytes);
    if (clamped < 1024)
        return QCoreApplication::translate("HistoryStore", "%1 B").arg(locale.toString(clamped));
    if (clamped < 1024LL * 1024LL)
        return QCoreApplication::translate("HistoryStore", "%1 KB").arg(locale.toString(static_cast<double>(clamped) / 1024.0, 'f', 1));
    return QCoreApplication::translate("HistoryStore", "%1 MB")
        .arg(locale.toString(static_cast<double>(clamped) / (1024.0 * 1024.0), 'f', 1));
}

QString stringField(const QJsonObject& object, const char* key, const QString& fallback = {})
{
    const QJsonValue value = object.value(QLatin1String(key));
    return value.isString() ? value.toString() : fallback;
}

qint64 nonNegativeIntField(const QJsonObject& object, const char* key, qint64 fallback = 0)
{
    const QJsonValue value = object.value(QLatin1String(key));
    if (!value.isDouble())
        return fallback;
    const double number = value.toDouble();
    if (!std::isfinite(number) || number < 0)
        return fallback;
    if (number >= static_cast<double>(std::numeric_limits<qint64>::max()))
        return std::numeric_limits<qint64>::max();
    return static_cast<qint64>(number);
}

bool boolField(const QJsonObject& object, const char* key, bool fallback)
{
    const QJsonValue value = object.value(QLatin1String(key));
    return value.isBool() ? value.toBool() : fallback;
}

int intField(const QJsonObject& object, const char* key, int fallback)
{
    const QJsonValue value = object.value(QLatin1String(key));
    if (value.isDouble()) {
        const double number = value.toDouble();
        if (std::isfinite(number) && number >= 0 && number <= std::numeric_limits<int>::max())
            return static_cast<int>(number);
        return fallback;
    }
    return fallback;
}

// Returns false for entries that cannot be trusted enough to display. Missing
// optional fields fall back to documented defaults; a missing/empty id, an
// unknown status, or an unusable timestamp marks the record as malformed.
bool parseEntry(const QJsonValue& value, HistoryEntry* out)
{
    if (!value.isObject())
        return false;
    const QJsonObject object = value.toObject();

    const QJsonValue idValue = object.value(QStringLiteral("id"));
    if (!idValue.isString())
        return false;
    const QString id = idValue.toString().trimmed();
    if (id.isEmpty())
        return false;

    const QJsonValue statusValue = object.value(QStringLiteral("status"));
    if (!statusValue.isString())
        return false;
    const QString status = statusValue.toString();
    if (!isValidStatus(status))
        return false;

    const QJsonValue timestampValue = object.value(QStringLiteral("timestampMs"));
    if (!timestampValue.isDouble())
        return false;
    const double timestamp = timestampValue.toDouble();
    // Reject non-finite values and timestamps outside a plausible range
    // (1970..2100).
    if (!std::isfinite(timestamp) || timestamp <= 0 || timestamp > 4102444800000.0)
        return false;

    HistoryEntry entry;
    entry.id = id;
    entry.timestampMs = static_cast<qint64>(timestamp);
    entry.status = status;
    entry.firmwareName = stringField(object, "firmwareName");
    entry.targetName = stringField(object, "targetName");
    entry.backend = stringField(object, "backend");
    entry.format = stringField(object, "format");
    entry.sha256 = stringField(object, "sha256");
    entry.error = stringField(object, "error");
    entry.sizeBytes = nonNegativeIntField(object, "sizeBytes");
    entry.durationMs = nonNegativeIntField(object, "durationMs");
    entry.bytesWritten = nonNegativeIntField(object, "bytesWritten");
    entry.erase = boolField(object, "erase", true);
    entry.verify = boolField(object, "verify", true);
    entry.reset = boolField(object, "reset", true);
    entry.baudRate = intField(object, "baudRate", 115200);
    if (entry.baudRate <= 0)
        entry.baudRate = 115200;
    *out = entry;
    return true;
}

QJsonObject entryToJson(const HistoryEntry& entry)
{
    QJsonObject object;
    object.insert(QStringLiteral("id"), entry.id);
    object.insert(QStringLiteral("timestampMs"), static_cast<double>(entry.timestampMs));
    object.insert(QStringLiteral("firmwareName"), entry.firmwareName);
    object.insert(QStringLiteral("targetName"), entry.targetName);
    object.insert(QStringLiteral("backend"), entry.backend);
    object.insert(QStringLiteral("status"), entry.status);
    object.insert(QStringLiteral("format"), entry.format);
    object.insert(QStringLiteral("sizeBytes"), static_cast<double>(entry.sizeBytes));
    object.insert(QStringLiteral("sha256"), entry.sha256);
    object.insert(QStringLiteral("durationMs"), static_cast<double>(entry.durationMs));
    object.insert(QStringLiteral("bytesWritten"), static_cast<double>(entry.bytesWritten));
    object.insert(QStringLiteral("error"), entry.error);
    object.insert(QStringLiteral("erase"), entry.erase);
    object.insert(QStringLiteral("verify"), entry.verify);
    object.insert(QStringLiteral("reset"), entry.reset);
    object.insert(QStringLiteral("baudRate"), entry.baudRate);
    return object;
}

} // namespace

HistoryStore::HistoryStore(const QString& storagePath, QObject* parent)
    : QAbstractListModel(parent)
{
    if (!storagePath.isEmpty()) {
        m_storagePath = storagePath;
    } else {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        m_storagePath = QDir(dir).filePath(QStringLiteral("history.json"));
    }
    load();
}

HistoryStore::~HistoryStore() = default;

int HistoryStore::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid())
        return 0;
    return static_cast<int>(m_entries.size());
}

QVariant HistoryStore::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_entries.size())
        return {};
    const HistoryEntry& e = m_entries.at(index.row());
    switch (role) {
    case EntryIdRole:
        return e.id;
    case FirmwareNameRole:
        return e.firmwareName;
    case TargetNameRole:
        return e.targetName;
    case BackendRole:
        return e.backend;
    case StatusRole:
        return e.status;
    case TimestampIsoRole:
        return QDateTime::fromMSecsSinceEpoch(e.timestampMs).toUTC().toString(Qt::ISODate);
    case WhenTextRole:
        return localizedWhenText(e.timestampMs);
    case DurationMsRole:
        return e.durationMs;
    case DurationTextRole:
        return localizedDurationText(e.durationMs);
    case SizeTextRole:
        return localizedSizeText(e.sizeBytes);
    case FormatRole:
        return e.format;
    case Sha256Role:
        return e.sha256;
    case Sha256ShortRole:
        return e.sha256.left(kSha256ShortLength);
    case ErrorRole:
        return e.error;
    case EraseRole:
        return e.erase;
    case VerifyRole:
        return e.verify;
    case ResetRole:
        return e.reset;
    case BaudRateRole:
        return e.baudRate;
    default:
        return {};
    }
}

QHash<int, QByteArray> HistoryStore::roleNames() const
{
    return {
        {EntryIdRole, "entryId"},
        {FirmwareNameRole, "firmwareName"},
        {TargetNameRole, "targetName"},
        {BackendRole, "backend"},
        {StatusRole, "status"},
        {TimestampIsoRole, "timestampIso"},
        {WhenTextRole, "whenText"},
        {DurationMsRole, "durationMs"},
        {DurationTextRole, "durationText"},
        {SizeTextRole, "sizeText"},
        {FormatRole, "format"},
        {Sha256Role, "sha256"},
        {Sha256ShortRole, "sha256Short"},
        {ErrorRole, "error"},
        {EraseRole, "erase"},
        {VerifyRole, "verify"},
        {ResetRole, "reset"},
        {BaudRateRole, "baudRate"},
    };
}

int HistoryStore::count() const
{
    return static_cast<int>(m_entries.size());
}

QList<HistoryEntry> HistoryStore::entries() const
{
    return m_entries;
}

void HistoryStore::addEntry(const HistoryEntry& source)
{
    HistoryEntry entry = source;
    if (entry.id.trimmed().isEmpty())
        entry.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (entry.timestampMs <= 0)
        entry.timestampMs = QDateTime::currentMSecsSinceEpoch();
    if (!isValidStatus(entry.status))
        entry.status = QStringLiteral("failed");
    entry.sizeBytes = qMax<qint64>(0, entry.sizeBytes);
    entry.durationMs = qMax<qint64>(0, entry.durationMs);
    entry.bytesWritten = qMax<qint64>(0, entry.bytesWritten);
    if (entry.baudRate <= 0)
        entry.baudRate = 115200;

    // Drop the oldest row first so the model never exceeds the cap, even
    // transiently between the remove and insert notifications.
    if (m_entries.size() >= kMaxEntries) {
        beginRemoveRows(QModelIndex(), kMaxEntries - 1, kMaxEntries - 1);
        m_entries.removeLast();
        endRemoveRows();
    }

    beginInsertRows(QModelIndex(), 0, 0);
    m_entries.prepend(entry);
    endInsertRows();

    emit countChanged();
    emit entryAdded();
    save();
}

void HistoryStore::clear()
{
    if (m_entries.isEmpty()) {
        // Still write an empty history so a previously corrupt or cleared file
        // does not linger on disk.
        save();
        return;
    }
    beginResetModel();
    m_entries.clear();
    endResetModel();
    emit countChanged();
    save();
}

void HistoryStore::refreshLocalizedText()
{
    // Localized fields (whenText, durationText, sizeText) are computed in
    // data(); a reset makes every attached view re-query them.
    beginResetModel();
    endResetModel();
}

QString HistoryStore::storagePath() const
{
    return m_storagePath;
}

void HistoryStore::load()
{
    if (m_storagePath.isEmpty())
        return;
    QFile file(m_storagePath);
    if (!file.exists())
        return;
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning("HistoryStore: cannot open %s for reading; starting with empty history",
                 qPrintable(m_storagePath));
        return;
    }
    if (file.size() > kMaxHistoryFileBytes) {
        qWarning("HistoryStore: %s is unexpectedly large; ignoring its contents", qPrintable(m_storagePath));
        return;
    }
    const QByteArray payload = file.readAll();
    file.close();

    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        qWarning("HistoryStore: ignoring corrupt history file %s: %s", qPrintable(m_storagePath),
                 qPrintable(parseError.errorString()));
        return;
    }
    if (!document.isArray()) {
        qWarning("HistoryStore: ignoring history file %s: expected a JSON array", qPrintable(m_storagePath));
        return;
    }

    const QJsonArray array = document.array();
    int skipped = 0;
    for (const QJsonValue& value : array) {
        if (m_entries.size() >= kMaxEntries) {
            ++skipped;
            continue;
        }
        HistoryEntry entry;
        if (parseEntry(value, &entry)) {
            m_entries.append(entry);
        } else {
            ++skipped;
        }
    }
    if (skipped > 0) {
        qWarning("HistoryStore: skipped %d malformed or excess history entries in %s", skipped,
                 qPrintable(m_storagePath));
    }
}

void HistoryStore::save() const
{
    if (m_storagePath.isEmpty())
        return;
    QJsonArray array;
    for (const HistoryEntry& entry : m_entries)
        array.append(entryToJson(entry));

    const QFileInfo info(m_storagePath);
    const QString directory = info.absolutePath();
    if (!directory.isEmpty() && !QDir().mkpath(directory)) {
        qWarning("HistoryStore: cannot create directory %s", qPrintable(directory));
        return;
    }

    QSaveFile file(m_storagePath);
    if (!file.open(QIODevice::WriteOnly)) {
        qWarning("HistoryStore: cannot open %s for writing", qPrintable(m_storagePath));
        return;
    }
    const QByteArray payload = QJsonDocument(array).toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size()) {
        qWarning("HistoryStore: short write to %s", qPrintable(m_storagePath));
        file.cancelWriting();
        return;
    }
    if (!file.commit())
        qWarning("HistoryStore: cannot commit %s", qPrintable(m_storagePath));
}
