// SPDX-License-Identifier: MIT
#include "app/historystore.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QSet>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

namespace {

qint64 fixedTimestamp()
{
    return QDateTime::fromString(QStringLiteral("2026-12-15T11:45:00Z"), Qt::ISODate).toMSecsSinceEpoch();
}

QString sampleSha()
{
    return QStringLiteral("0123456789abcdef").repeated(4);
}

HistoryEntry makeEntry(const QString& id,
                       const QString& firmwareName,
                       const QString& status = QStringLiteral("success"),
                       qint64 timestampMs = fixedTimestamp())
{
    HistoryEntry entry;
    entry.id = id;
    entry.timestampMs = timestampMs;
    entry.firmwareName = firmwareName;
    entry.targetName = QStringLiteral("Virtual target");
    entry.backend = QStringLiteral("simulator");
    entry.status = status;
    entry.format = QStringLiteral("raw");
    entry.sizeBytes = 32768;
    entry.sha256 = sampleSha();
    entry.durationMs = 2400;
    entry.bytesWritten = 32768;
    entry.error = QString();
    entry.erase = true;
    entry.verify = true;
    entry.reset = true;
    entry.baudRate = 115200;
    return entry;
}

void writeRawFile(const QString& path, const QByteArray& content)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly | QIODevice::Truncate), qPrintable(path));
    QCOMPARE(file.write(content), static_cast<qint64>(content.size()));
    file.close();
}

QByteArray readRawFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

int rowFor(const HistoryStore& store, const QString& firmwareName)
{
    const QList<HistoryEntry> entries = store.entries();
    for (int i = 0; i < entries.size(); ++i) {
        if (entries.at(i).firmwareName == firmwareName)
            return i;
    }
    return -1;
}

QString expectedWhenText(qint64 timestampMs, const QLocale& locale)
{
    const QDateTime local = QDateTime::fromMSecsSinceEpoch(timestampMs).toLocalTime();
    return locale.toString(local.date(), QLocale::ShortFormat) + QLatin1Char(' ')
        + locale.toString(local.time(), QLocale::ShortFormat);
}

} // namespace

class TestHistory : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void cleanup();

    void missingFileStartsEmpty();
    void addEntryExposesAllRoles();
    void newestFirstAndCappedAt200();
    void persistenceRoundTrip();
    void clearRemovesEntriesAndPersists();
    void malformedJsonFile_data();
    void malformedJsonFile();
    void malformedEntriesAreSkipped();
    void capAppliedWhenLoading();
    void idAssignmentAndNormalization();
    void localizedTextFollowsLocale();
    void refreshLocalizedTextResetsModel();
    void defaultStoragePath();

private:
    QLocale m_originalLocale;
};

void TestHistory::initTestCase()
{
    QCoreApplication::setOrganizationName(QStringLiteral("SWProgrammerTests"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_history"));
    QStandardPaths::setTestModeEnabled(true);
    m_originalLocale = QLocale();
    QLocale::setDefault(QLocale(QStringLiteral("en_US")));
}

void TestHistory::cleanupTestCase()
{
    QLocale::setDefault(m_originalLocale);
    QStandardPaths::setTestModeEnabled(false);
}

void TestHistory::cleanup()
{
    QLocale::setDefault(QLocale(QStringLiteral("en_US")));
}

void TestHistory::missingFileStartsEmpty()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("history.json"));
    HistoryStore store(path);
    QVERIFY(!QFile::exists(path));
    QCOMPARE(store.count(), 0);
    QCOMPARE(store.rowCount(), 0);
    QCOMPARE(store.entries().size(), 0);
    QCOMPARE(store.storagePath(), path);
    QVERIFY(!store.data(QModelIndex()).isValid());
    QVERIFY(!store.data(store.index(0, 1)).isValid());
}

void TestHistory::addEntryExposesAllRoles()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    HistoryStore store(dir.filePath(QStringLiteral("history.json")));
    QSignalSpy countSpy(&store, &HistoryStore::countChanged);
    QSignalSpy addedSpy(&store, &HistoryStore::entryAdded);

    HistoryEntry entry = makeEntry(QStringLiteral("entry-1"), QStringLiteral("firmware.bin"));
    entry.durationMs = 2400;
    entry.sizeBytes = 32768;
    entry.error = QStringLiteral("none");
    entry.erase = false;
    entry.verify = true;
    entry.reset = false;
    entry.baudRate = 921600;
    store.addEntry(entry);

    QCOMPARE(store.count(), 1);
    QCOMPARE(store.rowCount(), 1);
    QCOMPARE(countSpy.count(), 1);
    QCOMPARE(addedSpy.count(), 1);

    const QHash<int, QByteArray> roles = store.roleNames();
    const QSet<QByteArray> expectedRoles = {
        "entryId", "firmwareName", "targetName", "backend", "status", "timestampIso", "whenText",
        "durationMs", "durationText", "sizeText", "format", "sha256", "sha256Short", "error",
        "erase", "verify", "reset", "baudRate",
    };
    QSet<QByteArray> actualRoles;
    for (auto it = roles.cbegin(); it != roles.cend(); ++it)
        actualRoles.insert(it.value());
    QCOMPARE(actualRoles, expectedRoles);
    QCOMPARE(roles.size(), 18);

    const QModelIndex index = store.index(0, 0);
    QVERIFY(index.isValid());
    QCOMPARE(store.data(index, HistoryStore::EntryIdRole).toString(), QStringLiteral("entry-1"));
    QCOMPARE(store.data(index, HistoryStore::FirmwareNameRole).toString(), QStringLiteral("firmware.bin"));
    QCOMPARE(store.data(index, HistoryStore::TargetNameRole).toString(), QStringLiteral("Virtual target"));
    QCOMPARE(store.data(index, HistoryStore::BackendRole).toString(), QStringLiteral("simulator"));
    QCOMPARE(store.data(index, HistoryStore::StatusRole).toString(), QStringLiteral("success"));
    QCOMPARE(store.data(index, HistoryStore::TimestampIsoRole).toString(), QStringLiteral("2026-12-15T11:45:00Z"));
    QVERIFY(!store.data(index, HistoryStore::WhenTextRole).toString().isEmpty());
    QCOMPARE(store.data(index, HistoryStore::DurationMsRole).toLongLong(), 2400);
    QCOMPARE(store.data(index, HistoryStore::DurationTextRole).toString(), QStringLiteral("2.4 s"));
    QCOMPARE(store.data(index, HistoryStore::SizeTextRole).toString(), QStringLiteral("32.0 KB"));
    QCOMPARE(store.data(index, HistoryStore::FormatRole).toString(), QStringLiteral("raw"));
    QCOMPARE(store.data(index, HistoryStore::Sha256Role).toString(), sampleSha());
    QCOMPARE(store.data(index, HistoryStore::Sha256ShortRole).toString(), QStringLiteral("0123456789ab"));
    QCOMPARE(store.data(index, HistoryStore::ErrorRole).toString(), QStringLiteral("none"));
    QCOMPARE(store.data(index, HistoryStore::EraseRole).toBool(), false);
    QCOMPARE(store.data(index, HistoryStore::VerifyRole).toBool(), true);
    QCOMPARE(store.data(index, HistoryStore::ResetRole).toBool(), false);
    QCOMPARE(store.data(index, HistoryStore::BaudRateRole).toInt(), 921600);
    QVERIFY(!store.data(index, Qt::DisplayRole).isValid());
}

void TestHistory::newestFirstAndCappedAt200()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("history.json"));
    HistoryStore store(path);
    const qint64 base = fixedTimestamp();
    for (int i = 0; i < 205; ++i)
        store.addEntry(makeEntry(QStringLiteral("id-%1").arg(i), QStringLiteral("fw-%1").arg(i),
                                 QStringLiteral("success"), base + i * 1000));

    QCOMPARE(store.count(), 200);
    QCOMPARE(store.rowCount(), 200);
    const QList<HistoryEntry> entries = store.entries();
    QCOMPARE(entries.first().firmwareName, QStringLiteral("fw-204"));
    QCOMPARE(entries.first().id, QStringLiteral("id-204"));
    QCOMPARE(entries.last().firmwareName, QStringLiteral("fw-5"));
    QCOMPARE(entries.last().id, QStringLiteral("id-5"));
    QCOMPARE(store.data(store.index(0, 0), HistoryStore::FirmwareNameRole).toString(), QStringLiteral("fw-204"));
    QCOMPARE(store.data(store.index(199, 0), HistoryStore::FirmwareNameRole).toString(), QStringLiteral("fw-5"));

    const QJsonDocument document = QJsonDocument::fromJson(readRawFile(path));
    QVERIFY(document.isArray());
    QCOMPARE(document.array().size(), 200);

    HistoryStore reloaded(path);
    QCOMPARE(reloaded.count(), 200);
    QCOMPARE(reloaded.entries().first().firmwareName, QStringLiteral("fw-204"));
    QCOMPARE(reloaded.entries().last().firmwareName, QStringLiteral("fw-5"));

    // Adding one more drops the oldest remaining entry.
    reloaded.addEntry(makeEntry(QStringLiteral("id-205"), QStringLiteral("fw-205")));
    QCOMPARE(reloaded.count(), 200);
    QCOMPARE(reloaded.entries().first().firmwareName, QStringLiteral("fw-205"));
    QCOMPARE(reloaded.entries().last().firmwareName, QStringLiteral("fw-6"));
}

void TestHistory::persistenceRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("nested/data/history.json"));
    QVERIFY(!QFile::exists(path));

    HistoryEntry failed = makeEntry(QStringLiteral("failed-1"), QStringLiteral("broken.hex"), QStringLiteral("failed"),
                                    fixedTimestamp() + 5000);
    failed.error = QStringLiteral("Checksum mismatch at line 4.");
    failed.format = QStringLiteral("intel-hex");
    failed.sizeBytes = 1234;
    failed.durationMs = 0;
    failed.bytesWritten = 0;
    failed.erase = true;
    failed.verify = false;
    failed.reset = true;
    failed.baudRate = 57600;

    HistoryEntry cancelled = makeEntry(QStringLiteral("cancelled-1"), QStringLiteral("big.bin"), QStringLiteral("cancelled"),
                                       fixedTimestamp() + 10000);
    cancelled.durationMs = 65000;
    cancelled.bytesWritten = 65536;
    cancelled.error = QString();
    cancelled.baudRate = 460800;

    {
        HistoryStore store(path);
        store.addEntry(failed);
        store.addEntry(cancelled);
        QVERIFY(QFile::exists(path));
    }

    const QJsonDocument document = QJsonDocument::fromJson(readRawFile(path));
    QVERIFY(document.isArray());
    QCOMPARE(document.array().size(), 2);
    QCOMPARE(document.array().at(0).toObject().value(QStringLiteral("status")).toString(), QStringLiteral("cancelled"));

    HistoryStore reloaded(path);
    QCOMPARE(reloaded.count(), 2);
    const QList<HistoryEntry> entries = reloaded.entries();
    QCOMPARE(entries.at(0).id, cancelled.id);
    QCOMPARE(entries.at(0).firmwareName, QStringLiteral("big.bin"));
    QCOMPARE(entries.at(0).targetName, QStringLiteral("Virtual target"));
    QCOMPARE(entries.at(0).backend, QStringLiteral("simulator"));
    QCOMPARE(entries.at(0).status, QStringLiteral("cancelled"));
    QCOMPARE(entries.at(0).format, QStringLiteral("raw"));
    QCOMPARE(entries.at(0).sizeBytes, 32768);
    QCOMPARE(entries.at(0).sha256, sampleSha());
    QCOMPARE(entries.at(0).durationMs, 65000);
    QCOMPARE(entries.at(0).bytesWritten, 65536);
    QCOMPARE(entries.at(0).error, QString());
    QCOMPARE(entries.at(0).erase, true);
    QCOMPARE(entries.at(0).verify, true);
    QCOMPARE(entries.at(0).reset, true);
    QCOMPARE(entries.at(0).baudRate, 460800);
    QCOMPARE(entries.at(0).timestampMs, cancelled.timestampMs);

    QCOMPARE(entries.at(1).id, failed.id);
    QCOMPARE(entries.at(1).firmwareName, QStringLiteral("broken.hex"));
    QCOMPARE(entries.at(1).status, QStringLiteral("failed"));
    QCOMPARE(entries.at(1).format, QStringLiteral("intel-hex"));
    QCOMPARE(entries.at(1).sizeBytes, 1234);
    QCOMPARE(entries.at(1).durationMs, 0);
    QCOMPARE(entries.at(1).bytesWritten, 0);
    QCOMPARE(entries.at(1).error, QStringLiteral("Checksum mismatch at line 4."));
    QCOMPARE(entries.at(1).verify, false);
    QCOMPARE(entries.at(1).baudRate, 57600);
    QCOMPARE(entries.at(1).timestampMs, failed.timestampMs);

    // Role data survives the round trip as well.
    const QModelIndex index = reloaded.index(1, 0);
    QCOMPARE(reloaded.data(index, HistoryStore::ErrorRole).toString(), QStringLiteral("Checksum mismatch at line 4."));
    QCOMPARE(reloaded.data(index, HistoryStore::DurationTextRole).toString(), QStringLiteral("<1 s"));
    QCOMPARE(reloaded.data(index, HistoryStore::StatusRole).toString(), QStringLiteral("failed"));
}

void TestHistory::clearRemovesEntriesAndPersists()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("history.json"));
    HistoryStore store(path);
    store.addEntry(makeEntry(QStringLiteral("a"), QStringLiteral("a.bin")));
    store.addEntry(makeEntry(QStringLiteral("b"), QStringLiteral("b.bin")));
    QCOMPARE(store.count(), 2);
    QSignalSpy countSpy(&store, &HistoryStore::countChanged);
    QSignalSpy resetSpy(&store, &QAbstractItemModel::modelReset);

    store.clear();
    QCOMPARE(store.count(), 0);
    QCOMPARE(store.rowCount(), 0);
    QCOMPARE(store.entries().size(), 0);
    QCOMPARE(countSpy.count(), 1);
    QCOMPARE(resetSpy.count(), 1);
    QVERIFY(QFile::exists(path));
    const QJsonDocument document = QJsonDocument::fromJson(readRawFile(path));
    QVERIFY(document.isArray());
    QCOMPARE(document.array().size(), 0);

    HistoryStore reloaded(path);
    QCOMPARE(reloaded.count(), 0);

    // Clearing an already-empty store is safe and does not emit countChanged.
    store.clear();
    QCOMPARE(countSpy.count(), 1);
    QCOMPARE(store.count(), 0);
}

void TestHistory::malformedJsonFile_data()
{
    QTest::addColumn<QByteArray>("content");
    QTest::addColumn<int>("expectedCount");

    QTest::newRow("garbage") << QByteArray("this is not json {{{") << 0;
    QTest::newRow("empty") << QByteArray() << 0;
    QTest::newRow("object") << QByteArray("{\"entries\":[]}") << 0;
    QTest::newRow("number") << QByteArray("42") << 0;
    QTest::newRow("string") << QByteArray("\"history\"") << 0;
    QTest::newRow("null") << QByteArray("null") << 0;
    QTest::newRow("truncated") << QByteArray("[{\"id\":\"a\",\"status\":\"success\",") << 0;
    QTest::newRow("empty-array") << QByteArray("[]") << 0;
    QTest::newRow("valid-array")
        << QByteArray("[{\"id\":\"a\",\"status\":\"success\",\"timestampMs\":1797335100000,"
                      "\"firmwareName\":\"fw.bin\"}]")
        << 1;
}

void TestHistory::malformedJsonFile()
{
    QFETCH(QByteArray, content);
    QFETCH(int, expectedCount);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("history.json"));
    writeRawFile(path, content);
    HistoryStore store(path);
    QCOMPARE(store.count(), expectedCount);
    if (expectedCount == 1) {
        QCOMPARE(store.entries().first().id, QStringLiteral("a"));
        QCOMPARE(store.entries().first().status, QStringLiteral("success"));
        QCOMPARE(store.entries().first().timestampMs, 1797335100000LL);
        QCOMPARE(store.entries().first().firmwareName, QStringLiteral("fw.bin"));
        // Missing optional fields take documented defaults.
        QCOMPARE(store.entries().first().erase, true);
        QCOMPARE(store.entries().first().verify, true);
        QCOMPARE(store.entries().first().reset, true);
        QCOMPARE(store.entries().first().baudRate, 115200);
        QCOMPARE(store.entries().first().sizeBytes, 0);
        QCOMPARE(store.entries().first().durationMs, 0);
        QCOMPARE(store.entries().first().bytesWritten, 0);
        QCOMPARE(store.entries().first().sha256, QString());
    }
}

void TestHistory::malformedEntriesAreSkipped()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("history.json"));
    const qint64 ts = fixedTimestamp();

    QJsonArray array;
    QJsonObject validA;
    validA.insert(QStringLiteral("id"), QStringLiteral("a"));
    validA.insert(QStringLiteral("status"), QStringLiteral("success"));
    validA.insert(QStringLiteral("timestampMs"), static_cast<double>(ts));
    validA.insert(QStringLiteral("firmwareName"), QStringLiteral("fw-a.bin"));
    validA.insert(QStringLiteral("targetName"), QStringLiteral("Virtual target"));
    validA.insert(QStringLiteral("backend"), QStringLiteral("simulator"));
    validA.insert(QStringLiteral("format"), QStringLiteral("raw"));
    validA.insert(QStringLiteral("sizeBytes"), 1024);
    validA.insert(QStringLiteral("sha256"), sampleSha());
    validA.insert(QStringLiteral("durationMs"), 2400);
    validA.insert(QStringLiteral("bytesWritten"), 1024);
    validA.insert(QStringLiteral("erase"), true);
    validA.insert(QStringLiteral("verify"), true);
    validA.insert(QStringLiteral("reset"), true);
    validA.insert(QStringLiteral("baudRate"), 115200);
    array.append(validA);

    array.append(QStringLiteral("oops"));
    array.append(42);
    array.append(QJsonValue::Null);
    array.append(QJsonObject{}); // no fields
    array.append(QJsonObject{{QStringLiteral("id"), QString()}, {QStringLiteral("status"), QStringLiteral("success")},
                             {QStringLiteral("timestampMs"), static_cast<double>(ts)}});
    array.append(QJsonObject{{QStringLiteral("id"), QStringLiteral("b")}, {QStringLiteral("status"), QStringLiteral("bogus")},
                             {QStringLiteral("timestampMs"), static_cast<double>(ts)}});
    array.append(QJsonObject{{QStringLiteral("id"), QStringLiteral("c")}, {QStringLiteral("timestampMs"), static_cast<double>(ts)}});
    array.append(QJsonObject{{QStringLiteral("id"), QStringLiteral("d")}, {QStringLiteral("status"), QStringLiteral("failed")},
                             {QStringLiteral("timestampMs"), 0}});
    array.append(QJsonObject{{QStringLiteral("id"), QStringLiteral("e")}, {QStringLiteral("status"), QStringLiteral("failed")},
                             {QStringLiteral("timestampMs"), -5}});
    array.append(QJsonObject{{QStringLiteral("id"), QStringLiteral("f")}, {QStringLiteral("status"), QStringLiteral("failed")},
                             {QStringLiteral("timestampMs"), QStringLiteral("yesterday")}});
    array.append(QJsonObject{{QStringLiteral("id"), 7}, {QStringLiteral("status"), QStringLiteral("failed")},
                             {QStringLiteral("timestampMs"), static_cast<double>(ts)}});

    // Minimal valid entry: optional fields default.
    QJsonObject minimal;
    minimal.insert(QStringLiteral("id"), QStringLiteral("g"));
    minimal.insert(QStringLiteral("status"), QStringLiteral("cancelled"));
    minimal.insert(QStringLiteral("timestampMs"), static_cast<double>(ts));
    array.append(minimal);

    // Valid entry with wrong-typed optional fields: those fields fall back.
    QJsonObject tolerant;
    tolerant.insert(QStringLiteral("id"), QStringLiteral("h"));
    tolerant.insert(QStringLiteral("status"), QStringLiteral("failed"));
    tolerant.insert(QStringLiteral("timestampMs"), static_cast<double>(ts));
    tolerant.insert(QStringLiteral("targetName"), QStringLiteral("T"));
    tolerant.insert(QStringLiteral("firmwareName"), 42);
    tolerant.insert(QStringLiteral("sizeBytes"), QStringLiteral("big"));
    tolerant.insert(QStringLiteral("durationMs"), -5);
    tolerant.insert(QStringLiteral("bytesWritten"), QStringLiteral("many"));
    tolerant.insert(QStringLiteral("erase"), QStringLiteral("yes"));
    tolerant.insert(QStringLiteral("verify"), 0);
    tolerant.insert(QStringLiteral("reset"), false);
    tolerant.insert(QStringLiteral("baudRate"), QStringLiteral("9600"));
    tolerant.insert(QStringLiteral("sha256"), 123);
    tolerant.insert(QStringLiteral("error"), QJsonValue::Null);
    array.append(tolerant);

    writeRawFile(path, QJsonDocument(array).toJson(QJsonDocument::Compact));

    HistoryStore store(path);
    QCOMPARE(store.count(), 3);
    const QList<HistoryEntry> entries = store.entries();

    QCOMPARE(entries.at(0).id, QStringLiteral("a"));
    QCOMPARE(entries.at(0).firmwareName, QStringLiteral("fw-a.bin"));
    QCOMPARE(entries.at(0).sizeBytes, 1024);
    QCOMPARE(entries.at(0).durationMs, 2400);
    QCOMPARE(entries.at(0).bytesWritten, 1024);

    QCOMPARE(entries.at(1).id, QStringLiteral("g"));
    QCOMPARE(entries.at(1).status, QStringLiteral("cancelled"));
    QCOMPARE(entries.at(1).timestampMs, ts);
    QCOMPARE(entries.at(1).firmwareName, QString());
    QCOMPARE(entries.at(1).targetName, QString());
    QCOMPARE(entries.at(1).backend, QString());
    QCOMPARE(entries.at(1).format, QString());
    QCOMPARE(entries.at(1).sha256, QString());
    QCOMPARE(entries.at(1).sizeBytes, 0);
    QCOMPARE(entries.at(1).durationMs, 0);
    QCOMPARE(entries.at(1).bytesWritten, 0);
    QCOMPARE(entries.at(1).erase, true);
    QCOMPARE(entries.at(1).verify, true);
    QCOMPARE(entries.at(1).reset, true);
    QCOMPARE(entries.at(1).baudRate, 115200);

    QCOMPARE(entries.at(2).id, QStringLiteral("h"));
    QCOMPARE(entries.at(2).status, QStringLiteral("failed"));
    QCOMPARE(entries.at(2).targetName, QStringLiteral("T"));
    QCOMPARE(entries.at(2).firmwareName, QString());
    QCOMPARE(entries.at(2).sizeBytes, 0);
    QCOMPARE(entries.at(2).durationMs, 0);
    QCOMPARE(entries.at(2).bytesWritten, 0);
    QCOMPARE(entries.at(2).erase, true);
    QCOMPARE(entries.at(2).verify, true);
    QCOMPARE(entries.at(2).reset, false);
    QCOMPARE(entries.at(2).baudRate, 115200);
    QCOMPARE(entries.at(2).sha256, QString());
    QCOMPARE(entries.at(2).error, QString());
}

void TestHistory::capAppliedWhenLoading()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("history.json"));
    const qint64 base = fixedTimestamp();
    QJsonArray array;
    for (int i = 0; i < 210; ++i) {
        QJsonObject object;
        object.insert(QStringLiteral("id"), QStringLiteral("id-%1").arg(i));
        object.insert(QStringLiteral("status"), QStringLiteral("success"));
        object.insert(QStringLiteral("timestampMs"), static_cast<double>(base + i));
        object.insert(QStringLiteral("firmwareName"), QStringLiteral("fw-%1").arg(i));
        array.append(object);
    }
    writeRawFile(path, QJsonDocument(array).toJson(QJsonDocument::Compact));

    HistoryStore store(path);
    QCOMPARE(store.count(), 200);
    QCOMPARE(store.entries().first().firmwareName, QStringLiteral("fw-0"));
    QCOMPARE(store.entries().last().firmwareName, QStringLiteral("fw-199"));
}

void TestHistory::idAssignmentAndNormalization()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("history.json"));
    HistoryStore store(path);

    HistoryEntry first;
    first.firmwareName = QStringLiteral("raw.bin");
    first.status = QStringLiteral("weird");
    first.sizeBytes = -10;
    first.durationMs = -5;
    first.bytesWritten = -1;
    first.baudRate = 0;
    store.addEntry(first);

    HistoryEntry second;
    second.firmwareName = QStringLiteral("raw2.bin");
    second.status = QStringLiteral("success");
    second.timestampMs = fixedTimestamp();
    store.addEntry(second);

    QCOMPARE(store.count(), 2);
    const QList<HistoryEntry> entries = store.entries();
    // Newest first: the second (successful) entry is row 0; the first entry,
    // whose invalid fields were normalized, is row 1.
    QVERIFY(!entries.at(0).id.isEmpty());
    QVERIFY(!entries.at(1).id.isEmpty());
    QVERIFY(entries.at(0).id != entries.at(1).id);
    QVERIFY(entries.at(1).timestampMs > 0);
    QCOMPARE(entries.at(0).status, QStringLiteral("success"));
    QCOMPARE(entries.at(1).status, QStringLiteral("failed"));
    QCOMPARE(entries.at(1).sizeBytes, 0);
    QCOMPARE(entries.at(1).durationMs, 0);
    QCOMPARE(entries.at(1).bytesWritten, 0);
    QCOMPARE(entries.at(1).baudRate, 115200);
    QCOMPARE(entries.at(1).erase, true);
    QCOMPARE(entries.at(1).verify, true);
    QCOMPARE(entries.at(1).reset, true);

    // Normalized values persist and reload identically.
    HistoryStore reloaded(path);
    QCOMPARE(reloaded.count(), 2);
    QCOMPARE(reloaded.entries().at(0).id, entries.at(0).id);
    QCOMPARE(reloaded.entries().at(0).status, QStringLiteral("success"));
    QCOMPARE(reloaded.entries().at(1).id, entries.at(1).id);
    QCOMPARE(reloaded.entries().at(1).status, QStringLiteral("failed"));
    QCOMPARE(reloaded.entries().at(1).baudRate, 115200);
}

void TestHistory::localizedTextFollowsLocale()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    HistoryStore store(dir.filePath(QStringLiteral("history.json")));
    const qint64 base = fixedTimestamp();

    struct Sample {
        const char* name;
        qint64 durationMs;
        qint64 sizeBytes;
    };
    const Sample samples[] = {
        {"zero", 0, 512},
        {"subsecond", 500, 1024},
        {"seconds", 2400, 65536},
        {"minute", 60000, 1048576},
        {"minute-seconds", 65000, 1572864},
        {"hour", 3600000, 2097152},
        {"hour-minutes", 3700000, 1048576},
    };
    for (const Sample& sample : samples) {
        HistoryEntry entry = makeEntry(QStringLiteral("id-%1").arg(QString::fromLatin1(sample.name)),
                                       QString::fromLatin1(sample.name), QStringLiteral("success"), base);
        entry.durationMs = sample.durationMs;
        entry.sizeBytes = sample.sizeBytes;
        store.addEntry(entry);
    }

    const QLocale en(QStringLiteral("en_US"));
    const QLocale de(QStringLiteral("de_DE"));
    QLocale::setDefault(en);

    auto text = [&store](const char* name, int role) {
        const QModelIndex index = store.index(rowFor(store, QString::fromLatin1(name)), 0);
        return store.data(index, role).toString();
    };

    const QString expectedEn = expectedWhenText(base, en);
    QCOMPARE(text("seconds", HistoryStore::WhenTextRole), expectedEn);
    QVERIFY(!text("seconds", HistoryStore::WhenTextRole).isEmpty());
    QVERIFY(text("seconds", HistoryStore::WhenTextRole) != text("seconds", HistoryStore::TimestampIsoRole));
    QCOMPARE(text("zero", HistoryStore::DurationTextRole), QStringLiteral("<1 s"));
    QCOMPARE(text("subsecond", HistoryStore::DurationTextRole), QStringLiteral("<1 s"));
    QCOMPARE(text("seconds", HistoryStore::DurationTextRole), QStringLiteral("2.4 s"));
    QCOMPARE(text("minute", HistoryStore::DurationTextRole), QStringLiteral("1 min"));
    QCOMPARE(text("minute-seconds", HistoryStore::DurationTextRole), QStringLiteral("1 min 5 s"));
    QCOMPARE(text("hour", HistoryStore::DurationTextRole), QStringLiteral("1 h"));
    QCOMPARE(text("hour-minutes", HistoryStore::DurationTextRole), QStringLiteral("1 h 1 min"));
    QCOMPARE(text("zero", HistoryStore::SizeTextRole), QStringLiteral("512 B"));
    QCOMPARE(text("subsecond", HistoryStore::SizeTextRole), QStringLiteral("1.0 KB"));
    QCOMPARE(text("seconds", HistoryStore::SizeTextRole), QStringLiteral("64.0 KB"));
    QCOMPARE(text("minute", HistoryStore::SizeTextRole), QStringLiteral("1.0 MB"));
    QCOMPARE(text("minute-seconds", HistoryStore::SizeTextRole), QStringLiteral("1.5 MB"));
    QCOMPARE(text("hour", HistoryStore::SizeTextRole), QStringLiteral("2.0 MB"));

    // Switching the default locale updates all localized fields. The model
    // values are recomputed on demand; refreshLocalizedText() resets views.
    QLocale::setDefault(de);
    store.refreshLocalizedText();

    const QString expectedDe = expectedWhenText(base, de);
    QCOMPARE(text("seconds", HistoryStore::WhenTextRole), expectedDe);
    QVERIFY(text("seconds", HistoryStore::WhenTextRole) != expectedEn);
    QCOMPARE(text("zero", HistoryStore::DurationTextRole), QStringLiteral("<1 s"));
    QCOMPARE(text("seconds", HistoryStore::DurationTextRole), QStringLiteral("2,4 s"));
    QCOMPARE(text("minute-seconds", HistoryStore::DurationTextRole), QStringLiteral("1 min 5 s"));
    QCOMPARE(text("subsecond", HistoryStore::SizeTextRole), QStringLiteral("1,0 KB"));
    QCOMPARE(text("minute-seconds", HistoryStore::SizeTextRole), QStringLiteral("1,5 MB"));
    // Locale-independent fields are unchanged.
    QCOMPARE(text("seconds", HistoryStore::TimestampIsoRole), QStringLiteral("2026-12-15T11:45:00Z"));
    QCOMPARE(text("seconds", HistoryStore::Sha256ShortRole), QStringLiteral("0123456789ab"));

    QLocale::setDefault(en);
    store.refreshLocalizedText();
    QCOMPARE(text("seconds", HistoryStore::DurationTextRole), QStringLiteral("2.4 s"));
    QCOMPARE(text("seconds", HistoryStore::WhenTextRole), expectedEn);
}

void TestHistory::refreshLocalizedTextResetsModel()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    HistoryStore store(dir.filePath(QStringLiteral("history.json")));
    store.addEntry(makeEntry(QStringLiteral("a"), QStringLiteral("a.bin")));
    QSignalSpy resetSpy(&store, &QAbstractItemModel::modelReset);
    QSignalSpy countSpy(&store, &HistoryStore::countChanged);

    store.refreshLocalizedText();
    QCOMPARE(resetSpy.count(), 1);
    // Refreshing text is not a data change.
    QCOMPARE(countSpy.count(), 0);
    QCOMPARE(store.count(), 1);
    QCOMPARE(store.entries().first().id, QStringLiteral("a"));
}

void TestHistory::defaultStoragePath()
{
    const QString expectedDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    HistoryStore store;
    QCOMPARE(store.storagePath(), QDir(expectedDir).filePath(QStringLiteral("history.json")));
    QVERIFY(store.storagePath().endsWith(QStringLiteral("history.json")));
}

QTEST_GUILESS_MAIN(TestHistory)
#include "tst_history.moc"
