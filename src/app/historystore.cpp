// SPDX-License-Identifier: MIT
#include "app/historystore.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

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
        return QDateTime::fromMSecsSinceEpoch(e.timestampMs).toString(QStringLiteral("yyyy-MM-dd HH:mm"));
    case DurationMsRole:
        return e.durationMs;
    case DurationTextRole:
        return QStringLiteral("%1 s").arg(QString::number(e.durationMs / 1000.0, 'f', 2));
    case SizeTextRole:
        return QStringLiteral("%1 KB").arg(QString::number(e.sizeBytes / 1024.0, 'f', 1));
    case FormatRole:
        return e.format;
    case Sha256Role:
        return e.sha256;
    case Sha256ShortRole:
        return e.sha256.left(12);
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

void HistoryStore::addEntry(const HistoryEntry& entry)
{
    beginInsertRows(QModelIndex(), 0, 0);
    m_entries.prepend(entry);
    endInsertRows();
    emit countChanged();
    emit entryAdded();
    save();
}

void HistoryStore::clear()
{
    if (m_entries.isEmpty())
        return;
    beginResetModel();
    m_entries.clear();
    endResetModel();
    emit countChanged();
    save();
}

void HistoryStore::refreshLocalizedText()
{
    if (m_entries.isEmpty())
        return;
    beginResetModel();
    endResetModel();
}

QString HistoryStore::storagePath() const
{
    return m_storagePath;
}

void HistoryStore::load()
{
    QFile file(m_storagePath);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isArray())
        return;
    const QJsonArray array = doc.array();
    for (const QJsonValue& value : array) {
        const QJsonObject obj = value.toObject();
        HistoryEntry e;
        e.id = obj.value(QStringLiteral("id")).toString();
        e.timestampMs = static_cast<qint64>(obj.value(QStringLiteral("timestampMs")).toDouble());
        e.firmwareName = obj.value(QStringLiteral("firmwareName")).toString();
        e.targetName = obj.value(QStringLiteral("targetName")).toString();
        e.backend = obj.value(QStringLiteral("backend")).toString();
        e.status = obj.value(QStringLiteral("status")).toString();
        e.format = obj.value(QStringLiteral("format")).toString();
        e.sizeBytes = static_cast<qint64>(obj.value(QStringLiteral("sizeBytes")).toDouble());
        e.sha256 = obj.value(QStringLiteral("sha256")).toString();
        e.durationMs = static_cast<qint64>(obj.value(QStringLiteral("durationMs")).toDouble());
        e.bytesWritten = static_cast<qint64>(obj.value(QStringLiteral("bytesWritten")).toDouble());
        e.error = obj.value(QStringLiteral("error")).toString();
        e.erase = obj.value(QStringLiteral("erase")).toBool(true);
        e.verify = obj.value(QStringLiteral("verify")).toBool(true);
        e.reset = obj.value(QStringLiteral("reset")).toBool(true);
        e.baudRate = obj.value(QStringLiteral("baudRate")).toInt(115200);
        if (!e.id.isEmpty())
            m_entries.append(e);
    }
}

void HistoryStore::save() const
{
    QJsonArray array;
    for (const HistoryEntry& e : m_entries) {
        QJsonObject obj;
        obj.insert(QStringLiteral("id"), e.id);
        obj.insert(QStringLiteral("timestampMs"), static_cast<double>(e.timestampMs));
        obj.insert(QStringLiteral("firmwareName"), e.firmwareName);
        obj.insert(QStringLiteral("targetName"), e.targetName);
        obj.insert(QStringLiteral("backend"), e.backend);
        obj.insert(QStringLiteral("status"), e.status);
        obj.insert(QStringLiteral("format"), e.format);
        obj.insert(QStringLiteral("sizeBytes"), static_cast<double>(e.sizeBytes));
        obj.insert(QStringLiteral("sha256"), e.sha256);
        obj.insert(QStringLiteral("durationMs"), static_cast<double>(e.durationMs));
        obj.insert(QStringLiteral("bytesWritten"), static_cast<double>(e.bytesWritten));
        obj.insert(QStringLiteral("error"), e.error);
        obj.insert(QStringLiteral("erase"), e.erase);
        obj.insert(QStringLiteral("verify"), e.verify);
        obj.insert(QStringLiteral("reset"), e.reset);
        obj.insert(QStringLiteral("baudRate"), e.baudRate);
        array.append(obj);
    }
    QDir().mkpath(QFileInfo(m_storagePath).absolutePath());
    QSaveFile file(m_storagePath);
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(array).toJson(QJsonDocument::Indented));
    file.commit();
}

