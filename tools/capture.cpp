// SPDX-License-Identifier: MIT
//
// Offscreen screenshot harness used to review the QML interface across window
// sizes, themes, languages, and session states. This is a development tool; it
// is only built when SWP_BUILD_TESTS is enabled and is not shipped.
//
// Usage:
//   QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \
//     swprogrammer-capture --scenario flash-idle --theme light \
//     --out docs/screenshots/flash-light.png
//
// The QML root object (Main.qml / ApplicationWindow) is expected to expose:
//   property string currentPage
//   function navigate(page)
//   function openLanguageDialog()
//   function openShortcutsDialog()

#include "app/appcontroller.h"
#include "app/historystore.h"
#include "app/languagemanager.h"
#include "app/settings.h"
#include "app/thememanager.h"

#include <QAbstractItemModel>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QCursor>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImage>
#include <QMetaObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlProperty>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QScreen>
#include <QTemporaryDir>
#include <QTimer>

#include <functional>

namespace {

void waitMs(int milliseconds)
{
    if (milliseconds <= 0)
        return;
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}

bool waitFor(const std::function<bool()>& predicate, int timeoutMs = 15000, int pollMs = 10)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate()) {
        if (timer.elapsed() > timeoutMs)
            return false;
        waitMs(pollMs);
    }
    return true;
}

bool invokeQml(QObject* root, const char* method, const QVariant& argument = {})
{
    if (!root)
        return false;
    if (argument.isValid()) {
        return QMetaObject::invokeMethod(root, method, Q_ARG(QVariant, argument));
    }
    return QMetaObject::invokeMethod(root, method);
}

QString defaultFirmwarePath()
{
#ifdef SWP_SOURCE_DIR
    return QStringLiteral(SWP_SOURCE_DIR) + QStringLiteral("/examples/firmware/demo_blinky.bin");
#else
    return QStringLiteral("examples/firmware/demo_blinky.bin");
#endif
}

} // namespace

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("SWProgrammer"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("swprogrammer.io"));
    QCoreApplication::setApplicationName(QStringLiteral("SWProgrammerCapture"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QGuiApplication::setFont(QFontDatabase::systemFont(QFontDatabase::GeneralFont));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("SWProgrammer screenshot capture tool"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption({QStringLiteral("out"), QStringLiteral("Output PNG path (required)."),
                      QStringLiteral("path")});
    parser.addOption({QStringLiteral("scenario"),
                      QStringLiteral("Preset: flash-idle, flash-running, flash-success, history, "
                                     "history-detail, devices, settings, language, shortcuts."),
                      QStringLiteral("name"), QStringLiteral("flash-idle")});
    parser.addOption({QStringLiteral("size"), QStringLiteral("Window size WxH."),
                      QStringLiteral("WxH"), QStringLiteral("1440x900")});
    parser.addOption({QStringLiteral("theme"), QStringLiteral("auto, light, or dark."),
                      QStringLiteral("mode"), QStringLiteral("light")});
    parser.addOption({QStringLiteral("accent"), QStringLiteral("blue, teal, indigo, or amber."),
                      QStringLiteral("name"), QStringLiteral("blue")});
    parser.addOption({QStringLiteral("density"), QStringLiteral("comfortable or compact."),
                      QStringLiteral("mode"), QStringLiteral("comfortable")});
    parser.addOption({QStringLiteral("text-size"), QStringLiteral("normal or large."),
                      QStringLiteral("mode"), QStringLiteral("normal")});
    parser.addOption({QStringLiteral("language"), QStringLiteral("UI language code."),
                      QStringLiteral("code"), QStringLiteral("en")});
    parser.addOption({QStringLiteral("firmware"), QStringLiteral("Firmware image to load."),
                      QStringLiteral("path"), defaultFirmwarePath()});
    parser.addOption({QStringLiteral("page"), QStringLiteral("Override page: flash, devices, history, settings."),
                      QStringLiteral("page")});
    parser.addOption({QStringLiteral("dialog"), QStringLiteral("Override dialog: language, shortcuts, history, none."),
                      QStringLiteral("name")});
    parser.addOption({QStringLiteral("flash"),
                      QStringLiteral("Override flash mode: none, running, success, history."),
                      QStringLiteral("mode")});
    parser.addOption({QStringLiteral("wait-ms"), QStringLiteral("Extra settle delay before capture."),
                      QStringLiteral("ms"), QStringLiteral("450")});
    parser.process(app);

    const QString outputPath = parser.value(QStringLiteral("out"));
    if (outputPath.isEmpty()) {
        parser.showHelp(2);
    }
    const QString scenario = parser.value(QStringLiteral("scenario"));

    QString page = parser.value(QStringLiteral("page"));
    QString dialog = parser.value(QStringLiteral("dialog"));
    QString flashMode = parser.value(QStringLiteral("flash"));
    if (page.isEmpty() || dialog.isEmpty() || flashMode.isEmpty()) {
        if (scenario == QStringLiteral("flash-running")) {
            if (page.isEmpty())
                page = QStringLiteral("flash");
            if (flashMode.isEmpty())
                flashMode = QStringLiteral("running");
        } else if (scenario == QStringLiteral("flash-success")) {
            if (page.isEmpty())
                page = QStringLiteral("flash");
            if (flashMode.isEmpty())
                flashMode = QStringLiteral("success");
        } else if (scenario == QStringLiteral("history-detail")) {
            if (page.isEmpty())
                page = QStringLiteral("history");
            if (flashMode.isEmpty())
                flashMode = QStringLiteral("history");
            if (dialog.isEmpty())
                dialog = QStringLiteral("history");
        } else if (scenario == QStringLiteral("history")) {
            if (page.isEmpty())
                page = QStringLiteral("history");
            if (flashMode.isEmpty())
                flashMode = QStringLiteral("history");
        } else if (scenario == QStringLiteral("devices")) {
            if (page.isEmpty())
                page = QStringLiteral("devices");
        } else if (scenario == QStringLiteral("settings")) {
            if (page.isEmpty())
                page = QStringLiteral("settings");
        } else if (scenario == QStringLiteral("language")) {
            if (page.isEmpty())
                page = QStringLiteral("settings");
            if (dialog.isEmpty())
                dialog = QStringLiteral("language");
        } else if (scenario == QStringLiteral("shortcuts")) {
            if (page.isEmpty())
                page = QStringLiteral("flash");
            if (dialog.isEmpty())
                dialog = QStringLiteral("shortcuts");
        } else {
            if (page.isEmpty())
                page = QStringLiteral("flash");
        }
    }
    if (flashMode.isEmpty())
        flashMode = QStringLiteral("none");
    if (dialog.isEmpty())
        dialog = QStringLiteral("none");

    int width = 1440;
    int height = 900;
    const QStringList sizeParts = parser.value(QStringLiteral("size")).toLower().split(QLatin1Char('x'));
    if (sizeParts.size() == 2) {
        width = sizeParts.at(0).toInt();
        height = sizeParts.at(1).toInt();
    }
    if (width < 320 || height < 480) {
        qCritical("Capture size must be at least 320x480");
        return 2;
    }

    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        qCritical("Could not create a temporary directory");
        return 2;
    }
    Settings settings(tempDir.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    HistoryStore history(tempDir.filePath(QStringLiteral("history.json")));

    ThemeManager theme(&settings);
    LanguageManager language(&settings, nullptr);

    theme.setMode(parser.value(QStringLiteral("theme")));
    theme.setAccentName(parser.value(QStringLiteral("accent")));
    theme.setDensity(parser.value(QStringLiteral("density")));
    theme.setTextSize(parser.value(QStringLiteral("text-size")));
    language.setLanguage(parser.value(QStringLiteral("language")));

    AppController controller(&settings, &theme, &language, &history);
    // Create the engine after the application objects so it is destroyed first.
    // QML bindings are then torn down while `app` and `theme` are still alive.
    QQmlApplicationEngine engine;
    language.setEngine(&engine);
    engine.rootContext()->setContextProperty(QStringLiteral("app"), &controller);
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);

    QString firmwarePath = parser.value(QStringLiteral("firmware"));
    // Loading the firmware gives idle flash screenshots their full state. The
    // other pages do not need an image unless a flash is being simulated.
    const bool needsFirmware = flashMode != QStringLiteral("none") || page == QStringLiteral("flash");
    QString fallbackFirmwarePath;
    if (needsFirmware && !QFileInfo::exists(firmwarePath)) {
        // The UI can be validated before example firmware exists. This fallback
        // is only used by the development capture tool.
        fallbackFirmwarePath = tempDir.filePath(QStringLiteral("capture_demo.bin"));
        QFile fallback(fallbackFirmwarePath);
        if (!fallback.open(QIODevice::WriteOnly)) {
            qCritical("Firmware not found: %s", qPrintable(firmwarePath));
            return 2;
        }
        QByteArray pattern(128 * 1024, '\0');
        for (qsizetype i = 0; i < pattern.size(); ++i)
            pattern[i] = static_cast<char>((i * 37 + 11) & 0xFF);
        fallback.write(pattern);
        fallback.close();
        firmwarePath = fallbackFirmwarePath;
        qWarning("Example firmware missing; using temporary capture fixture");
    }

    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        []() { QCoreApplication::exit(1); },
        Qt::QueuedConnection);
    engine.loadFromModule(QStringLiteral("SWProgrammerPreview"), QStringLiteral("Main"));
    if (engine.rootObjects().isEmpty()) {
        qCritical("Failed to load QML root object");
        return 3;
    }
    QObject* rootObject = engine.rootObjects().constFirst();
    auto* window = qobject_cast<QQuickWindow*>(rootObject);
    if (!window) {
        qCritical("QML root object is not a window");
        return 3;
    }

    if (QQmlProperty(rootObject, QStringLiteral("width")).isValid()) {
        QQmlProperty(rootObject, QStringLiteral("width")).write(width);
        QQmlProperty(rootObject, QStringLiteral("height")).write(height);
    }
    window->resize(width, height);
    window->show();

    // A native window can appear underneath the pointer, which may open a
    // hover tooltip (for example the firmware path tooltip) in screenshots.
    // Move the pointer to the screen corner farthest from the window before
    // settling. Offscreen captures have no pointer and skip this.
    if (QGuiApplication::platformName() != QStringLiteral("offscreen")) {
        if (QScreen* screen = window->screen()) {
            const QRect available = screen->geometry();
            const QPoint center = window->geometry().center();
            QPoint best = available.topLeft();
            qint64 bestDistance = -1;
            const QList<QPoint> corners = {
                available.topLeft(), available.topRight(),
                available.bottomLeft(), available.bottomRight(),
            };
            for (const QPoint& corner : corners) {
                const QPoint delta = corner - center;
                const qint64 distance = qint64(delta.x()) * delta.x() + qint64(delta.y()) * delta.y();
                if (distance > bestDistance) {
                    bestDistance = distance;
                    best = corner;
                }
            }
            QCursor::setPos(best);
            waitMs(80);
        }
    }
    waitMs(350);

    // Give the initial device scan a brief moment to settle.
    waitFor([&controller]() { return !controller.scanning(); }, 3000);

    if (page != QStringLiteral("flash")) {
        if (!invokeQml(rootObject, "navigate", page))
            qWarning("Could not invoke navigate(%s)", qPrintable(page));
        waitMs(250);
    } else if (needsFirmware || dialog == QStringLiteral("shortcuts")) {
        invokeQml(rootObject, "navigate", QStringLiteral("flash"));
        waitMs(100);
    }

    auto prepareFirmware = [&]() -> bool {
        if (!controller.selectDevice(QStringLiteral("simulator:virtual")))
            qWarning("Could not select the virtual target");
        controller.loadFirmware(firmwarePath);
        const bool loaded = waitFor(
            [&controller]() { return controller.firmwareLoaded() || !controller.firmwareError().isEmpty(); },
            10000);
        if (!loaded || !controller.firmwareLoaded()) {
            qCritical("Firmware failed to load: %s", qPrintable(controller.firmwareError()));
            return false;
        }
        return true;
    };

    if (flashMode == QStringLiteral("running") || flashMode == QStringLiteral("success")
        || flashMode == QStringLiteral("history")) {
        if (!prepareFirmware())
            return 4;
        waitMs(120);
        if (!controller.startFlash()) {
            qCritical("Could not start flash: %s", qPrintable(controller.validationMessage()));
            return 4;
        }
        if (flashMode == QStringLiteral("running")) {
            const bool caught = waitFor(
                [&controller]() {
                    return controller.flashState() != QStringLiteral("running")
                        || (controller.phase() == QStringLiteral("writing") && controller.progress() >= 0.28);
                },
                8000, 8);
            if (!caught)
                qWarning("Timed out waiting for an in-progress frame");
            waitMs(25);
        } else {
            if (!waitFor([&controller]() { return controller.flashState() != QStringLiteral("running"); }, 30000))
                qCritical("Timed out waiting for the simulated flash to finish");
            waitMs(350);
        }
        if (flashMode == QStringLiteral("history")) {
            // Create a second, cancelled session so the history view shows both
            // a completed and a cancelled transfer.
            if (controller.startFlash()) {
                waitFor([&controller]() { return controller.phase() == QStringLiteral("erasing")
                                                 || controller.phase() == QStringLiteral("writing"); },
                        3000, 8);
                controller.cancelFlash();
                waitFor([&controller]() { return controller.flashState() != QStringLiteral("running"); }, 5000);
            }
            waitMs(200);
            invokeQml(rootObject, "navigate", QStringLiteral("history"));
            waitMs(300);
        }
    } else if (needsFirmware) {
        if (!prepareFirmware())
            return 4;
        waitMs(150);
    }

    if (dialog == QStringLiteral("language")) {
        if (!invokeQml(rootObject, "openLanguageDialog"))
            qWarning("Could not open the language dialog");
        waitMs(450);
    } else if (dialog == QStringLiteral("shortcuts")) {
        if (!invokeQml(rootObject, "openShortcutsDialog"))
            qWarning("Could not open the shortcuts dialog");
        waitMs(450);
    } else if (dialog == QStringLiteral("history")) {
        auto* model = qobject_cast<QAbstractItemModel*>(controller.historyModel());
        if (model && model->rowCount() > 0) {
            int row = 0;
            const QHash<int, QByteArray> roles = model->roleNames();
            const int statusRole = roles.key(QByteArrayLiteral("status"), -1);
            for (int candidate = 0; candidate < model->rowCount(); ++candidate) {
                if (statusRole >= 0
                    && model->data(model->index(candidate, 0), statusRole).toString()
                           == QStringLiteral("success")) {
                    row = candidate;
                    break;
                }
            }
            QVariantMap entry;
            for (auto it = roles.cbegin(); it != roles.cend(); ++it) {
                const QVariant value = model->data(model->index(row, 0), it.key());
                if (value.isValid())
                    entry.insert(QString::fromUtf8(it.value()), value);
            }
            if (!invokeQml(rootObject, "openHistoryDetail", entry))
                qWarning("Could not open the history detail dialog");
        } else {
            qWarning("History is empty; cannot open a history detail dialog");
        }
        waitMs(500);
    }

    waitMs(parser.value(QStringLiteral("wait-ms")).toInt());

    // Make sure the requested page is active before grabbing (for combinations
    // such as --page settings --dialog shortcuts).
    if (dialog == QStringLiteral("none") && page != QStringLiteral("flash")) {
        invokeQml(rootObject, "navigate", page);
        waitMs(250);
    }

    const QImage image = window->grabWindow();
    if (image.isNull()) {
        qCritical("Window capture returned an empty image");
        return 5;
    }
    QDir().mkpath(QFileInfo(outputPath).absolutePath());
    if (!image.save(outputPath, "PNG")) {
        qCritical("Could not save screenshot to %s", qPrintable(outputPath));
        return 5;
    }
    qInfo("Captured %dx%d screenshot to %s", image.width(), image.height(), qPrintable(outputPath));
    return 0;
}
