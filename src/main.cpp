// SPDX-License-Identifier: MIT
#include "app/appcontroller.h"
#include "app/historystore.h"
#include "app/languagemanager.h"
#include "app/settings.h"
#include "app/thememanager.h"

#include <QCoreApplication>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("SWProgrammer"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("swprogrammer.io"));
    QCoreApplication::setApplicationName(QStringLiteral("SWProgrammer"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("SWProgrammer"));
    QGuiApplication::setDesktopFileName(QStringLiteral("io.swprogrammer.SWProgrammer"));

    // The Basic style provides a neutral baseline that the QML design system
    // styles consistently on every desktop and mobile platform.
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QGuiApplication::setFont(QFontDatabase::systemFont(QFontDatabase::GeneralFont));
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/assets/appicon.png")));

    QQmlApplicationEngine engine;

    Settings settings;
    ThemeManager theme(&settings);
    LanguageManager language(&settings, &engine);
    HistoryStore history;
    AppController controller(&settings, &theme, &language, &history);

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

    return app.exec();
}

