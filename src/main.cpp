// SPDX-License-Identifier: MIT
#include "app/appcontroller.h"
#include "app/historystore.h"
#include "app/languagemanager.h"
#include "app/settings.h"
#include "app/thememanager.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>

#include <cstdio>

namespace {

QString compiledVersion()
{
#ifdef SWP_VERSION
    const QString version = QStringLiteral(SWP_VERSION);
    if (!version.isEmpty())
        return version;
#endif
    return QStringLiteral("0.1.0");
}

void writeError(const QString& message)
{
    const QByteArray encoded = message.toLocal8Bit();
    std::fprintf(stderr, "%s\n", encoded.constData());
}

} // namespace

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("SWProgrammer"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("swprogrammer.io"));
    QCoreApplication::setApplicationName(QStringLiteral("SWProgrammer"));
    QCoreApplication::setApplicationVersion(compiledVersion());
    QGuiApplication::setApplicationDisplayName(QStringLiteral("SWProgrammer"));
    QGuiApplication::setDesktopFileName(QStringLiteral("io.swprogrammer.SWProgrammer"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Cross-platform firmware flashing utility."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("firmware"),
                                 QStringLiteral("Firmware image to load on startup."),
                                 QStringLiteral("[firmware]"));
    parser.process(app);

    QString startupFirmware;
    const QStringList positional = parser.positionalArguments();
    if (positional.size() > 1) {
        writeError(QStringLiteral("SWProgrammer: too many arguments; expected at most one firmware path."));
        return 2;
    }
    if (!positional.isEmpty()) {
        const QFileInfo info(positional.first());
        if (!info.exists() || !info.isFile()) {
            writeError(QStringLiteral("SWProgrammer: firmware file not found: %1").arg(positional.first()));
            return 2;
        }
        startupFirmware = info.absoluteFilePath();
    }

    // The Basic style provides a neutral baseline that the QML design system
    // styles consistently on every desktop and mobile platform.
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QGuiApplication::setFont(QFontDatabase::systemFont(QFontDatabase::GeneralFont));
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/assets/appicon.png")));

    // Application layer created before the QML engine so it is destroyed after
    // the engine. QML bindings to `app` and `theme` are torn down while both
    // context objects are still alive, avoiding null-dereference warnings at
    // shutdown. The engine is attached to LanguageManager afterwards for
    // retranslation; the initial translator is already installed before QML
    // loads its first binding.
    Settings settings;
    ThemeManager theme(&settings);
    HistoryStore history;
    LanguageManager language(&settings, nullptr);
    AppController controller(&settings, &theme, &language, &history);

    QQmlApplicationEngine engine;
    language.setEngine(&engine);

    engine.rootContext()->setContextProperty(QStringLiteral("app"), &controller);
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);

    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        []() { QCoreApplication::exit(1); },
        Qt::QueuedConnection);

    engine.loadFromModule(QStringLiteral("SWProgrammer"), QStringLiteral("Main"));
    if (engine.rootObjects().isEmpty())
        return 1;

    if (!startupFirmware.isEmpty())
        controller.loadFirmware(startupFirmware);

    return app.exec();
}
