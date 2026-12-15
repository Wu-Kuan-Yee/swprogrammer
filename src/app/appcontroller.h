// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QtGlobal>

namespace swp {
class FlashEngine;
}
class HistoryStore;
class LanguageManager;
class Settings;
class ThemeManager;

// Application-facing facade consumed by QML as the `app` context property.
// All user-visible state, persistence, device selection, firmware loading,
// flashing orchestration, and history live behind this interface.
//
// Threading: methods are called on the GUI thread. Firmware loading and device
// scanning run asynchronously; flash operations run on FlashEngine's worker
// thread and are marshalled back as queued signals.
class AppController : public QObject {
    Q_OBJECT

    // --- Targets -----------------------------------------------------------
    Q_PROPERTY(QVariantList devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(QString selectedDeviceId READ selectedDeviceId WRITE setSelectedDeviceId NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap selectedDevice READ selectedDevice NOTIFY selectionChanged)
    Q_PROPERTY(QString protocol READ protocol WRITE setProtocol NOTIFY selectionChanged)
    Q_PROPERTY(QStringList protocolOptions READ protocolOptions NOTIFY selectionChanged)

    // --- Connection and flashing options -----------------------------------
    Q_PROPERTY(bool eraseBeforeWrite READ eraseBeforeWrite WRITE setEraseBeforeWrite NOTIFY optionsChanged)
    Q_PROPERTY(bool verifyAfterWrite READ verifyAfterWrite WRITE setVerifyAfterWrite NOTIFY optionsChanged)
    Q_PROPERTY(bool resetAfterFlash READ resetAfterFlash WRITE setResetAfterFlash NOTIFY optionsChanged)
    Q_PROPERTY(int baudRate READ baudRate WRITE setBaudRate NOTIFY optionsChanged)
    Q_PROPERTY(QVariantList baudRates READ baudRates CONSTANT)
    Q_PROPERTY(QString openOcdAdapter READ openOcdAdapter WRITE setOpenOcdAdapter NOTIFY optionsChanged)
    Q_PROPERTY(QString openOcdTarget READ openOcdTarget WRITE setOpenOcdTarget NOTIFY optionsChanged)
    Q_PROPERTY(QString openOcdTransport READ openOcdTransport WRITE setOpenOcdTransport NOTIFY optionsChanged)
    Q_PROPERTY(QStringList openOcdTransports READ openOcdTransports CONSTANT)
    Q_PROPERTY(QString openOcdExecutable READ openOcdExecutable WRITE setOpenOcdExecutable NOTIFY optionsChanged)
    Q_PROPERTY(QString openOcdDetectedPath READ openOcdDetectedPath NOTIFY optionsChanged)
    Q_PROPERTY(bool openOcdAvailable READ openOcdAvailable NOTIFY optionsChanged)

    // --- Firmware -----------------------------------------------------------
    Q_PROPERTY(bool firmwareLoaded READ firmwareLoaded NOTIFY firmwareChanged)
    Q_PROPERTY(bool firmwareLoading READ firmwareLoading NOTIFY firmwareChanged)
    Q_PROPERTY(QString firmwareName READ firmwareName NOTIFY firmwareChanged)
    Q_PROPERTY(QString firmwarePath READ firmwarePath NOTIFY firmwareChanged)
    Q_PROPERTY(QString firmwareFormat READ firmwareFormat NOTIFY firmwareChanged)
    Q_PROPERTY(qulonglong firmwareSize READ firmwareSize NOTIFY firmwareChanged)
    Q_PROPERTY(QString firmwareSha256 READ firmwareSha256 NOTIFY firmwareChanged)
    Q_PROPERTY(QString firmwareCrc32 READ firmwareCrc32 NOTIFY firmwareChanged)
    Q_PROPERTY(QString firmwareEntryPoint READ firmwareEntryPoint NOTIFY firmwareChanged)
    Q_PROPERTY(QVariantList firmwareSegments READ firmwareSegments NOTIFY firmwareChanged)
    Q_PROPERTY(bool firmwareIsRaw READ firmwareIsRaw NOTIFY firmwareChanged)
    Q_PROPERTY(QString firmwareError READ firmwareError NOTIFY firmwareChanged)
    Q_PROPERTY(QString rawBaseAddressText READ rawBaseAddressText NOTIFY firmwareChanged)

    // --- Validation and capabilities ---------------------------------------
    Q_PROPERTY(bool canErase READ canErase NOTIFY validationChanged)
    Q_PROPERTY(bool canVerify READ canVerify NOTIFY validationChanged)
    Q_PROPERTY(bool canReset READ canReset NOTIFY validationChanged)
    Q_PROPERTY(bool firmwareCompatible READ firmwareCompatible NOTIFY validationChanged)
    Q_PROPERTY(QString validationMessage READ validationMessage NOTIFY validationChanged)
    Q_PROPERTY(bool readyToFlash READ readyToFlash NOTIFY validationChanged)

    // --- Flash session ------------------------------------------------------
    Q_PROPERTY(QString flashState READ flashState NOTIFY flashStateChanged)
    Q_PROPERTY(QString phase READ phase NOTIFY progressChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(double phaseProgress READ phaseProgress NOTIFY progressChanged)
    Q_PROPERTY(bool indeterminate READ indeterminate NOTIFY progressChanged)
    Q_PROPERTY(qulonglong bytesDone READ bytesDone NOTIFY progressChanged)
    Q_PROPERTY(qulonglong bytesTotal READ bytesTotal NOTIFY progressChanged)
    Q_PROPERTY(double speedBytesPerSecond READ speedBytesPerSecond NOTIFY progressChanged)
    Q_PROPERTY(qint64 etaSeconds READ etaSeconds NOTIFY progressChanged)
    Q_PROPERTY(QVariantList speedHistory READ speedHistory NOTIFY progressChanged)
    Q_PROPERTY(QString flashError READ flashError NOTIFY flashStateChanged)
    Q_PROPERTY(qint64 flashDurationMs READ flashDurationMs NOTIFY flashStateChanged)
    Q_PROPERTY(qulonglong lastBytesWritten READ lastBytesWritten NOTIFY flashStateChanged)
    Q_PROPERTY(int logCount READ logCount NOTIFY logCountChanged)
    Q_PROPERTY(QObject* logModel READ logModel CONSTANT)

    // --- History ------------------------------------------------------------
    Q_PROPERTY(QObject* historyModel READ historyModel CONSTANT)
    Q_PROPERTY(int historyCount READ historyCount NOTIFY historyCountChanged)

    // --- Localization -------------------------------------------------------
    Q_PROPERTY(QVariantList languages READ languages CONSTANT)
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY languageChanged)
    Q_PROPERTY(int languageRevision READ languageRevision NOTIFY languageChanged)

    // --- Platform and build info -------------------------------------------
    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)
    Q_PROPERTY(QString qtVersion READ qtVersion CONSTANT)
    Q_PROPERTY(QString buildArch READ buildArch CONSTANT)
    Q_PROPERTY(QString platformName READ platformName CONSTANT)
    Q_PROPERTY(bool isMobile READ isMobile CONSTANT)
    Q_PROPERTY(bool isMac READ isMac CONSTANT)
    Q_PROPERTY(QString shortcutModifier READ shortcutModifier CONSTANT)

public:
    explicit AppController(Settings* settings,
                           ThemeManager* theme,
                           LanguageManager* language,
                           HistoryStore* history,
                           QObject* parent = nullptr);
    ~AppController() override;

    // Target state
    QVariantList devices() const;
    bool scanning() const;
    QString selectedDeviceId() const;
    void setSelectedDeviceId(const QString& deviceId);
    QVariantMap selectedDevice() const;
    QString protocol() const;
    void setProtocol(const QString& protocol);
    QStringList protocolOptions() const;

    // Options
    bool eraseBeforeWrite() const;
    void setEraseBeforeWrite(bool value);
    bool verifyAfterWrite() const;
    void setVerifyAfterWrite(bool value);
    bool resetAfterFlash() const;
    void setResetAfterFlash(bool value);
    int baudRate() const;
    void setBaudRate(int value);
    QVariantList baudRates() const;
    QString openOcdAdapter() const;
    void setOpenOcdAdapter(const QString& value);
    QString openOcdTarget() const;
    void setOpenOcdTarget(const QString& value);
    QString openOcdTransport() const;
    void setOpenOcdTransport(const QString& value);
    QStringList openOcdTransports() const;
    QString openOcdExecutable() const;
    void setOpenOcdExecutable(const QString& value);
    QString openOcdDetectedPath() const;
    bool openOcdAvailable() const;

    // Firmware
    bool firmwareLoaded() const;
    bool firmwareLoading() const;
    QString firmwareName() const;
    QString firmwarePath() const;
    QString firmwareFormat() const;
    qulonglong firmwareSize() const;
    QString firmwareSha256() const;
    QString firmwareCrc32() const;
    QString firmwareEntryPoint() const;
    QVariantList firmwareSegments() const;
    bool firmwareIsRaw() const;
    QString firmwareError() const;
    QString rawBaseAddressText() const;
    Q_INVOKABLE bool setRawBaseAddress(const QString& text);

    // Validation
    bool canErase() const;
    bool canVerify() const;
    bool canReset() const;
    bool firmwareCompatible() const;
    QString validationMessage() const;
    bool readyToFlash() const;

    // Flash session
    QString flashState() const;
    QString phase() const;
    double progress() const;
    double phaseProgress() const;
    bool indeterminate() const;
    qulonglong bytesDone() const;
    qulonglong bytesTotal() const;
    double speedBytesPerSecond() const;
    qint64 etaSeconds() const;
    QVariantList speedHistory() const;
    QString flashError() const;
    qint64 flashDurationMs() const;
    qulonglong lastBytesWritten() const;
    int logCount() const;
    QObject* logModel() const;

    // History
    QObject* historyModel() const;
    int historyCount() const;

    // Localization
    QVariantList languages() const;
    QString language() const;
    void setLanguage(const QString& code);
    int languageRevision() const;

    // Platform info
    QString appVersion() const;
    QString qtVersion() const;
    QString buildArch() const;
    QString platformName() const;
    bool isMobile() const;
    bool isMac() const;
    QString shortcutModifier() const;

    // Actions
    Q_INVOKABLE void scanDevices();
    Q_INVOKABLE bool selectDevice(const QString& deviceId);
    Q_INVOKABLE void loadFirmware(const QString& path);
    Q_INVOKABLE void loadFirmwareFromUrl(const QUrl& url);
    Q_INVOKABLE void clearFirmware();
    Q_INVOKABLE bool startFlash();
    Q_INVOKABLE void cancelFlash();
    Q_INVOKABLE void clearHistory();
    Q_INVOKABLE void copyLog();
    Q_INVOKABLE void copyText(const QString& text);
    Q_INVOKABLE void resetSettings();

signals:
    void devicesChanged();
    void scanningChanged();
    void selectionChanged();
    void optionsChanged();
    void firmwareChanged();
    void validationChanged();
    void flashStateChanged();
    void progressChanged();
    void logCountChanged();
    void historyCountChanged();
    void languageChanged();
    void toastRequested(const QString& message);

private:
    class Private;
    Private* d;
};

