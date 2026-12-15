// SPDX-License-Identifier: MIT
#include "app/appcontroller.h"

#include "app/historystore.h"
#include "app/languagemanager.h"
#include "app/logmodel.h"
#include "app/settings.h"
#include "app/thememanager.h"
#include "core/backends/backendkind.h"
#include "core/backends/flashbackend.h"
#include "core/devices/devicediscovery.h"
#include "core/firmware/firmwareimage.h"
#include "core/flash/flashengine.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSysInfo>
#include <QVersionNumber>

// This file contains the initial controller skeleton; the application layer
// implementation replaces the placeholder behaviour while keeping the public
// contract in appcontroller.h stable.

class AppController::Private {
public:
    Settings* settings = nullptr;
    ThemeManager* theme = nullptr;
    LanguageManager* language = nullptr;
    HistoryStore* history = nullptr;
    swp::FlashEngine* engine = nullptr;
    LogModel* log = nullptr;
    QList<swp::DeviceDescriptor> descriptors;
    QVariantList devices;
    QString selectedDeviceId;
    QString protocol = QStringLiteral("simulator");
    bool scanning = false;
    bool erase = true;
    bool verify = true;
    bool reset = true;
    int baud = 115200;
    QString adapter = QStringLiteral("interface/cmsis-dap.cfg");
    QString target = QStringLiteral("target/stm32f4x.cfg");
    QString transport = QStringLiteral("swd");
    QString openOcdExecutable;
    QString openOcdDetected;
    swp::FirmwareImage image;
    QString rawBase = QStringLiteral("0x08000000");
    bool loading = false;
    QString firmwareError;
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
};

AppController::AppController(Settings* settings,
                             ThemeManager* theme,
                             LanguageManager* language,
                             HistoryStore* history,
                             QObject* parent)
    : QObject(parent)
    , d(new Private)
{
    d->settings = settings;
    d->theme = theme;
    d->language = language;
    d->history = history;
    d->engine = new swp::FlashEngine(this);
    d->log = new LogModel(this);
    d->openOcdExecutable = settings ? settings->value(QStringLiteral("tools/openOcd")).toString() : QString();
    d->devices = {QVariantMap{
        {QStringLiteral("id"), QStringLiteral("simulator:virtual")},
        {QStringLiteral("name"), swp::DeviceDiscovery::simulatorDevice().displayName},
        {QStringLiteral("detail"), swp::DeviceDiscovery::simulatorDevice().detail},
        {QStringLiteral("transport"), QStringLiteral("simulator")},
        {QStringLiteral("suggestedProtocol"), QStringLiteral("simulator")},
        {QStringLiteral("available"), true},
    }};
    d->selectedDeviceId = QStringLiteral("simulator:virtual");
}

AppController::~AppController()
{
    delete d;
}

namespace {
QVariantList languageList(const LanguageManager* manager)
{
    return manager ? manager->languages() : QVariantList{};
}
} // namespace

QVariantList AppController::devices() const { return d->devices; }
bool AppController::scanning() const { return d->scanning; }
QString AppController::selectedDeviceId() const { return d->selectedDeviceId; }
void AppController::setSelectedDeviceId(const QString& deviceId)
{
    if (deviceId == d->selectedDeviceId)
        return;
    d->selectedDeviceId = deviceId;
    emit selectionChanged();
    emit validationChanged();
}
QVariantMap AppController::selectedDevice() const
{
    for (const QVariant& value : d->devices) {
        const QVariantMap map = value.toMap();
        if (map.value(QStringLiteral("id")).toString() == d->selectedDeviceId)
            return map;
    }
    return {};
}
QString AppController::protocol() const { return d->protocol; }
void AppController::setProtocol(const QString& protocol)
{
    if (protocol == d->protocol)
        return;
    d->protocol = protocol;
    emit selectionChanged();
    emit validationChanged();
}
QStringList AppController::protocolOptions() const
{
    const QVariantMap sel = selectedDevice();
    const QString transport = sel.value(QStringLiteral("transport")).toString();
    if (transport == QStringLiteral("serial"))
        return {QStringLiteral("stm32"), QStringLiteral("stk500")};
    return {sel.value(QStringLiteral("suggestedProtocol")).toString()};
}

bool AppController::eraseBeforeWrite() const { return d->erase; }
void AppController::setEraseBeforeWrite(bool value)
{
    if (d->erase == value)
        return;
    d->erase = value;
    emit optionsChanged();
    emit validationChanged();
}
bool AppController::verifyAfterWrite() const { return d->verify; }
void AppController::setVerifyAfterWrite(bool value)
{
    if (d->verify == value)
        return;
    d->verify = value;
    emit optionsChanged();
    emit validationChanged();
}
bool AppController::resetAfterFlash() const { return d->reset; }
void AppController::setResetAfterFlash(bool value)
{
    if (d->reset == value)
        return;
    d->reset = value;
    emit optionsChanged();
    emit validationChanged();
}
int AppController::baudRate() const { return d->baud; }
void AppController::setBaudRate(int value)
{
    if (d->baud == value)
        return;
    d->baud = value;
    emit optionsChanged();
}
QVariantList AppController::baudRates() const
{
    return {115200, 230400, 460800, 921600, 57600, 38400, 19200, 9600};
}
QString AppController::openOcdAdapter() const { return d->adapter; }
void AppController::setOpenOcdAdapter(const QString& value)
{
    if (d->adapter == value)
        return;
    d->adapter = value;
    emit optionsChanged();
}
QString AppController::openOcdTarget() const { return d->target; }
void AppController::setOpenOcdTarget(const QString& value)
{
    if (d->target == value)
        return;
    d->target = value;
    emit optionsChanged();
}
QString AppController::openOcdTransport() const { return d->transport; }
void AppController::setOpenOcdTransport(const QString& value)
{
    if (d->transport == value)
        return;
    d->transport = value;
    emit optionsChanged();
}
QStringList AppController::openOcdTransports() const
{
    return {QStringLiteral("swd"), QStringLiteral("jtag")};
}
QString AppController::openOcdExecutable() const { return d->openOcdExecutable; }
void AppController::setOpenOcdExecutable(const QString& value)
{
    if (d->openOcdExecutable == value)
        return;
    d->openOcdExecutable = value;
    emit optionsChanged();
}
QString AppController::openOcdDetectedPath() const { return d->openOcdDetected; }
bool AppController::openOcdAvailable() const { return !d->openOcdDetected.isEmpty(); }

bool AppController::firmwareLoaded() const { return d->image.isValid(); }
bool AppController::firmwareLoading() const { return d->loading; }
QString AppController::firmwareName() const { return QFileInfo(d->image.sourcePath).fileName(); }
QString AppController::firmwarePath() const { return d->image.sourcePath; }
QString AppController::firmwareFormat() const { return swp::firmwareFormatKey(d->image.format); }
qulonglong AppController::firmwareSize() const { return d->image.isValid() ? d->image.payloadSize() : 0; }
QString AppController::firmwareSha256() const { return QString::fromLatin1(d->image.sha256.toHex()); }
QString AppController::firmwareCrc32() const
{
    return d->image.isValid() ? QStringLiteral("0x%1").arg(d->image.crc32, 8, 16, QLatin1Char('0')).toUpper() : QString();
}
QString AppController::firmwareEntryPoint() const
{
    return d->image.hasEntryPoint ? QStringLiteral("0x%1").arg(d->image.entryPoint, 8, 16, QLatin1Char('0')) : QString();
}
QVariantList AppController::firmwareSegments() const
{
    QVariantList list;
    for (const swp::FirmwareSegment& segment : d->image.segments) {
        list.append(QVariantMap{
            {QStringLiteral("addressHex"), QStringLiteral("0x%1").arg(segment.address, 8, 16, QLatin1Char('0'))},
            {QStringLiteral("endHex"), QStringLiteral("0x%1").arg(segment.endAddress(), 8, 16, QLatin1Char('0'))},
            {QStringLiteral("size"), static_cast<qulonglong>(segment.data.size())},
        });
    }
    return list;
}
bool AppController::firmwareIsRaw() const { return d->image.format == swp::FirmwareFormat::Raw; }
QString AppController::firmwareError() const { return d->firmwareError; }
QString AppController::rawBaseAddressText() const { return d->rawBase; }
bool AppController::setRawBaseAddress(const QString&)
{
    return false;
}

bool AppController::canErase() const { return true; }
bool AppController::canVerify() const { return true; }
bool AppController::canReset() const { return true; }
bool AppController::firmwareCompatible() const { return firmwareLoaded(); }
QString AppController::validationMessage() const
{
    if (!firmwareLoaded())
        return tr("Select a target and load a firmware image.");
    return {};
}
bool AppController::readyToFlash() const
{
    return firmwareLoaded() && d->flashState != QStringLiteral("running");
}

QString AppController::flashState() const { return d->flashState; }
QString AppController::phase() const { return d->phase; }
double AppController::progress() const { return d->progress; }
double AppController::phaseProgress() const { return d->phaseProgress; }
bool AppController::indeterminate() const { return d->indeterminate; }
qulonglong AppController::bytesDone() const { return d->bytesDone; }
qulonglong AppController::bytesTotal() const { return d->bytesTotal; }
double AppController::speedBytesPerSecond() const { return d->speed; }
qint64 AppController::etaSeconds() const { return d->eta; }
QVariantList AppController::speedHistory() const { return d->speedHistory; }
QString AppController::flashError() const { return d->flashError; }
qint64 AppController::flashDurationMs() const { return d->durationMs; }
qulonglong AppController::lastBytesWritten() const { return d->lastBytes; }
int AppController::logCount() const { return d->log->count(); }
QObject* AppController::logModel() const { return d->log; }

QObject* AppController::historyModel() const { return d->history; }
int AppController::historyCount() const { return d->history ? d->history->count() : 0; }

QVariantList AppController::languages() const { return languageList(d->language); }
QString AppController::language() const { return d->language ? d->language->language() : QStringLiteral("en"); }
void AppController::setLanguage(const QString& code)
{
    if (d->language)
        d->language->setLanguage(code);
}
int AppController::languageRevision() const { return d->language ? d->language->revision() : 0; }

QString AppController::appVersion() const { return QStringLiteral("0.1.0"); }
QString AppController::qtVersion() const { return QString::fromLatin1(qVersion()); }
QString AppController::buildArch() const { return QSysInfo::currentCpuArchitecture(); }
QString AppController::platformName() const { return QSysInfo::prettyProductName(); }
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
QString AppController::shortcutModifier() const { return isMac() ? QStringLiteral("⌘") : QStringLiteral("Ctrl"); }

void AppController::scanDevices() {}

bool AppController::selectDevice(const QString& deviceId)
{
    for (const QVariant& value : d->devices) {
        if (value.toMap().value(QStringLiteral("id")).toString() == deviceId) {
            setSelectedDeviceId(deviceId);
            return true;
        }
    }
    return false;
}

void AppController::loadFirmware(const QString&) {}
void AppController::loadFirmwareFromUrl(const QUrl&) {}
void AppController::clearFirmware() {}
bool AppController::startFlash() { return false; }
void AppController::cancelFlash() {}
void AppController::clearHistory()
{
    if (d->history)
        d->history->clear();
}
void AppController::copyLog() {}
void AppController::copyText(const QString& text)
{
    if (QGuiApplication::clipboard()) {
        QGuiApplication::clipboard()->setText(text);
        emit toastRequested(tr("Copied to clipboard"));
    }
}
void AppController::resetSettings() {}

