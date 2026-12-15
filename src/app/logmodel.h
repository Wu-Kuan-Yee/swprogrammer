// SPDX-License-Identifier: MIT
#pragma once

#include "core/backends/flashbackend.h"

#include <QAbstractListModel>
#include <QList>
#include <QString>

// Bounded list model for flash-session log entries.
class LogModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role {
        LevelRole = Qt::UserRole + 1,
        MessageRole,
        TimeTextRole,
    };
    Q_ENUM(Role)

    // Oldest entries are dropped once the cap is reached.
    static constexpr int kMaxEntries = 5000;

    explicit LogModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const;
    void append(const swp::LogEntry& entry);
    void clear();
    QString toPlainText() const;

signals:
    void countChanged();

private:
    struct Item {
        QString level;
        QString message;
        QString timeText;
    };
    QList<Item> m_items;
};

