// SPDX-License-Identifier: MIT
#include "app/logmodel.h"

#include <QDateTime>
#include <QTime>

namespace {
constexpr int kMaxLogEntries = 5000;
}

LogModel::LogModel(QObject* parent)
    : QAbstractListModel(parent)
{
}

int LogModel::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid())
        return 0;
    return static_cast<int>(m_items.size());
}

QVariant LogModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_items.size())
        return {};
    const Item& item = m_items.at(index.row());
    switch (role) {
    case LevelRole:
        return item.level;
    case MessageRole:
        return item.message;
    case TimeTextRole:
        return item.timeText;
    default:
        return {};
    }
}

QHash<int, QByteArray> LogModel::roleNames() const
{
    return {
        {LevelRole, "level"},
        {MessageRole, "message"},
        {TimeTextRole, "timeText"},
    };
}

int LogModel::count() const
{
    return static_cast<int>(m_items.size());
}

void LogModel::append(const swp::LogEntry& entry)
{
    if (m_items.size() >= kMaxLogEntries) {
        beginRemoveRows(QModelIndex(), 0, 0);
        m_items.removeFirst();
        endRemoveRows();
    }
    const qint64 ms = entry.timestampMs > 0 ? entry.timestampMs : QDateTime::currentMSecsSinceEpoch();
    const Item item{
        swp::logLevelKey(entry.level),
        entry.message,
        QTime::fromMSecsSinceStartOfDay(static_cast<int>(ms % 86400000)).toString(QStringLiteral("HH:mm:ss")),
    };
    beginInsertRows(QModelIndex(), static_cast<int>(m_items.size()), static_cast<int>(m_items.size()));
    m_items.append(item);
    endInsertRows();
    emit countChanged();
}

void LogModel::clear()
{
    if (m_items.isEmpty())
        return;
    beginResetModel();
    m_items.clear();
    endResetModel();
    emit countChanged();
}

QString LogModel::toPlainText() const
{
    QStringList lines;
    lines.reserve(m_items.size());
    for (const Item& item : m_items)
        lines.append(QStringLiteral("%1  %2").arg(item.timeText, item.message));
    return lines.join(QLatin1Char('\n'));
}

