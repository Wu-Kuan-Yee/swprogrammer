// SPDX-License-Identifier: MIT
#include "core/backends/uf2backend.h"
#include "core/devices/devicediscovery.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>

#include <atomic>
#include <functional>

#if defined(Q_OS_UNIX) && !defined(Q_OS_WASM)
#include <unistd.h>
#endif

using namespace swp;

namespace {

const QByteArray kDefaultInfo =
    "UF2 Bootloader v3.0\n"
    "Model: RP2 Boot\n"
    "Board-ID: RPI-RP2\n"
    "Date: Jan  1 2024\n";

QByteArray makeUf2Data(qsizetype size)
{
    QByteArray data(size, '\0');
    for (qsizetype i = 0; i < size; ++i)
        data[i] = static_cast<char>((i * 31 + 7) & 0xFF);
    if (size >= 4) {
        data[0] = '\x50';
        data[1] = '\x4B';
        data[2] = '\x32';
        data[3] = '\x30';
    }
    return data;
}

FirmwareImage makeUf2Image(const QByteArray& sourceData, const QString& sourcePath)
{
    FirmwareImage image;
    image.format = FirmwareFormat::Uf2;
    image.sourcePath = sourcePath;
    image.sourceData = sourceData;
    FirmwareSegment segment;
    segment.address = 0x10000000ULL;
    segment.data = sourceData.isEmpty()
        ? QByteArray(1, '\0')
        : sourceData.left(qMin<qsizetype>(sourceData.size(), 256));
    image.segments.append(segment);
    return image;
}

FirmwareImage makeRawImage()
{
    FirmwareImage image;
    image.format = FirmwareFormat::Raw;
    image.sourcePath = QStringLiteral("/tmp/firmware.bin");
    FirmwareSegment segment;
    segment.address = 0x08000000ULL;
    segment.data = QByteArray(32, '\x5A');
    image.segments.append(segment);
    image.sourceData = segment.data;
    return image;
}

bool writeFile(const QString& path, const QByteArray& content)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const bool ok = file.write(content) == content.size();
    file.close();
    return ok;
}

QByteArray readFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

// A fake UF2 bootloader volume inside a temporary directory.
struct Volume {
    QTemporaryDir root;
    QString path;

    explicit Volume(const QByteArray& info = kDefaultInfo)
    {
        path = QDir(root.path()).filePath(QStringLiteral("volume"));
        QDir().mkpath(path);
        if (!info.isEmpty())
            writeFile(QDir(path).filePath(QStringLiteral("INFO_UF2.TXT")), info);
    }

    QString filePath(const QString& name) const { return QDir(path).filePath(name); }

    QStringList files() const
    {
        return QDir(path).entryList(
            QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
    }

    QStringList firmwareFiles() const
    {
        QStringList result;
        for (const QString& name : files()) {
            if (name != QStringLiteral("INFO_UF2.TXT"))
                result.append(name);
        }
        return result;
    }
};

struct Recording {
    QList<FlashProgress> progress;
    QList<LogEntry> logs;
    std::atomic_bool cancelled{false};
    std::function<void(const FlashProgress&)> onProgress;
};

FlashContext makeContext(const QString& volumePath, const FirmwareImage& image, Recording* recording)
{
    DeviceDescriptor device = DeviceDiscovery::simulatorDevice();
    device.id = QStringLiteral("uf2:") + volumePath;
    device.transport = TransportKind::Uf2Volume;
    device.volumePath = volumePath;

    FlashContext context;
    context.device = device;
    context.image = image;
    context.isCancelled = [recording]() { return recording->cancelled.load(); };
    context.progress = [recording](const FlashProgress& value) {
        recording->progress.append(value);
        if (recording->onProgress)
            recording->onProgress(value);
    };
    context.log = [recording](LogLevel level, const QString& message) {
        LogEntry entry;
        entry.level = level;
        entry.message = message;
        recording->logs.append(entry);
    };
    return context;
}

QStringList phaseTransitions(const QList<FlashProgress>& progress)
{
    QStringList transitions;
    for (const FlashProgress& value : progress) {
        const QString key = flashPhaseKey(value.phase);
        if (transitions.isEmpty() || transitions.last() != key)
            transitions.append(key);
    }
    return transitions;
}

bool overallIsMonotonic(const QList<FlashProgress>& progress)
{
    double last = -1.0;
    for (const FlashProgress& value : progress) {
        if (value.overallFraction < 0.0 || value.overallFraction > 1.0)
            return false;
        if (value.overallFraction + 1e-9 < last)
            return false;
        last = value.overallFraction;
    }
    return true;
}

bool hasLogContaining(const QList<LogEntry>& logs, const QString& needle, LogLevel* level = nullptr)
{
    for (const LogEntry& entry : logs) {
        if (entry.message.contains(needle)) {
            if (level)
                *level = entry.level;
            return true;
        }
    }
    return false;
}

QList<FlashProgress> progressInPhase(const QList<FlashProgress>& progress, FlashPhase phase)
{
    QList<FlashProgress> result;
    for (const FlashProgress& value : progress) {
        if (value.phase == phase)
            result.append(value);
    }
    return result;
}

} // namespace

class TestUf2Backend : public QObject {
    Q_OBJECT

private slots:
    void capabilitiesAndKind();
    void supportsImage();
    void readVolumeInfoParsing();
    void readVolumeInfoErrors();
    void readVolumeInfoRequiresExactCase();
    void successfulCopy();
    void filenameSanitization_data();
    void filenameSanitization();
    void collisionAvoidance();
    void collisionLimit();
    void missingVolumeAndInfoErrors();
    void rejectsNonUf2Image();
    void rejectsEmptySourceData();
    void cancelledBeforeStart();
    void cancelMidCopyRemovesPartialFile();
    void volumeDisappearsAfterCopyIsSuccess();
    void writeFailureOnReadOnlyVolume();
};

void TestUf2Backend::capabilitiesAndKind()
{
    Uf2Backend backend;
    QCOMPARE(backend.kind(), BackendKind::Uf2);
    const BackendCapabilities caps = backend.capabilities();
    QVERIFY(!caps.erase);
    QVERIFY(!caps.verify);
    QVERIFY(!caps.reset);
    QVERIFY(!caps.rawAddress);
    QVERIFY(caps.requiresUf2);

    const BackendCapabilities expected = backendCapabilities(BackendKind::Uf2);
    QCOMPARE(caps.erase, expected.erase);
    QCOMPARE(caps.verify, expected.verify);
    QCOMPARE(caps.reset, expected.reset);
    QCOMPARE(caps.rawAddress, expected.rawAddress);
    QCOMPARE(caps.requiresUf2, expected.requiresUf2);
}

void TestUf2Backend::supportsImage()
{
    Uf2Backend backend;

    QString reason;
    QVERIFY(backend.supportsImage(makeUf2Image(makeUf2Data(512), QStringLiteral("/tmp/fw.uf2")), &reason));

    // Non-UF2 containers are rejected with an actionable, translated reason.
    FirmwareImage raw = makeRawImage();
    reason.clear();
    QVERIFY(!backend.supportsImage(raw, &reason));
    QCOMPARE(reason, QStringLiteral("The selected target only accepts UF2 images."));

    FirmwareImage elf = makeUf2Image(makeUf2Data(512), QStringLiteral("/tmp/fw.elf"));
    elf.format = FirmwareFormat::Elf;
    reason.clear();
    QVERIFY(!backend.supportsImage(elf, &reason));
    QVERIFY(!reason.isEmpty());

    FirmwareImage invalid;
    reason.clear();
    QVERIFY(!backend.supportsImage(invalid, &reason));
    QVERIFY(!reason.isEmpty());

    FirmwareImage emptyData = makeUf2Image(QByteArray(), QStringLiteral("/tmp/fw.uf2"));
    QVERIFY(emptyData.isValid());
    reason.clear();
    QVERIFY(!backend.supportsImage(emptyData, &reason));
    QVERIFY(!reason.isEmpty());
    QVERIFY(!reason.contains(QStringLiteral("only accepts")));
}

void TestUf2Backend::readVolumeInfoParsing()
{
    Volume volume("UF2 Bootloader v3.0\r\n"
                  "Model:   RP2 Boot   \r\n"
                  "Board-ID:\tRPI-RP2\t\r\n"
                  "Date: Jan  1 2024\r\n");

    QString boardId = QStringLiteral("stale");
    QString model = QStringLiteral("stale");
    QVERIFY(Uf2Backend::readVolumeInfo(volume.path, &boardId, &model));
    QCOMPARE(boardId, QStringLiteral("RPI-RP2"));
    QCOMPARE(model, QStringLiteral("RP2 Boot"));

    // A trailing separator must not confuse the lookup.
    boardId.clear();
    model.clear();
    QVERIFY(Uf2Backend::readVolumeInfo(volume.path + QLatin1Char('/'), &boardId, &model));
    QCOMPARE(boardId, QStringLiteral("RPI-RP2"));
    QCOMPARE(model, QStringLiteral("RP2 Boot"));

    // Keys without a value or with other labels are ignored; colons in values
    // are preserved after the first separator.
    Volume custom("UF2 Bootloader v1.0\n"
                  "Board-ID:\n"
                  "Model: Custom: Board\n"
                  "Other: ignored\n");
    boardId = QStringLiteral("stale");
    model = QStringLiteral("stale");
    QVERIFY(Uf2Backend::readVolumeInfo(custom.path, &boardId, &model));
    QVERIFY(boardId.isEmpty());
    QCOMPARE(model, QStringLiteral("Custom: Board"));

    // A readable INFO_UF2.TXT without any recognised fields is still a valid
    // bootloader volume.
    Volume minimal("UF2 Bootloader v1.0\n");
    boardId = QStringLiteral("stale");
    model = QStringLiteral("stale");
    QVERIFY(Uf2Backend::readVolumeInfo(minimal.path, &boardId, &model));
    QVERIFY(boardId.isEmpty());
    QVERIFY(model.isEmpty());

    // Empty files count as present and readable.
    Volume emptyFile{QByteArray()};
    QVERIFY(writeFile(emptyFile.filePath(QStringLiteral("INFO_UF2.TXT")), QByteArray()));
    boardId = QStringLiteral("stale");
    model = QStringLiteral("stale");
    QVERIFY(Uf2Backend::readVolumeInfo(emptyFile.path, &boardId, &model));
    QVERIFY(boardId.isEmpty());
    QVERIFY(model.isEmpty());

    // Null output pointers are allowed.
    QVERIFY(Uf2Backend::readVolumeInfo(emptyFile.path));
}

void TestUf2Backend::readVolumeInfoErrors()
{
    QString boardId = QStringLiteral("stale");
    QString model = QStringLiteral("stale");

    QVERIFY(!Uf2Backend::readVolumeInfo(QString(), &boardId, &model));
    QVERIFY(boardId.isEmpty());
    QVERIFY(model.isEmpty());

    QTemporaryDir root;
    QVERIFY(root.isValid());

    const QString missing = QDir(root.path()).filePath(QStringLiteral("does-not-exist"));
    QVERIFY(!Uf2Backend::readVolumeInfo(missing, &boardId, &model));

    // A volume without INFO_UF2.TXT is not a UF2 bootloader.
    Volume noInfo{QByteArray()};
    QVERIFY(!Uf2Backend::readVolumeInfo(noInfo.path, &boardId, &model));
    QVERIFY(boardId.isEmpty());
    QVERIFY(model.isEmpty());

    // A regular file is not a volume.
    const QString plainFile = QDir(root.path()).filePath(QStringLiteral("plain.txt"));
    QVERIFY(writeFile(plainFile, "not a directory"));
    QVERIFY(!Uf2Backend::readVolumeInfo(plainFile, &boardId, &model));

    // INFO_UF2.TXT must be a file, not a directory.
    Volume dirInfo{QByteArray()};
    QVERIFY(QDir(dirInfo.path).mkpath(QStringLiteral("INFO_UF2.TXT")));
    QVERIFY(!Uf2Backend::readVolumeInfo(dirInfo.path, &boardId, &model));
}

void TestUf2Backend::readVolumeInfoRequiresExactCase()
{
    Volume volume{QByteArray()};
    // Only a lower-case variant exists. Case-insensitive host file systems would
    // happily open it by the canonical name, so the lookup must check the exact
    // directory entry that a UF2 bootloader would expose.
    QVERIFY(writeFile(volume.filePath(QStringLiteral("info_uf2.txt")), kDefaultInfo));
    QVERIFY(!Uf2Backend::readVolumeInfo(volume.path));

    volume = Volume();
    QVERIFY(Uf2Backend::readVolumeInfo(volume.path));
}

void TestUf2Backend::successfulCopy()
{
    Volume volume;
    QVERIFY(volume.root.isValid());
    const QByteArray data = makeUf2Data(200 * 1024 + 37);
    const FirmwareImage image = makeUf2Image(data, QStringLiteral("/tmp/build/firmware.uf2"));
    Recording recording;

    Uf2Backend backend;
    QElapsedTimer wall;
    wall.start();
    const FlashResult result = backend.flash(makeContext(volume.path, image, &recording));
    const qint64 elapsed = wall.elapsed();

    QVERIFY(result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.isEmpty());
    QVERIFY(!result.summary.isEmpty());
    QCOMPARE(result.bytesWritten, static_cast<quint64>(data.size()));
    QCOMPARE(result.bytesVerified, quint64(0));
    QVERIFY(result.elapsedMs > 0);

    // The post-copy wait for the bootloader dominates this small transfer.
    QVERIFY2(elapsed >= 120, qPrintable(QStringLiteral("elapsed %1 ms").arg(elapsed)));
    QVERIFY2(elapsed <= 3000, qPrintable(QStringLiteral("elapsed %1 ms").arg(elapsed)));

    const QStringList files = volume.files();
    QCOMPARE(files, QStringList({QStringLiteral("INFO_UF2.TXT"), QStringLiteral("firmware.uf2")}));
    QCOMPARE(readFile(volume.filePath(QStringLiteral("firmware.uf2"))), data);

    QCOMPARE(phaseTransitions(recording.progress),
             QStringList({QStringLiteral("preparing"), QStringLiteral("writing"),
                          QStringLiteral("resetting"), QStringLiteral("completed")}));
    QVERIFY(overallIsMonotonic(recording.progress));

    const FlashProgress& first = recording.progress.first();
    const FlashProgress& last = recording.progress.last();
    QCOMPARE(first.phase, FlashPhase::Preparing);
    QCOMPARE(first.overallFraction, 0.0);
    QCOMPARE(last.phase, FlashPhase::Completed);
    QCOMPARE(last.overallFraction, 1.0);
    QCOMPARE(last.phaseFraction, 1.0);
    QCOMPARE(last.bytesDone, static_cast<quint64>(data.size()));
    QCOMPARE(last.bytesTotal, static_cast<quint64>(data.size()));
    QCOMPARE(last.etaSeconds, 0);
    QVERIFY(last.bytesPerSecond > 0.0);
    QVERIFY(!last.indeterminate);

    for (const FlashProgress& value : recording.progress) {
        QVERIFY(value.overallFraction >= 0.0 && value.overallFraction <= 1.0);
        QVERIFY(value.phaseFraction >= 0.0 && value.phaseFraction <= 1.0);
        QCOMPARE(value.bytesTotal, static_cast<quint64>(data.size()));
        QVERIFY(value.bytesDone <= static_cast<quint64>(data.size()));
        QVERIFY(!value.indeterminate);
    }

    const QList<FlashProgress> writing = progressInPhase(recording.progress, FlashPhase::Writing);
    QVERIFY(writing.size() >= 2);
    QCOMPARE(writing.first().bytesDone, quint64(0));
    QCOMPARE(writing.first().overallFraction, 0.05);
    QCOMPARE(writing.last().bytesDone, static_cast<quint64>(data.size()));
    QCOMPARE(writing.last().overallFraction, 0.95);
    QVERIFY(writing.last().etaSeconds == 0);
    bool writeBytesIncrease = true;
    quint64 previous = 0;
    for (const FlashProgress& value : writing) {
        if (value.bytesDone < previous)
            writeBytesIncrease = false;
        previous = value.bytesDone;
    }
    QVERIFY(writeBytesIncrease);

    const QList<FlashProgress> resetting = progressInPhase(recording.progress, FlashPhase::Resetting);
    QVERIFY(!resetting.isEmpty());
    QCOMPARE(resetting.first().overallFraction, 0.95);
    QCOMPARE(resetting.last().bytesDone, static_cast<quint64>(data.size()));

    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Preparing UF2 volume at")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("UF2 bootloader detected: RPI-RP2.")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Writing firmware.uf2")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Firmware copied to the UF2 volume.")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Waiting for the bootloader to reboot.")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("The bootloader will reboot when ready.")));
    LogLevel successLevel = LogLevel::Info;
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("UF2 transfer completed successfully."), &successLevel));
    QCOMPARE(successLevel, LogLevel::Success);
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("rebooted after receiving")));
}

void TestUf2Backend::filenameSanitization_data()
{
    QTest::addColumn<QString>("sourcePath");
    QTest::addColumn<QString>("expectedName");

    QTest::newRow("plain") << QStringLiteral("/tmp/build/firmware.uf2") << QStringLiteral("firmware.uf2");
    QTest::newRow("spaces and parens") << QStringLiteral("/tmp/build/My Firmware (v2).UF2") << QStringLiteral("My_Firmware_v2.uf2");
    QTest::newRow("empty source") << QString() << QStringLiteral("firmware.uf2");
    QTest::newRow("non-uf2 extension") << QStringLiteral("/tmp/build/app.bin") << QStringLiteral("firmware.uf2");
    QTest::newRow("dot only") << QStringLiteral("/tmp/build/.uf2") << QStringLiteral("firmware.uf2");
    QTest::newRow("punctuation only") << QStringLiteral("/tmp/build/---.uf2") << QStringLiteral("firmware.uf2");
    QTest::newRow("non-ascii") << QStringLiteral("/tmp/build/固件.uf2") << QStringLiteral("firmware.uf2");
    QTest::newRow("traversal") << QStringLiteral("/tmp/build/../../evil.uf2") << QStringLiteral("evil.uf2");
    QTest::newRow("dotted name") << QStringLiteral("/tmp/build/fw.1.2.uf2") << QStringLiteral("fw.1.2.uf2");
    QTest::newRow("windows path") << QStringLiteral("C:/build/My App.uf2") << QStringLiteral("My_App.uf2");
    QTest::newRow("long name") << (QStringLiteral("/tmp/build/") + QString(160, QLatin1Char('a')) + QStringLiteral(".uf2"))
                               << (QString(100, QLatin1Char('a')) + QStringLiteral(".uf2"));
}

void TestUf2Backend::filenameSanitization()
{
    QFETCH(QString, sourcePath);
    QFETCH(QString, expectedName);

    Volume volume;
    QVERIFY(volume.root.isValid());
    const QByteArray data = makeUf2Data(512);
    Recording recording;

    Uf2Backend backend;
    const FlashResult result = backend.flash(
        makeContext(volume.path, makeUf2Image(data, sourcePath), &recording));

    QVERIFY2(result.success, qPrintable(result.error));
    QVERIFY(result.error.isEmpty());
    const QStringList firmware = volume.firmwareFiles();
    QCOMPARE(firmware, QStringList({expectedName}));
    QCOMPARE(readFile(volume.filePath(expectedName)), data);
    QVERIFY(!expectedName.contains(QLatin1Char('/')));
    QVERIFY(!expectedName.contains(QLatin1Char('\\')));
    QVERIFY(expectedName.endsWith(QStringLiteral(".uf2")));
    // Nothing may be written outside the volume root.
    QCOMPARE(QDir(volume.root.path()).entryList(
                 QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name),
             QStringList());
}

void TestUf2Backend::collisionAvoidance()
{
    Volume volume;
    QVERIFY(volume.root.isValid());
    QVERIFY(writeFile(volume.filePath(QStringLiteral("firmware.uf2")), "existing-0"));
    QVERIFY(writeFile(volume.filePath(QStringLiteral("firmware_1.uf2")), "existing-1"));

    const QByteArray firstData = makeUf2Data(1024);
    Recording firstRecording;
    Uf2Backend backend;
    FlashResult result = backend.flash(makeContext(
        volume.path, makeUf2Image(firstData, QStringLiteral("/tmp/fw/firmware.uf2")), &firstRecording));
    QVERIFY2(result.success, qPrintable(result.error));

    QCOMPARE(volume.firmwareFiles(),
             QStringList({QStringLiteral("firmware.uf2"), QStringLiteral("firmware_1.uf2"),
                          QStringLiteral("firmware_2.uf2")}));
    QCOMPARE(readFile(volume.filePath(QStringLiteral("firmware.uf2"))), QByteArray("existing-0"));
    QCOMPARE(readFile(volume.filePath(QStringLiteral("firmware_1.uf2"))), QByteArray("existing-1"));
    QCOMPARE(readFile(volume.filePath(QStringLiteral("firmware_2.uf2"))), firstData);
    QVERIFY(hasLogContaining(firstRecording.logs, QStringLiteral("Writing firmware_2.uf2")));

    const QByteArray secondData = makeUf2Data(2048);
    Recording secondRecording;
    result = backend.flash(makeContext(
        volume.path, makeUf2Image(secondData, QStringLiteral("/tmp/fw/firmware.uf2")), &secondRecording));
    QVERIFY2(result.success, qPrintable(result.error));
    QCOMPARE(volume.firmwareFiles().last(), QStringLiteral("firmware_3.uf2"));
    QCOMPARE(readFile(volume.filePath(QStringLiteral("firmware_3.uf2"))), secondData);

    const QByteArray fallbackData = makeUf2Data(768);
    Recording fallbackRecording;
    result = backend.flash(makeContext(
        volume.path, makeUf2Image(fallbackData, QString()), &fallbackRecording));
    QVERIFY2(result.success, qPrintable(result.error));
    QCOMPARE(volume.firmwareFiles().last(), QStringLiteral("firmware_4.uf2"));
    QCOMPARE(readFile(volume.filePath(QStringLiteral("firmware_4.uf2"))), fallbackData);
}

void TestUf2Backend::collisionLimit()
{
    Volume volume;
    QVERIFY(volume.root.isValid());
    QVERIFY(writeFile(volume.filePath(QStringLiteral("firmware.uf2")), "existing"));
    for (int suffix = 1; suffix <= 99; ++suffix) {
        QVERIFY(writeFile(volume.filePath(QStringLiteral("firmware_%1.uf2").arg(suffix)), "existing"));
    }

    Recording recording;
    Uf2Backend backend;
    QElapsedTimer wall;
    wall.start();
    const FlashResult result = backend.flash(makeContext(
        volume.path, makeUf2Image(makeUf2Data(512), QStringLiteral("/tmp/fw/firmware.uf2")), &recording));

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.contains(QStringLiteral("same name")));
    QVERIFY(result.error.contains(QStringLiteral("firmware")) || result.error.contains(QStringLiteral("UF2")));
    QCOMPARE(result.bytesWritten, quint64(0));
    QVERIFY(wall.elapsed() < 1000);
    QCOMPARE(recording.progress.last().phase, FlashPhase::Failed);
    QCOMPARE(recording.progress.last().overallFraction, 0.0);
    QVERIFY(recording.logs.last().level == LogLevel::Error);
    // The volume still contains only the pre-existing files.
    QCOMPARE(volume.firmwareFiles().size(), 100);
    QCOMPARE(readFile(volume.filePath(QStringLiteral("firmware.uf2"))), QByteArray("existing"));
}

void TestUf2Backend::missingVolumeAndInfoErrors()
{
    Uf2Backend backend;
    const QByteArray data = makeUf2Data(512);
    const FirmwareImage image = makeUf2Image(data, QStringLiteral("/tmp/fw/firmware.uf2"));

    {
        Recording recording;
        const FlashResult result = backend.flash(makeContext(QString(), image, &recording));
        QVERIFY(!result.success);
        QVERIFY(!result.cancelled);
        QVERIFY(!result.error.isEmpty());
        QCOMPARE(result.bytesWritten, quint64(0));
        QCOMPARE(recording.progress.last().phase, FlashPhase::Failed);
        QCOMPARE(recording.progress.last().bytesTotal, static_cast<quint64>(data.size()));
        QVERIFY(recording.logs.last().level == LogLevel::Error);
    }

    {
        Recording recording;
        const FlashResult result = backend.flash(makeContext(QStringLiteral("/nonexistent/uf2-volume-xyz"), image, &recording));
        QVERIFY(!result.success);
        QVERIFY(!result.cancelled);
        QVERIFY(!result.error.isEmpty());
        QCOMPARE(recording.progress.last().phase, FlashPhase::Failed);
    }

    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString plainFile = QDir(root.path()).filePath(QStringLiteral("file.txt"));
        QVERIFY(writeFile(plainFile, "not a volume"));
        Recording recording;
        const FlashResult result = backend.flash(makeContext(plainFile, image, &recording));
        QVERIFY(!result.success);
        QVERIFY(!result.error.isEmpty());
        QCOMPARE(recording.progress.last().phase, FlashPhase::Failed);
    }

    {
        Volume volume{QByteArray()}; // exists but has no INFO_UF2.TXT
        Recording recording;
        const FlashResult result = backend.flash(makeContext(volume.path, image, &recording));
        QVERIFY(!result.success);
        QVERIFY(!result.cancelled);
        QVERIFY(result.error.contains(QStringLiteral("INFO_UF2.TXT")));
        QCOMPARE(result.bytesWritten, quint64(0));
        QCOMPARE(volume.files(), QStringList());
        QCOMPARE(recording.progress.last().phase, FlashPhase::Failed);
        QVERIFY(recording.logs.last().level == LogLevel::Error);
    }

    {
        Volume volume{QByteArray()};
        QVERIFY(QDir(volume.path).mkpath(QStringLiteral("INFO_UF2.TXT")));
        Recording recording;
        const FlashResult result = backend.flash(makeContext(volume.path, image, &recording));
        QVERIFY(!result.success);
        QVERIFY(result.error.contains(QStringLiteral("INFO_UF2.TXT")));
        QCOMPARE(volume.firmwareFiles(), QStringList());
    }
}

void TestUf2Backend::rejectsNonUf2Image()
{
    Volume volume;
    QVERIFY(volume.root.isValid());
    Recording recording;

    Uf2Backend backend;
    const FlashResult result = backend.flash(makeContext(volume.path, makeRawImage(), &recording));

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QCOMPARE(result.error, QStringLiteral("The selected target only accepts UF2 images."));
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(volume.files(), QStringList({QStringLiteral("INFO_UF2.TXT")}));
    QCOMPARE(recording.progress.last().phase, FlashPhase::Failed);
    QVERIFY(recording.logs.last().level == LogLevel::Error);
    QVERIFY(recording.logs.last().message.contains(QStringLiteral("UF2")));
}

void TestUf2Backend::rejectsEmptySourceData()
{
    Volume volume;
    QVERIFY(volume.root.isValid());
    const FirmwareImage image = makeUf2Image(QByteArray(), QStringLiteral("/tmp/fw/firmware.uf2"));
    QVERIFY(image.isValid());
    Recording recording;

    Uf2Backend backend;
    const FlashResult result = backend.flash(makeContext(volume.path, image, &recording));

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(!result.error.isEmpty());
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(volume.files(), QStringList({QStringLiteral("INFO_UF2.TXT")}));
    QCOMPARE(recording.progress.last().phase, FlashPhase::Failed);
}

void TestUf2Backend::cancelledBeforeStart()
{
    Volume volume;
    QVERIFY(volume.root.isValid());
    const QByteArray data = makeUf2Data(256 * 1024);
    Recording recording;
    recording.cancelled.store(true);

    Uf2Backend backend;
    QElapsedTimer wall;
    wall.start();
    const FlashResult result = backend.flash(makeContext(
        volume.path, makeUf2Image(data, QStringLiteral("/tmp/fw/firmware.uf2")), &recording));
    const qint64 elapsed = wall.elapsed();

    QVERIFY2(elapsed < 200, qPrintable(QStringLiteral("elapsed %1 ms").arg(elapsed)));
    QVERIFY(result.cancelled);
    QVERIFY(!result.success);
    QVERIFY(result.error.isEmpty());
    QVERIFY(!result.summary.isEmpty());
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(volume.files(), QStringList({QStringLiteral("INFO_UF2.TXT")}));
    QCOMPARE(recording.progress.last().phase, FlashPhase::Cancelled);
    QCOMPARE(recording.progress.last().overallFraction, 0.0);
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Transfer cancelled.")));
}

void TestUf2Backend::cancelMidCopyRemovesPartialFile()
{
    Volume volume;
    QVERIFY(volume.root.isValid());
    const QByteArray data = makeUf2Data(8 * 1024 * 1024);
    Recording recording;
    QElapsedTimer cancelTimer;
    recording.onProgress = [&recording, &cancelTimer](const FlashProgress& value) {
        if (value.phase == FlashPhase::Writing && value.bytesDone > 0 && !recording.cancelled.load()) {
            cancelTimer.start();
            recording.cancelled.store(true);
        }
    };

    Uf2Backend backend;
    QElapsedTimer wall;
    wall.start();
    const FlashResult result = backend.flash(makeContext(
        volume.path, makeUf2Image(data, QStringLiteral("/tmp/fw/firmware.uf2")), &recording));
    const qint64 elapsed = wall.elapsed();

    QVERIFY(result.cancelled);
    QVERIFY(!result.success);
    QVERIFY(result.error.isEmpty());
    QVERIFY(!result.summary.isEmpty());
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(result.bytesVerified, quint64(0));
    QVERIFY2(cancelTimer.isValid(), "expected a writing progress update with bytes");
    QVERIFY2(cancelTimer.elapsed() < 250, qPrintable(QStringLiteral("cancel took %1 ms").arg(cancelTimer.elapsed())));
    QVERIFY2(elapsed < 2000, qPrintable(QStringLiteral("elapsed %1 ms").arg(elapsed)));

    // The partial firmware file must be cleaned up, leaving only volume metadata.
    QCOMPARE(volume.files(), QStringList({QStringLiteral("INFO_UF2.TXT")}));

    QVERIFY(overallIsMonotonic(recording.progress));
    QCOMPARE(recording.progress.last().phase, FlashPhase::Cancelled);
    QCOMPARE(recording.progress.last().etaSeconds, -1);
    QVERIFY(recording.progress.last().overallFraction < 1.0);
    QCOMPARE(recording.progress.last().bytesTotal, static_cast<quint64>(data.size()));
    QVERIFY(recording.progress.last().bytesDone > 0);
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Transfer cancelled.")));
    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("Removed the partial file from the UF2 volume.")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("UF2 transfer completed successfully.")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("Wait")));
}

void TestUf2Backend::volumeDisappearsAfterCopyIsSuccess()
{
    Volume volume;
    QVERIFY(volume.root.isValid());
    const QByteArray data = makeUf2Data(64 * 1024);
    Recording recording;
    bool removed = false;
    recording.onProgress = [&volume, &removed](const FlashProgress& value) {
        // Simulate a bootloader that reboots as soon as the file is complete.
        if (value.phase == FlashPhase::Resetting && !removed) {
            QDir(volume.path).removeRecursively();
            removed = true;
        }
    };

    Uf2Backend backend;
    QElapsedTimer wall;
    wall.start();
    const FlashResult result = backend.flash(makeContext(
        volume.path, makeUf2Image(data, QStringLiteral("/tmp/fw/firmware.uf2")), &recording));
    const qint64 elapsed = wall.elapsed();

    QVERIFY(removed);
    QVERIFY(result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.bytesWritten, static_cast<quint64>(data.size()));
    QCOMPARE(result.bytesVerified, quint64(0));
    QVERIFY2(elapsed < 1500, qPrintable(QStringLiteral("elapsed %1 ms").arg(elapsed)));
    QVERIFY(!QFileInfo::exists(volume.path));

    QVERIFY(hasLogContaining(recording.logs, QStringLiteral("The bootloader rebooted after receiving the firmware.")));
    QVERIFY(!hasLogContaining(recording.logs, QStringLiteral("The bootloader will reboot when ready.")));
    QVERIFY(overallIsMonotonic(recording.progress));
    QCOMPARE(recording.progress.last().phase, FlashPhase::Completed);
    QCOMPARE(recording.progress.last().overallFraction, 1.0);
    QCOMPARE(recording.progress.last().bytesDone, static_cast<quint64>(data.size()));
}

void TestUf2Backend::writeFailureOnReadOnlyVolume()
{
#if defined(Q_OS_UNIX) && !defined(Q_OS_WASM)
    if (::geteuid() == 0)
        QSKIP("Permission checks are bypassed when running as root");
    Volume volume;
    QVERIFY(volume.root.isValid());
    const QFileDevice::Permissions readOnly =
        QFileDevice::ReadOwner | QFileDevice::ExeOwner
        | QFileDevice::ReadGroup | QFileDevice::ExeGroup
        | QFileDevice::ReadOther | QFileDevice::ExeOther;
    QVERIFY(QFile::setPermissions(volume.path, readOnly));

    Recording recording;
    Uf2Backend backend;
    const FlashResult result = backend.flash(makeContext(
        volume.path, makeUf2Image(makeUf2Data(512), QStringLiteral("/tmp/fw/firmware.uf2")), &recording));

    const QFileDevice::Permissions writable =
        QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
        | QFileDevice::ReadGroup | QFileDevice::ExeGroup
        | QFileDevice::ReadOther | QFileDevice::ExeOther;
    QFile::setPermissions(volume.path, writable);

    QVERIFY(!result.success);
    QVERIFY(!result.cancelled);
    QVERIFY(!result.error.isEmpty());
    QVERIFY(result.error.contains(QStringLiteral("Could not create")) || result.error.contains(QStringLiteral("Could not write")));
    QCOMPARE(result.bytesWritten, quint64(0));
    QCOMPARE(volume.firmwareFiles(), QStringList());
    QCOMPARE(recording.progress.last().phase, FlashPhase::Failed);
    QVERIFY(recording.logs.last().level == LogLevel::Error);
#else
    QSKIP("Read-only directory semantics differ on this platform");
#endif
}

QTEST_GUILESS_MAIN(TestUf2Backend)
#include "tst_uf2backend.moc"
