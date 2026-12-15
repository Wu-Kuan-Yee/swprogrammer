// SPDX-License-Identifier: MIT
#include "app/appcontroller.h"

#include "app/historystore.h"
#include "app/languagemanager.h"
#include "app/logmodel.h"
#include "app/settings.h"
#include "app/thememanager.h"
#include "core/backends/backendkind.h"
#include "core/backends/backendregistry.h"
#include "core/backends/flashbackend.h"
#include "core/devices/devicediscovery.h"
#include "core/firmware/firmwareimage.h"
#include "core/firmware/firmwareloader.h"
#include "core/flash/flashengine.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFuture>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QMetaType>
#include <QSet>
#include <QSysInfo>
#include <QTimer>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <functional>

namespace {

constexpr int kScanIntervalMs = 3000;
constexpr int kRescanDebounceMs = 250;
constexpr int kMaxSpeedSamples = 40;
constexpr qint64 kSpeedSampleIntervalMs = 100;
constexpr int kSimulatorSpeedKBps = 160;
constexpr int kMaxRawBaseHexDigits = 16;
constexpr quint64 kDefaultRawBase = 0x08000000ULL;

QString formatHex(quint64 value, int digits)
{
    return QStringLiteral("0x") + QString::number(value, 16).toUpper().rightJustified(digits, QLatin1Char('0'));
}

// Addresses are shown with at least 8 hex digits (32-bit targets); 64-bit
// addresses use all 16 digits so no information is silently truncated.
QString formatAddress(quint64 value)
{
    return formatHex(value, value <= 0xFFFFFFFFULL ? 8 : 16);
}

bool isHexDigit(QChar ch)
{
    const ushort code = ch.unicode();
    return (code >= '0' && code <= '9') || (code >= 'a' && code <= 'f') || (code >= 'A' && code <= 'F');
}

// Accepts an optional 0x prefix followed by 1-16 hex digits. Anything else
// (signs, whitespace inside the number, overflow) is rejected.
bool parseHexAddress(const QString& text, quint64* out)
{
    QString digits = text.trimmed();
    if (digits.startsWith(QLatin1String("0x"), Qt::CaseInsensitive))
        digits = digits.mid(2);
    if (digits.isEmpty() || digits.size() > kMaxRawBaseHexDigits)
        return false;
    for (const QChar ch : digits) {
        if (!isHexDigit(ch))
            return false;
    }
    bool ok = false;
    const quint64 value = digits.toULongLong(&ok, 16);
    if (!ok)
        return false;
    if (out)
        *out = value;
    return true;
}

quint64 defaultRawBaseForProtocol(const QString& protocol)
{
    // AVR flash starts at address zero; every other supported target family
    // maps flash at 0x08000000 until the user overrides the load address.
    return protocol == QStringLiteral("stk500") ? 0x00000000ULL : kDefaultRawBase;
}

QStringList protocolOptionsForTransport(swp::TransportKind transport)
{
    switch (transport) {
    case swp::TransportKind::Serial:
        return {QStringLiteral("stm32"), QStringLiteral("stk500")};
    case swp::TransportKind::Uf2Volume:
        return {QStringLiteral("uf2")};
    case swp::TransportKind::OpenOcd:
        return {QStringLiteral("openocd")};
    case swp::TransportKind::Simulator:
        return {QStringLiteral("simulator")};
    }
    return {};
}

QString suggestedProtocolFor(const swp::DeviceDescriptor& descriptor)
{
    const QStringList options = protocolOptionsForTransport(descriptor.transport);
    const QString hinted = descriptor.metadata.value(QStringLiteral("suggestedProtocol")).toString().trimmed().toLower();
    if (options.contains(hinted))
        return hinted;
    if (descriptor.transport == swp::TransportKind::Serial)
        return QStringLiteral("stm32");
    return options.isEmpty() ? QString() : options.first();
}

QString imageDisplayName(const swp::FirmwareImage& image)
{
    if (image.sourcePath.isEmpty())
        return {};
    const QString name = QFileInfo(image.sourcePath).fileName();
    return name.isEmpty() ? image.sourcePath : name;
}

QVariantMap deviceToMap(const swp::DeviceDescriptor& descriptor)
{
    QVariantMap map;
    map.insert(QStringLiteral("id"), descriptor.id);
    map.insert(QStringLiteral("name"), descriptor.displayName);
    map.insert(QStringLiteral("detail"), descriptor.detail);
    map.insert(QStringLiteral("transport"), swp::transportKindKey(descriptor.transport));
    map.insert(QStringLiteral("portName"), descriptor.portName);
    map.insert(QStringLiteral("boardId"), descriptor.boardId);
    map.insert(QStringLiteral("vendorId"),
               descriptor.hasVendorIds ? formatHex(descriptor.vendorId, 4) : QString());
    map.insert(QStringLiteral("productId"),
               descriptor.hasVendorIds ? formatHex(descriptor.productId, 4) : QString());
    map.insert(QStringLiteral("serialNumber"), descriptor.serialNumber);
    map.insert(QStringLiteral("manufacturer"), descriptor.manufacturer);
    map.insert(QStringLiteral("available"), descriptor.available);
    map.insert(QStringLiteral("suggestedProtocol"), suggestedProtocolFor(descriptor));
    map.insert(QStringLiteral("toolPath"), descriptor.toolPath);
    return map;
}

struct ScanOutcome {
    quint64 generation = 0;
    swp::DiscoveryResult result;
};

struct LoadOutcome {
    quint64 generation = 0;
    QString requestedPath;
    swp::FirmwareImage image;
};

} // namespace

class AppController::Private {
public:
    AppController* q = nullptr;
    Settings* settings = nullptr;
    ThemeManager* theme = nullptr;
    LanguageManager* language = nullptr;
    HistoryStore* history = nullptr;
    swp::FlashEngine* engine = nullptr;
    LogModel* log = nullptr;

    // Targets
    QList<swp::DeviceDescriptor> descriptors;
    QVariantList devices;
    QString selectedDeviceId;
    QString protocol;
    bool scanning = false;

    // Options
    bool erase = true;
    bool verify = true;
    bool reset = true;
    int baud = 115200;
    QString adapter;
    QString target;
    QString transport;
    QString openOcdExecutable;
    QString openOcdDetected;

    // Firmware
    swp::FirmwareImage image;
    bool loading = false;
    QString firmwareError;
    quint64 loadGeneration = 0;
    quint64 pendingLoadBase = kDefaultRawBase;
    quint64 rawBase = kDefaultRawBase;
    bool rawBaseCustom = false;

    // Flash session
    QString flashState = QStringLiteral("idle");
    QString phase = QStringLiteral("idle");
    double progress = 0.0;
    double phaseProgress = 0.0;
    bool indeterminate = false;
    qulonglong bytesDone = 0;
    qulonglong bytesTotal = 0;
    double speed = 0.0;
    qint64 eta = -1;
    QVariantList speedHistory;
    QString flashError;
    qint64 durationMs = 0;
    qulonglong lastBytes = 0;
    bool cancelRequested = false;
    qint64 lastSpeedSampleMs = 0;

    // Snapshot of the running session for history and completion logging.
    swp::DeviceDescriptor sessionDevice;
    swp::BackendKind sessionBackend = swp::BackendKind::Simulator;
    swp::FirmwareImage sessionImage;
    swp::FlashOptions sessionOptions;
    QString sessionTargetName;
    QString sessionFirmwareName;
    QElapsedTimer flashTimer;

    // Async machinery
    QFutureWatcher<ScanOutcome>* scanWatcher = nullptr;
    QTimer* scanTimer = nullptr;
    QTimer* rescanDebounce = nullptr;
    quint64 scanGeneration = 0;
    quint64 activeScanGeneration = 0;
    bool scanPending = false;

    QFutureWatcher<LoadOutcome>* loadWatcher = nullptr;
    QList<QFuture<LoadOutcome>> retiredLoadFutures;

    bool destroying = false;

    bool isRunning() const { return flashState == QStringLiteral("running"); }
    const swp::DeviceDescriptor* descriptorById(const QString& id) const;
    bool selectedBackend(swp::BackendKind* kind) const;
    void chooseFallback(const QList<swp::DeviceDescriptor>& list, QString* id, QString* protocolOut) const;

    void resetSessionIfSettled();
    void handleProgress(const swp::FlashProgress& progress);
    void finishFlash(const swp::FlashResult& result);

    void startLoad(const QString& sourcePath, quint64 base, std::function<swp::FirmwareImage()> work);
    void handleLoadFinished();
    bool updateRawBaseForProtocol();
    void startRawReload();

    void startScan();
    void handleScanFinished();
    void applyScanResult(const swp::DiscoveryResult& result);
    void onScanTimer();
};

const swp::DeviceDescriptor* AppController::Private::descriptorById(const QString& id) const
{
    if (id.isEmpty())
        return nullptr;
    for (const swp::DeviceDescriptor& descriptor : descriptors) {
        if (descriptor.id == id)
            return &descriptor;
    }
    return nullptr;
}

bool AppController::Private::selectedBackend(swp::BackendKind* kind) const
{
    const swp::DeviceDescriptor* descriptor = descriptorById(selectedDeviceId);
    if (!descriptor)
        return false;
    const QStringList options = protocolOptionsForTransport(descriptor->transport);
    const QString candidate = options.contains(protocol) ? protocol : suggestedProtocolFor(*descriptor);
    return swp::backendKindFromKey(candidate, kind);
}

void AppController::Private::chooseFallback(const QList<swp::DeviceDescriptor>& list,
                                            QString* id,
                                            QString* protocolOut) const
{
    const swp::DeviceDescriptor* chosen = nullptr;
    // Prefer a real, available target (serial, UF2, then OpenOCD in discovery
    // order); fall back to any real target, then to the virtual target.
    for (const swp::DeviceDescriptor& descriptor : list) {
        if (descriptor.transport != swp::TransportKind::Simulator && descriptor.available) {
            chosen = &descriptor;
            break;
        }
    }
    if (!chosen) {
        for (const swp::DeviceDescriptor& descriptor : list) {
            if (descriptor.transport != swp::TransportKind::Simulator) {
                chosen = &descriptor;
                break;
            }
        }
    }
    if (!chosen) {
        for (const swp::DeviceDescriptor& descriptor : list) {
            if (descriptor.transport == swp::TransportKind::Simulator) {
                chosen = &descriptor;
                break;
            }
        }
    }
    if (!chosen && !list.isEmpty())
        chosen = &list.first();
    if (chosen) {
        *id = chosen->id;
        *protocolOut = suggestedProtocolFor(*chosen);
    } else {
        id->clear();
        protocolOut->clear();
    }
}

void AppController::Private::resetSessionIfSettled()
{
    if (flashState == QStringLiteral("idle") || flashState == QStringLiteral("running"))
        return;
    flashState = QStringLiteral("idle");
    phase = QStringLiteral("idle");
    progress = 0.0;
    phaseProgress = 0.0;
    indeterminate = false;
    bytesDone = 0;
    bytesTotal = 0;
    speed = 0.0;
    eta = -1;
    speedHistory.clear();
    flashError.clear();
    cancelRequested = false;
    // flashDurationMs and lastBytesWritten describe the last completed session
    // and are kept until the next session starts.
    emit q->flashStateChanged();
    emit q->progressChanged();
    emit q->validationChanged();
}

void AppController::Private::handleProgress(const swp::FlashProgress& update)
{
    if (flashState != QStringLiteral("running"))
        return;
    phase = swp::flashPhaseKey(update.phase);
    progress = qBound(0.0, update.overallFraction, 1.0);
    phaseProgress = qBound(0.0, update.phaseFraction, 1.0);
    indeterminate = update.indeterminate;
    bytesDone = update.bytesDone;
    if (update.bytesTotal > 0)
        bytesTotal = update.bytesTotal;
    speed = update.bytesPerSecond > 0.0 ? update.bytesPerSecond : 0.0;
    eta = update.etaSeconds;
    if (speed > 0.0) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (lastSpeedSampleMs == 0 || now - lastSpeedSampleMs >= kSpeedSampleIntervalMs) {
            lastSpeedSampleMs = now;
            speedHistory.append(speed);
            while (speedHistory.size() > kMaxSpeedSamples)
                speedHistory.removeFirst();
        }
    }
    emit q->progressChanged();
}

void AppController::Private::finishFlash(const swp::FlashResult& result)
{
    if (flashState != QStringLiteral("running"))
        return;

    const qint64 elapsed = flashTimer.isValid() ? flashTimer.elapsed() : 0;
    QString newState;
    QString newPhase;
    if (result.cancelled) {
        newState = QStringLiteral("cancelled");
        newPhase = QStringLiteral("cancelled");
    } else if (result.success) {
        newState = QStringLiteral("success");
        newPhase = QStringLiteral("completed");
    } else {
        newState = QStringLiteral("failed");
        newPhase = QStringLiteral("failed");
    }

    durationMs = result.elapsedMs > 0 ? result.elapsedMs : elapsed;
    lastBytes = result.bytesWritten;
    if (newState == QStringLiteral("failed")) {
        flashError = result.error.trimmed();
        if (flashError.isEmpty())
            flashError = QCoreApplication::translate("AppController", "Flashing failed.");
    } else {
        flashError.clear();
    }
    if (result.success) {
        progress = 1.0;
        phaseProgress = 1.0;
    }
    // A finished session is never indeterminate, even if it failed or was
    // cancelled mid-way through a phase that reported an indeterminate state.
    indeterminate = false;
    progress = qBound(0.0, progress, 1.0);
    phaseProgress = qBound(0.0, phaseProgress, 1.0);
    bytesDone = result.bytesWritten;
    if (bytesTotal == 0)
        bytesTotal = bytesDone;
    speed = 0.0;
    eta = -1;
    cancelRequested = false;
    phase = newPhase;
    flashState = newState;

    swp::LogEntry summary;
    summary.timestampMs = QDateTime::currentMSecsSinceEpoch();
    if (newState == QStringLiteral("success")) {
        summary.level = swp::LogLevel::Success;
        summary.message = QCoreApplication::translate("AppController", "Flash completed successfully.");
    } else if (newState == QStringLiteral("cancelled")) {
        summary.level = swp::LogLevel::Warning;
        summary.message = QCoreApplication::translate("AppController", "Flashing cancelled.");
    } else {
        summary.level = swp::LogLevel::Error;
        summary.message = QCoreApplication::translate("AppController", "Flashing failed: %1").arg(flashError);
    }
    log->append(summary);

    if (history) {
        HistoryEntry entry;
        entry.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        entry.timestampMs = QDateTime::currentMSecsSinceEpoch();
        entry.firmwareName = sessionFirmwareName;
        entry.targetName = sessionTargetName;
        entry.backend = swp::backendKindKey(sessionBackend);
        entry.status = newState;
        entry.format = swp::firmwareFormatKey(sessionImage.format);
        entry.sizeBytes = static_cast<qint64>(sessionImage.payloadSize());
        entry.sha256 = QString::fromLatin1(sessionImage.sha256.toHex());
        entry.durationMs = durationMs;
        entry.bytesWritten = static_cast<qint64>(result.bytesWritten);
        entry.error = newState == QStringLiteral("failed") ? flashError : QString();
        entry.erase = sessionOptions.erase;
        entry.verify = sessionOptions.verify;
        entry.reset = sessionOptions.reset;
        entry.baudRate = sessionOptions.baudRate;
        history->addEntry(entry);
    }

    if (scanTimer && !destroying)
        scanTimer->start();

    emit q->flashStateChanged();
    emit q->progressChanged();
    emit q->validationChanged();
}

void AppController::Private::startLoad(const QString& sourcePath,
                                       quint64 base,
                                       std::function<swp::FirmwareImage()> work)
{
    const QFuture<LoadOutcome> previous = loadWatcher->future();
    if (previous.isValid() && !previous.isFinished())
        retiredLoadFutures.append(previous);

    const quint64 generation = ++loadGeneration;
    pendingLoadBase = base;
    loading = true;
    firmwareError.clear();

    const QFuture<LoadOutcome> future = QtConcurrent::run(
        [generation, sourcePath, work = std::move(work)]() -> LoadOutcome {
            LoadOutcome outcome;
            outcome.generation = generation;
            outcome.requestedPath = sourcePath;
            try {
                outcome.image = work();
            } catch (...) {
                outcome.image = swp::FirmwareImage{};
                outcome.image.sourcePath = sourcePath;
            }
            return outcome;
        });
    loadWatcher->setFuture(future);

    emit q->firmwareChanged();
    emit q->validationChanged();
}

void AppController::Private::handleLoadFinished()
{
    if (destroying || !loadWatcher)
        return;
    retiredLoadFutures.removeIf([](const QFuture<LoadOutcome>& future) { return future.isFinished(); });

    const LoadOutcome outcome = loadWatcher->result();
    if (outcome.generation != loadGeneration)
        return;

    loading = false;
    swp::FirmwareImage loaded = outcome.image;
    if (loaded.isValid()) {
        if (loaded.sourcePath.isEmpty())
            loaded.sourcePath = outcome.requestedPath;
        if (loaded.isRaw()) {
            // The protocol or the user's custom base may have changed while the
            // raw image was being parsed; reload against the current base.
            const quint64 desiredBase = rawBaseCustom ? rawBase : defaultRawBaseForProtocol(protocol);
            if (pendingLoadBase != desiredBase) {
                rawBase = desiredBase;
                image = loaded;
                startRawReload();
                return;
            }
            rawBase = pendingLoadBase;
        }
        image = loaded;
        firmwareError.clear();
    } else {
        image = {};
        firmwareError = loaded.error.trimmed();
        if (firmwareError.isEmpty())
            firmwareError = QCoreApplication::translate("AppController", "Could not load firmware image.");
    }

    emit q->firmwareChanged();
    emit q->validationChanged();
}

bool AppController::Private::updateRawBaseForProtocol()
{
    if (rawBaseCustom)
        return false;
    const quint64 newBase = defaultRawBaseForProtocol(protocol);
    if (newBase == rawBase)
        return false;
    rawBase = newBase;
    if (image.isValid() && image.isRaw()) {
        startRawReload();
    } else {
        emit q->firmwareChanged();
    }
    return true;
}

void AppController::Private::startRawReload()
{
    if (!image.isValid() || !image.isRaw())
        return;
    const QByteArray sourceData = image.sourceData;
    const QString sourcePath = image.sourcePath;
    const quint64 base = rawBase;
    image = {};
    resetSessionIfSettled();
    startLoad(sourcePath, base, [sourceData, sourcePath, base]() {
        swp::FirmwareLoadOptions options;
        options.rawBaseAddress = base;
        return swp::FirmwareLoader::loadData(sourceData, sourcePath, options);
    });
}

void AppController::Private::startScan()
{
    if (destroying || !scanWatcher)
        return;
    if (scanWatcher->isRunning()) {
        scanPending = true;
        return;
    }
    const quint64 generation = ++scanGeneration;
    activeScanGeneration = generation;
    if (!scanning) {
        scanning = true;
        emit q->scanningChanged();
    }

    swp::DiscoveryOptions options;
    options.openOcdExecutable = openOcdExecutable;
    options.includeSerial = true;
    options.includeUf2 = true;
    options.includeOpenOcd = true;
    options.includeSimulator = true;

    const QFuture<ScanOutcome> future = QtConcurrent::run([generation, options]() -> ScanOutcome {
        ScanOutcome outcome;
        outcome.generation = generation;
        try {
            outcome.result = swp::DeviceDiscovery::scan(options);
        } catch (...) {
            outcome.result = swp::DiscoveryResult{};
        }
        return outcome;
    });
    scanWatcher->setFuture(future);
}

void AppController::Private::onScanTimer()
{
    if (destroying || isRunning())
        return;
    if (scanWatcher->isRunning())
        return;
    startScan();
}

void AppController::Private::handleScanFinished()
{
    if (destroying || !scanWatcher)
        return;
    const ScanOutcome outcome = scanWatcher->result();
    if (outcome.generation != activeScanGeneration)
        return;

    applyScanResult(outcome.result);
    if (destroying)
        return;

    if (scanPending) {
        scanPending = false;
        startScan();
    } else if (scanning) {
        scanning = false;
        emit q->scanningChanged();
    }
}

void AppController::Private::applyScanResult(const swp::DiscoveryResult& result)
{
    // Merge the scan into a stable list: drop descriptors without an id and
    // duplicates, and always keep the virtual target available.
    QList<swp::DeviceDescriptor> merged;
    QSet<QString> seen;
    for (const swp::DeviceDescriptor& descriptor : result.devices) {
        if (descriptor.id.isEmpty() || seen.contains(descriptor.id))
            continue;
        seen.insert(descriptor.id);
        merged.append(descriptor);
    }
    const QString simulatorId = QString::fromLatin1(swp::DeviceDiscovery::kSimulatorId);
    if (!seen.contains(simulatorId)) {
        const swp::DeviceDescriptor simulator = swp::DeviceDiscovery::simulatorDevice();
        merged.append(simulator);
        seen.insert(simulator.id);
    }

    const bool running = isRunning();
    const QString oldSelectedId = selectedDeviceId;
    const QString oldProtocol = protocol;
    const QVariantMap oldSelectedMap = q->selectedDevice();

    QString detected = result.openOcdResolvedPath.trimmed();
    if (detected.isEmpty()) {
        for (const swp::DeviceDescriptor& descriptor : merged) {
            if (descriptor.transport == swp::TransportKind::OpenOcd && !descriptor.toolPath.isEmpty()) {
                detected = descriptor.toolPath;
                break;
            }
        }
    }
    const bool openOcdChanged = detected != openOcdDetected;
    if (openOcdChanged)
        openOcdDetected = detected;

    if (running) {
        // A rescan must never move the selection under a running session.
        if (!seen.contains(selectedDeviceId)) {
            for (const swp::DeviceDescriptor& descriptor : descriptors) {
                if (descriptor.id == selectedDeviceId) {
                    merged.append(descriptor);
                    seen.insert(descriptor.id);
                    break;
                }
            }
        }
        descriptors = merged;
        QVariantList newDevices;
        newDevices.reserve(merged.size());
        for (const swp::DeviceDescriptor& descriptor : merged)
            newDevices.append(deviceToMap(descriptor));
        devices = newDevices;
        emit q->devicesChanged();
        if (openOcdChanged) {
            emit q->optionsChanged();
            emit q->validationChanged();
        }
        return;
    }

    const swp::DeviceDescriptor* stillThere = nullptr;
    for (const swp::DeviceDescriptor& descriptor : merged) {
        if (descriptor.id == selectedDeviceId) {
            stillThere = &descriptor;
            break;
        }
    }

    bool selectionTouched = false;
    if (stillThere) {
        // Keep the user's protocol choice while it remains valid for the
        // transport; only fall back to the suggested protocol when needed.
        if (!protocolOptionsForTransport(stillThere->transport).contains(protocol)) {
            protocol = suggestedProtocolFor(*stillThere);
            selectionTouched = true;
        }
    } else {
        QString fallbackId;
        QString fallbackProtocol;
        chooseFallback(merged, &fallbackId, &fallbackProtocol);
        selectionTouched = fallbackId != selectedDeviceId || fallbackProtocol != protocol;
        selectedDeviceId = fallbackId;
        protocol = fallbackProtocol;
    }

    descriptors = merged;
    QVariantList newDevices;
    newDevices.reserve(merged.size());
    for (const swp::DeviceDescriptor& descriptor : merged)
        newDevices.append(deviceToMap(descriptor));
    devices = newDevices;

    if (selectionTouched) {
        updateRawBaseForProtocol();
        resetSessionIfSettled();
    }

    const QVariantMap newSelectedMap = q->selectedDevice();
    const bool selectionChanged = selectionTouched || oldSelectedId != selectedDeviceId || oldProtocol != protocol
        || newSelectedMap != oldSelectedMap;

    emit q->devicesChanged();
    if (selectionChanged)
        emit q->selectionChanged();
    if (openOcdChanged)
        emit q->optionsChanged();
    emit q->validationChanged();
}

AppController::AppController(Settings* settings,
                             ThemeManager* theme,
                             LanguageManager* language,
                             HistoryStore* history,
                             QObject* parent)
    : QObject(parent)
    , d(new Private)
{
    d->q = this;
    d->settings = settings;
    d->theme = theme;
    d->language = language;
    d->history = history;

    if (settings) {
        d->erase = settings->flashErase();
        d->verify = settings->flashVerify();
        d->reset = settings->flashReset();
        d->baud = settings->flashBaud();
        d->adapter = settings->openOcdAdapter();
        d->target = settings->openOcdTarget();
        d->transport = settings->openOcdTransport();
        d->openOcdExecutable = settings->openOcdExecutable();
    } else {
        d->erase = true;
        d->verify = true;
        d->reset = true;
        d->baud = Settings::defaultBaudRate();
        d->adapter = Settings::defaultOpenOcdAdapter();
        d->target = Settings::defaultOpenOcdTarget();
        d->transport = Settings::defaultOpenOcdTransport();
    }

    d->engine = new swp::FlashEngine(this);
    d->log = new LogModel(this);

    // Seed the device list with the virtual target so the UI is usable before
    // the first background scan completes.
    const swp::DeviceDescriptor simulator = swp::DeviceDiscovery::simulatorDevice();
    d->descriptors = {simulator};
    d->devices = {deviceToMap(simulator)};
    d->selectedDeviceId = simulator.id;
    d->protocol = suggestedProtocolFor(simulator);
    d->rawBase = defaultRawBaseForProtocol(d->protocol);
    d->rawBaseCustom = false;

    connect(d->log, &LogModel::countChanged, this, &AppController::logCountChanged);
    if (d->history) {
        connect(d->history, &HistoryStore::countChanged, this, &AppController::historyCountChanged);
    }
    if (d->language) {
        connect(d->language, &LanguageManager::languageChanged, this, [this]() {
            emit languageChanged();
            emit validationChanged();
            if (d->history)
                d->history->refreshLocalizedText();
            emit historyCountChanged();
            if (d->scanTimer)
                d->scanTimer->start();
            // Device names and details are localized; refresh them while
            // preserving the selected target id.
            scanDevices();
        });
    }

    connect(d->engine, &swp::FlashEngine::progress, this,
            [this](const swp::FlashProgress& progress) { d->handleProgress(progress); });
    connect(d->engine, &swp::FlashEngine::log, this,
            [this](const swp::LogEntry& entry) { d->log->append(entry); });
    connect(d->engine, &swp::FlashEngine::finished, this,
            [this](const swp::FlashResult& result) { d->finishFlash(result); });

    d->loadWatcher = new QFutureWatcher<LoadOutcome>();
    connect(d->loadWatcher, &QFutureWatcher<LoadOutcome>::finished, this,
            [this]() { d->handleLoadFinished(); });

    d->scanWatcher = new QFutureWatcher<ScanOutcome>();
    connect(d->scanWatcher, &QFutureWatcher<ScanOutcome>::finished, this,
            [this]() { d->handleScanFinished(); });

    d->scanTimer = new QTimer(this);
    d->scanTimer->setInterval(kScanIntervalMs);
    connect(d->scanTimer, &QTimer::timeout, this, [this]() { d->onScanTimer(); });

    d->rescanDebounce = new QTimer(this);
    d->rescanDebounce->setSingleShot(true);
    d->rescanDebounce->setInterval(kRescanDebounceMs);
    connect(d->rescanDebounce, &QTimer::timeout, this, [this]() { scanDevices(); });

    d->startScan();
    d->scanTimer->start();
}

AppController::~AppController()
{
    d->destroying = true;

    if (d->scanTimer)
        d->scanTimer->stop();
    if (d->rescanDebounce)
        d->rescanDebounce->stop();

    // Stop the engine and wait for its worker before tearing down any state
    // the queued callbacks would touch.
    if (d->engine) {
        QObject::disconnect(d->engine, nullptr, this, nullptr);
        if (d->isRunning() || d->engine->isRunning()) {
            d->engine->cancel();
            d->engine->waitForFinished();
        }
    }

    if (d->scanWatcher) {
        QObject::disconnect(d->scanWatcher, nullptr, this, nullptr);
        if (d->scanWatcher->isRunning())
            d->scanWatcher->waitForFinished();
        delete d->scanWatcher;
        d->scanWatcher = nullptr;
    }
    if (d->loadWatcher) {
        QObject::disconnect(d->loadWatcher, nullptr, this, nullptr);
        if (d->loadWatcher->isRunning())
            d->loadWatcher->waitForFinished();
        delete d->loadWatcher;
        d->loadWatcher = nullptr;
    }
    for (QFuture<LoadOutcome>& future : d->retiredLoadFutures) {
        if (future.isValid() && !future.isFinished())
            future.waitForFinished();
    }
    d->retiredLoadFutures.clear();

    delete d;
}

// --- Targets ---------------------------------------------------------------

QVariantList AppController::devices() const
{
    return d->devices;
}

bool AppController::scanning() const
{
    return d->scanning;
}

QString AppController::selectedDeviceId() const
{
    return d->selectedDeviceId;
}

void AppController::setSelectedDeviceId(const QString& deviceId)
{
    selectDevice(deviceId);
}

QVariantMap AppController::selectedDevice() const
{
    const swp::DeviceDescriptor* descriptor = d->descriptorById(d->selectedDeviceId);
    if (!descriptor)
        return {};
    return deviceToMap(*descriptor);
}

QString AppController::protocol() const
{
    return d->protocol;
}

void AppController::setProtocol(const QString& value)
{
    if (d->isRunning())
        return;
    const QString candidate = value.trimmed().toLower();
    if (candidate.isEmpty() || candidate == d->protocol)
        return;
    if (!protocolOptions().contains(candidate))
        return;

    d->protocol = candidate;
    d->updateRawBaseForProtocol();
    d->resetSessionIfSettled();
    emit selectionChanged();
    emit validationChanged();
}

QStringList AppController::protocolOptions() const
{
    const swp::DeviceDescriptor* descriptor = d->descriptorById(d->selectedDeviceId);
    if (!descriptor)
        return {};
    return protocolOptionsForTransport(descriptor->transport);
}

// --- Connection and flashing options ---------------------------------------

bool AppController::eraseBeforeWrite() const
{
    return d->erase;
}

void AppController::setEraseBeforeWrite(bool value)
{
    if (d->isRunning() || value == d->erase)
        return;
    d->erase = value;
    if (d->settings)
        d->settings->setFlashErase(value);
    d->resetSessionIfSettled();
    emit optionsChanged();
    emit validationChanged();
}

bool AppController::verifyAfterWrite() const
{
    return d->verify;
}

void AppController::setVerifyAfterWrite(bool value)
{
    if (d->isRunning() || value == d->verify)
        return;
    d->verify = value;
    if (d->settings)
        d->settings->setFlashVerify(value);
    d->resetSessionIfSettled();
    emit optionsChanged();
    emit validationChanged();
}

bool AppController::resetAfterFlash() const
{
    return d->reset;
}

void AppController::setResetAfterFlash(bool value)
{
    if (d->isRunning() || value == d->reset)
        return;
    d->reset = value;
    if (d->settings)
        d->settings->setFlashReset(value);
    d->resetSessionIfSettled();
    emit optionsChanged();
    emit validationChanged();
}

int AppController::baudRate() const
{
    return d->baud;
}

void AppController::setBaudRate(int value)
{
    if (d->isRunning() || value == d->baud)
        return;
    if (!Settings::baudRates().contains(value))
        return;
    d->baud = value;
    if (d->settings)
        d->settings->setFlashBaud(value);
    d->resetSessionIfSettled();
    emit optionsChanged();
    emit validationChanged();
}

QVariantList AppController::baudRates() const
{
    QVariantList rates;
    const QList<int> values = Settings::baudRates();
    rates.reserve(values.size());
    for (int value : values)
        rates.append(value);
    return rates;
}

QString AppController::openOcdAdapter() const
{
    return d->adapter;
}

void AppController::setOpenOcdAdapter(const QString& value)
{
    if (d->isRunning())
        return;
    const QString normalized = value.trimmed();
    if (!Settings::isValidOpenOcdConfigName(normalized) || normalized == d->adapter)
        return;
    d->adapter = normalized;
    if (d->settings)
        d->settings->setOpenOcdAdapter(normalized);
    d->resetSessionIfSettled();
    emit optionsChanged();
    emit validationChanged();
}

QString AppController::openOcdTarget() const
{
    return d->target;
}

void AppController::setOpenOcdTarget(const QString& value)
{
    if (d->isRunning())
        return;
    const QString normalized = value.trimmed();
    if (!Settings::isValidOpenOcdConfigName(normalized) || normalized == d->target)
        return;
    d->target = normalized;
    if (d->settings)
        d->settings->setOpenOcdTarget(normalized);
    d->resetSessionIfSettled();
    emit optionsChanged();
    emit validationChanged();
}

QString AppController::openOcdTransport() const
{
    return d->transport;
}

void AppController::setOpenOcdTransport(const QString& value)
{
    if (d->isRunning())
        return;
    const QString normalized = value.trimmed().toLower();
    if (!Settings::openOcdTransports().contains(normalized) || normalized == d->transport)
        return;
    d->transport = normalized;
    if (d->settings)
        d->settings->setOpenOcdTransport(normalized);
    d->resetSessionIfSettled();
    emit optionsChanged();
    emit validationChanged();
}

QStringList AppController::openOcdTransports() const
{
    return Settings::openOcdTransports();
}

QString AppController::openOcdExecutable() const
{
    return d->openOcdExecutable;
}

void AppController::setOpenOcdExecutable(const QString& value)
{
    if (d->isRunning())
        return;
    const QString normalized = value.trimmed();
    if (!Settings::isValidOpenOcdExecutable(normalized) || normalized == d->openOcdExecutable)
        return;
    d->openOcdExecutable = normalized;
    if (d->settings)
        d->settings->setOpenOcdExecutable(normalized);
    d->resetSessionIfSettled();
    emit optionsChanged();
    emit validationChanged();
    // Coalesce keystrokes in a path field into one background rescan.
    if (d->rescanDebounce)
        d->rescanDebounce->start();
}

QString AppController::openOcdDetectedPath() const
{
    return d->openOcdDetected;
}

bool AppController::openOcdAvailable() const
{
    return !d->openOcdDetected.isEmpty();
}

// --- Firmware --------------------------------------------------------------

bool AppController::firmwareLoaded() const
{
    return d->image.isValid();
}

bool AppController::firmwareLoading() const
{
    return d->loading;
}

QString AppController::firmwareName() const
{
    return imageDisplayName(d->image);
}

QString AppController::firmwarePath() const
{
    return d->image.sourcePath;
}

QString AppController::firmwareFormat() const
{
    return swp::firmwareFormatKey(d->image.format);
}

qulonglong AppController::firmwareSize() const
{
    return d->image.isValid() ? static_cast<qulonglong>(d->image.payloadSize()) : 0;
}

QString AppController::firmwareSha256() const
{
    if (!d->image.isValid())
        return {};
    return QString::fromLatin1(d->image.sha256.toHex());
}

QString AppController::firmwareCrc32() const
{
    if (!d->image.isValid())
        return {};
    return formatHex(d->image.crc32, 8);
}

QString AppController::firmwareEntryPoint() const
{
    if (!d->image.isValid() || !d->image.hasEntryPoint)
        return {};
    return formatAddress(d->image.entryPoint);
}

QVariantList AppController::firmwareSegments() const
{
    QVariantList list;
    if (!d->image.isValid())
        return list;
    QList<swp::FirmwareSegment> segments = d->image.segments;
    std::stable_sort(segments.begin(), segments.end(),
                     [](const swp::FirmwareSegment& a, const swp::FirmwareSegment& b) {
                         return a.address < b.address;
                     });
    list.reserve(segments.size());
    for (const swp::FirmwareSegment& segment : segments) {
        QVariantMap item;
        item.insert(QStringLiteral("addressHex"), formatAddress(segment.address));
        item.insert(QStringLiteral("endHex"), formatAddress(segment.endAddress()));
        item.insert(QStringLiteral("size"), static_cast<qulonglong>(segment.data.size()));
        list.append(item);
    }
    return list;
}

bool AppController::firmwareIsRaw() const
{
    return d->image.isValid() && d->image.isRaw();
}

QString AppController::firmwareError() const
{
    return d->firmwareError;
}

QString AppController::rawBaseAddressText() const
{
    return formatAddress(d->rawBase);
}

bool AppController::setRawBaseAddress(const QString& text)
{
    if (d->isRunning())
        return false;
    quint64 value = 0;
    if (!parseHexAddress(text, &value)) {
        emit toastRequested(tr("Enter a valid hexadecimal load address."));
        return false;
    }

    const bool wasRaw = d->image.isValid() && d->image.isRaw();
    const bool changed = value != d->rawBase;
    d->rawBase = value;
    d->rawBaseCustom = true;

    if (wasRaw) {
        if (changed) {
            // Reload the raw image against the new base from the bytes already
            // in memory; the file does not need to be read again.
            const QByteArray sourceData = d->image.sourceData;
            const QString sourcePath = d->image.sourcePath;
            d->image = {};
            d->resetSessionIfSettled();
            d->startLoad(sourcePath, value, [sourceData, sourcePath, value]() {
                swp::FirmwareLoadOptions options;
                options.rawBaseAddress = value;
                return swp::FirmwareLoader::loadData(sourceData, sourcePath, options);
            });
        }
        return true;
    }

    if (changed)
        emit firmwareChanged();
    return true;
}

// --- Validation and capabilities -------------------------------------------

bool AppController::canErase() const
{
    swp::BackendKind kind;
    if (!d->selectedBackend(&kind))
        return false;
    return swp::BackendRegistry::capabilities(kind).erase;
}

bool AppController::canVerify() const
{
    swp::BackendKind kind;
    if (!d->selectedBackend(&kind))
        return false;
    return swp::BackendRegistry::capabilities(kind).verify;
}

bool AppController::canReset() const
{
    swp::BackendKind kind;
    if (!d->selectedBackend(&kind))
        return false;
    return swp::BackendRegistry::capabilities(kind).reset;
}

bool AppController::firmwareCompatible() const
{
    swp::BackendKind kind;
    if (!d->selectedBackend(&kind) || !d->image.isValid())
        return false;
    return swp::BackendRegistry::supportsImage(kind, d->image, nullptr);
}

QString AppController::validationMessage() const
{
    if (d->isRunning())
        return tr("Flashing in progress...");
    if (d->loading)
        return tr("Loading firmware...");

    swp::BackendKind kind;
    if (!d->selectedBackend(&kind))
        return tr("Select a target to continue.");

    if (!d->image.isValid()) {
        if (!d->firmwareError.isEmpty())
            return tr("Firmware could not be loaded.");
        return tr("Load a firmware image to continue.");
    }

    QString reason;
    if (!swp::BackendRegistry::supportsImage(kind, d->image, &reason)) {
        reason = reason.trimmed();
        if (reason.isEmpty())
            return tr("This target does not support the selected firmware format.");
        return reason;
    }
    return {};
}

bool AppController::readyToFlash() const
{
    if (d->isRunning() || d->loading)
        return false;
    if (!d->image.isValid())
        return false;
    swp::BackendKind kind;
    if (!d->selectedBackend(&kind))
        return false;
    return swp::BackendRegistry::supportsImage(kind, d->image, nullptr);
}

// --- Flash session ---------------------------------------------------------

QString AppController::flashState() const
{
    return d->flashState;
}

QString AppController::phase() const
{
    return d->phase;
}

double AppController::progress() const
{
    return d->progress;
}

double AppController::phaseProgress() const
{
    return d->phaseProgress;
}

bool AppController::indeterminate() const
{
    return d->indeterminate;
}

qulonglong AppController::bytesDone() const
{
    return d->bytesDone;
}

qulonglong AppController::bytesTotal() const
{
    return d->bytesTotal;
}

double AppController::speedBytesPerSecond() const
{
    return d->speed;
}

qint64 AppController::etaSeconds() const
{
    return d->eta;
}

QVariantList AppController::speedHistory() const
{
    return d->speedHistory;
}

QString AppController::flashError() const
{
    return d->flashError;
}

qint64 AppController::flashDurationMs() const
{
    return d->durationMs;
}

qulonglong AppController::lastBytesWritten() const
{
    return d->lastBytes;
}

int AppController::logCount() const
{
    return d->log ? d->log->count() : 0;
}

QObject* AppController::logModel() const
{
    return d->log;
}

// --- History ---------------------------------------------------------------

QObject* AppController::historyModel() const
{
    return d->history;
}

int AppController::historyCount() const
{
    return d->history ? d->history->count() : 0;
}

// --- Localization ----------------------------------------------------------

QVariantList AppController::languages() const
{
    return d->language ? d->language->languages() : QVariantList{};
}

QString AppController::language() const
{
    return d->language ? d->language->language() : QStringLiteral("en");
}

void AppController::setLanguage(const QString& code)
{
    if (d->language)
        d->language->setLanguage(code);
}

int AppController::languageRevision() const
{
    return d->language ? d->language->revision() : 0;
}

// --- Platform and build info -----------------------------------------------

QString AppController::appVersion() const
{
#ifdef SWP_VERSION
    const QString compiled = QStringLiteral(SWP_VERSION);
    if (!compiled.isEmpty())
        return compiled;
#endif
    return QCoreApplication::applicationVersion();
}

QString AppController::qtVersion() const
{
    return QString::fromLatin1(qVersion());
}

QString AppController::buildArch() const
{
    return QSysInfo::currentCpuArchitecture();
}

QString AppController::platformName() const
{
    return QSysInfo::prettyProductName();
}

bool AppController::isMobile() const
{
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS) || defined(Q_OS_HARMONYOS)
    return true;
#else
    return false;
#endif
}

bool AppController::isMac() const
{
#if defined(Q_OS_MACOS) || defined(Q_OS_IOS)
    return true;
#else
    return false;
#endif
}

QString AppController::shortcutModifier() const
{
    return isMac() ? QStringLiteral("⌘") : QStringLiteral("Ctrl");
}

// --- Actions ---------------------------------------------------------------

void AppController::scanDevices()
{
    if (d->destroying || !d->scanWatcher)
        return;
    if (d->scanWatcher->isRunning()) {
        d->scanPending = true;
        return;
    }
    d->startScan();
}

bool AppController::selectDevice(const QString& deviceId)
{
    if (d->isRunning())
        return false;
    const swp::DeviceDescriptor* descriptor = d->descriptorById(deviceId);
    if (!descriptor)
        return false;
    if (deviceId == d->selectedDeviceId)
        return true;

    const QString newProtocol = suggestedProtocolFor(*descriptor);
    d->selectedDeviceId = deviceId;
    d->protocol = newProtocol;
    d->updateRawBaseForProtocol();
    d->resetSessionIfSettled();
    emit selectionChanged();
    emit validationChanged();
    return true;
}

void AppController::loadFirmware(const QString& path)
{
    if (d->isRunning())
        return;
    d->resetSessionIfSettled();

    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty()) {
        // Cancel any pending load and report the missing selection inline.
        ++d->loadGeneration;
        d->loading = false;
        d->image = {};
        d->firmwareError = tr("No firmware file was selected.");
        emit firmwareChanged();
        emit validationChanged();
        return;
    }

    const QString absolutePath = QFileInfo(trimmed).absoluteFilePath();
    const quint64 base = d->rawBaseCustom ? d->rawBase : defaultRawBaseForProtocol(d->protocol);
    if (!d->rawBaseCustom && base != d->rawBase)
        d->rawBase = base;

    // The previous image and error are cleared for the duration of the load so
    // the UI never mixes stale metadata with the incoming file.
    d->image = {};
    d->firmwareError.clear();
    d->startLoad(absolutePath, base, [absolutePath, base]() {
        swp::FirmwareLoadOptions options;
        options.rawBaseAddress = base;
        return swp::FirmwareLoader::loadFile(absolutePath, options);
    });
}

void AppController::loadFirmwareFromUrl(const QUrl& url)
{
    if (d->isRunning())
        return;

    if (url.isLocalFile()) {
        loadFirmware(url.toLocalFile());
        return;
    }
    if (url.scheme().compare(QStringLiteral("file"), Qt::CaseInsensitive) == 0) {
        const QString local = url.toLocalFile();
        if (!local.isEmpty()) {
            loadFirmware(local);
            return;
        }
    }
    if (url.scheme().isEmpty() && !url.path().isEmpty()) {
        loadFirmware(url.path());
        return;
    }

    d->resetSessionIfSettled();
    ++d->loadGeneration;
    d->loading = false;
    d->image = {};
    d->firmwareError = tr("Only local firmware files can be loaded.");
    emit firmwareChanged();
    emit validationChanged();
}

void AppController::clearFirmware()
{
    if (d->isRunning())
        return;
    ++d->loadGeneration;
    d->loading = false;
    d->image = {};
    d->firmwareError.clear();
    d->rawBaseCustom = false;
    d->rawBase = defaultRawBaseForProtocol(d->protocol);
    d->resetSessionIfSettled();
    emit firmwareChanged();
    emit validationChanged();
}

bool AppController::startFlash()
{
    if (d->isRunning() || d->loading || !readyToFlash())
        return false;

    swp::BackendKind kind;
    if (!d->selectedBackend(&kind) || !d->engine)
        return false;

    swp::DeviceDescriptor descriptor;
    if (d->selectedDeviceId == QLatin1String(swp::DeviceDiscovery::kSimulatorId)) {
        descriptor = swp::DeviceDiscovery::simulatorDevice();
    } else {
        const swp::DeviceDescriptor* stored = d->descriptorById(d->selectedDeviceId);
        if (!stored)
            return false;
        descriptor = *stored;
    }

    const swp::FirmwareImage image = d->image;

    swp::FlashOptions options;
    options.erase = d->erase;
    options.verify = d->verify;
    options.reset = d->reset;
    options.baudRate = d->baud;
    options.adapterConfig = d->adapter;
    options.targetConfig = d->target;
    options.transport = d->transport;
    options.openOcdPath = !d->openOcdExecutable.isEmpty() ? d->openOcdExecutable : d->openOcdDetected;
    options.simulatorSpeedKBps = kSimulatorSpeedKBps;

    swp::FlashRequest request;
    request.deviceId = descriptor.id;
    request.backend = kind;
    request.device = descriptor;
    request.image = image;
    request.options = options;

    d->sessionDevice = descriptor;
    d->sessionBackend = kind;
    d->sessionImage = image;
    d->sessionOptions = options;
    d->sessionTargetName = descriptor.displayName.isEmpty() ? swp::backendDisplayName(kind) : descriptor.displayName;
    d->sessionFirmwareName = imageDisplayName(image);

    d->cancelRequested = false;
    d->lastSpeedSampleMs = 0;
    d->speedHistory.clear();
    d->flashError.clear();
    d->progress = 0.0;
    d->phaseProgress = 0.0;
    d->indeterminate = false;
    d->bytesDone = 0;
    d->bytesTotal = static_cast<qulonglong>(image.payloadSize());
    d->speed = 0.0;
    d->eta = -1;
    d->durationMs = 0;
    d->lastBytes = 0;
    d->phase = QStringLiteral("preparing");
    d->flashState = QStringLiteral("running");
    d->log->clear();
    d->flashTimer.start();
    if (d->scanTimer)
        d->scanTimer->stop();

    emit flashStateChanged();
    emit progressChanged();
    emit validationChanged();

    const bool started = d->engine->start(request);
    if (!started) {
        // The engine refused the request; surface a failed session without
        // waiting for a finished signal that will never arrive.
        swp::FlashResult result;
        result.error = tr("Could not start the flash operation.");
        d->finishFlash(result);
        return false;
    }
    return true;
}

void AppController::cancelFlash()
{
    if (!d->isRunning() || d->cancelRequested)
        return;
    d->cancelRequested = true;
    if (d->engine)
        d->engine->cancel();

    swp::LogEntry entry;
    entry.level = swp::LogLevel::Info;
    entry.timestampMs = QDateTime::currentMSecsSinceEpoch();
    entry.message = tr("Cancellation requested.");
    d->log->append(entry);
}

void AppController::clearHistory()
{
    if (d->history)
        d->history->clear();
    emit toastRequested(tr("History cleared"));
}

void AppController::copyLog()
{
    QClipboard* clipboard = nullptr;
    if (qobject_cast<QGuiApplication*>(QCoreApplication::instance()))
        clipboard = QGuiApplication::clipboard();
    if (!clipboard) {
        emit toastRequested(tr("Clipboard is not available."));
        return;
    }
    clipboard->setText(d->log ? d->log->toPlainText() : QString());
    emit toastRequested(tr("Log copied to clipboard"));
}

void AppController::copyText(const QString& text)
{
    QClipboard* clipboard = nullptr;
    if (qobject_cast<QGuiApplication*>(QCoreApplication::instance()))
        clipboard = QGuiApplication::clipboard();
    if (!clipboard) {
        emit toastRequested(tr("Clipboard is not available."));
        return;
    }
    clipboard->setText(text);
    emit toastRequested(tr("Copied to clipboard"));
}

void AppController::resetSettings()
{
    if (d->isRunning()) {
        emit toastRequested(tr("Settings cannot be reset while flashing."));
        return;
    }

    if (d->settings)
        d->settings->resetToDefaults();

    // Flashing defaults and OpenOCD configuration.
    d->erase = true;
    d->verify = true;
    d->reset = true;
    d->baud = Settings::defaultBaudRate();
    d->adapter = Settings::defaultOpenOcdAdapter();
    d->target = Settings::defaultOpenOcdTarget();
    d->transport = Settings::defaultOpenOcdTransport();
    d->openOcdExecutable.clear();
    d->resetSessionIfSettled();
    emit optionsChanged();
    emit validationChanged();

    // Appearance and language.
    if (d->theme)
        d->theme->resetDefaults();
    if (d->language)
        d->language->setLanguage(LanguageManager::resolveSystemLanguage());

    // Raw load address returns to the automatic default for the protocol.
    d->rawBaseCustom = false;
    const quint64 newBase = defaultRawBaseForProtocol(d->protocol);
    const bool baseChanged = d->rawBase != newBase;
    d->rawBase = newBase;
    if (d->image.isValid() && d->image.isRaw()) {
        if (baseChanged) {
            const QByteArray sourceData = d->image.sourceData;
            const QString sourcePath = d->image.sourcePath;
            d->image = {};
            d->resetSessionIfSettled();
            d->startLoad(sourcePath, newBase, [sourceData, sourcePath, newBase]() {
                swp::FirmwareLoadOptions options;
                options.rawBaseAddress = newBase;
                return swp::FirmwareLoader::loadData(sourceData, sourcePath, options);
            });
        }
    } else if (baseChanged) {
        emit firmwareChanged();
    }

    if (d->scanTimer)
        d->scanTimer->start();
    scanDevices();
    emit toastRequested(tr("Settings restored to defaults"));
}
