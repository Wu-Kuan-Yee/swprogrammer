// SPDX-License-Identifier: MIT
#pragma once

#include <QAbstractListModel>
#include <QList>
#include <QString>

struct HistoryEntry {
    QString id;
    qint64 timestampMs = 0;
    QString firmwareName;
    QString targetName;
    QString backend;
    QString status; // success, failed, cancelled
    QString format;
    qint64 sizeBytes = 0;
    QString sha256;
    qint64 durationMs = 0;
    qint64 bytesWritten = 0;
    QString error;
    bool erase = true;
    bool verify = true;
    bool reset = true;
    int baudRate = 115200;
};

// Persists flash sessions as JSON and exposes them to QML as a list model.
// An empty storage path uses QStandardPaths::AppDataLocation/history.json.
class HistoryStore : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role {
        EntryIdRole = Qt::UserRole + 1,
        FirmwareNameRole,
        TargetNameRole,
        BackendRole,
        StatusRole,
        TimestampIsoRole,
        WhenTextRole,
        DurationMsRole,
        DurationTextRole,
        SizeTextRole,
        FormatRole,
        Sha256Role,
        Sha256ShortRole,
        ErrorRole,
        EraseRole,
        VerifyRole,
        ResetRole,
        BaudRateRole,
    };
    Q_ENUM(Role)

    // Newest entries are kept first and the store never exceeds this count.
    static constexpr int kMaxEntries = 200;

    explicit HistoryStore(const QString& storagePath = {}, QObject* parent = nullptr);
    ~HistoryStore() override;

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const;
    QList<HistoryEntry> entries() const;
    void addEntry(const HistoryEntry& entry);
    void clear();
    void refreshLocalizedText();
    QString storagePath() const;

signals:
    void countChanged();
    void entryAdded();

private:
    void load();
    void save() const;

    QString m_storagePath;
    QList<HistoryEntry> m_entries;
};

