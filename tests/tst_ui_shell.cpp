// SPDX-License-Identifier: MIT
//
// UI shell regression tests. Loads the real Main.qml module in a QQuickWindow
// and exercises vertical scrolling on the three AppScrollView pages plus the
// shortcuts dialog using synthetic wheel events.

#include "app/appcontroller.h"
#include "app/historystore.h"
#include "app/languagemanager.h"
#include "app/settings.h"
#include "app/thememanager.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QMetaObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>
#include <QWheelEvent>

#include <memory>

namespace {

QPointF scenePoint(QQuickItem* item, qreal fx, qreal fy)
{
    return item->mapToScene(QPointF(item->width() * fx, item->height() * fy));
}

} // namespace

class UiShellTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();

    void pagesScrollWithWheel_data();
    void pagesScrollWithWheel();
    void historyListScrollsWithWheel();
    void compactPagesScrollWithWheel();
    void shortcutsDialogScrollsWithWheel();
    void historyDetailDialogScrollsWithWheel();

private:
    void navigate(const QString& page);
    void resizeWindow(int width, int height);
    QQuickItem* scrollView(const QString& objectName) const;
    QQuickItem* flickable(QQuickItem* scroll) const;
    bool sendWheel(const QPointF& pos, int angleDeltaY);
    bool hasVisibleScrollBar(QQuickItem* scroll) const;

    std::unique_ptr<QTemporaryDir> m_tempDir;
    std::unique_ptr<Settings> m_settings;
    std::unique_ptr<HistoryStore> m_history;
    std::unique_ptr<ThemeManager> m_theme;
    std::unique_ptr<LanguageManager> m_language;
    std::unique_ptr<AppController> m_controller;
    QQmlApplicationEngine m_engine;
    QQuickWindow* m_window = nullptr;
    QObject* m_root = nullptr;
    quint64 m_wheelTimestamp = 1000;
};

void UiShellTest::initTestCase()
{
    QCoreApplication::setOrganizationName(QStringLiteral("SWProgrammer"));
    QCoreApplication::setOrganizationDomain(QStringLiteral("swprogrammer.io"));
    QCoreApplication::setApplicationName(QStringLiteral("SWProgrammerUiTest"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QGuiApplication::setFont(QFontDatabase::systemFont(QFontDatabase::GeneralFont));
    m_wheelTimestamp = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());

    m_tempDir = std::make_unique<QTemporaryDir>();
    QVERIFY2(m_tempDir->isValid(), "Could not create a temporary directory");
    m_settings = std::make_unique<Settings>(m_tempDir->filePath(QStringLiteral("settings.ini")),
                                            QSettings::IniFormat);
    m_history = std::make_unique<HistoryStore>(m_tempDir->filePath(QStringLiteral("history.json")));
    m_theme = std::make_unique<ThemeManager>(m_settings.get());
    m_language = std::make_unique<LanguageManager>(m_settings.get(), nullptr);
    m_theme->setMode(QStringLiteral("light"));
    m_theme->setAccentName(QStringLiteral("blue"));
    m_theme->setDensity(QStringLiteral("comfortable"));
    m_theme->setTextSize(QStringLiteral("normal"));
    m_language->setLanguage(QStringLiteral("en"));
    m_controller = std::make_unique<AppController>(m_settings.get(), m_theme.get(),
                                                   m_language.get(), m_history.get());

    // The engine must be destroyed before the application objects above.
    m_language->setEngine(&m_engine);
    m_engine.rootContext()->setContextProperty(QStringLiteral("app"), m_controller.get());
    m_engine.rootContext()->setContextProperty(QStringLiteral("theme"), m_theme.get());

    QObject::connect(
        &m_engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &m_engine,
        []() { QCoreApplication::exit(1); },
        Qt::QueuedConnection);
    m_engine.loadFromModule(QStringLiteral("SWProgrammerUiTest"), QStringLiteral("Main"));
    QVERIFY2(!m_engine.rootObjects().isEmpty(), "Failed to load Main.qml");
    m_root = m_engine.rootObjects().constFirst();
    m_window = qobject_cast<QQuickWindow*>(m_root);
    QVERIFY2(m_window, "Main.qml root is not a QQuickWindow");

    resizeWindow(900, 540);
    QVERIFY(QTest::qWaitForWindowExposed(m_window));
    QTRY_VERIFY_WITH_TIMEOUT(!m_controller->scanning(), 5000);
}

void UiShellTest::cleanupTestCase()
{
    if (m_root)
        QMetaObject::invokeMethod(m_root, "closeDialogs");
    QTest::qWait(50);
}

void UiShellTest::navigate(const QString& page)
{
    QVERIFY(QMetaObject::invokeMethod(m_root, "navigate", Q_ARG(QVariant, page)));
    QTest::qWait(250);
}

void UiShellTest::resizeWindow(int width, int height)
{
    if (QQmlProperty(m_root, QStringLiteral("width")).isValid())
        QQmlProperty(m_root, QStringLiteral("width")).write(width);
    if (QQmlProperty(m_root, QStringLiteral("height")).isValid())
        QQmlProperty(m_root, QStringLiteral("height")).write(height);
    m_window->resize(width, height);
    QTest::qWait(250);
}

QQuickItem* UiShellTest::scrollView(const QString& objectName) const
{
    return m_root ? m_root->findChild<QQuickItem*>(objectName) : nullptr;
}

QQuickItem* UiShellTest::flickable(QQuickItem* scroll) const
{
    return scroll ? scroll->property("contentItem").value<QQuickItem*>() : nullptr;
}

bool UiShellTest::sendWheel(const QPointF& pos, int angleDeltaY)
{
    QWheelEvent event(pos, m_window->mapToGlobal(pos), QPoint(), QPoint(0, angleDeltaY),
                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    // QQuickFlickable ignores repeated wheel events that share a timestamp;
    // synthetic events default to timestamp 0, so advance it explicitly.
    m_wheelTimestamp += 100;
    event.setTimestamp(m_wheelTimestamp);
    return QCoreApplication::sendEvent(m_window, &event);
}

bool UiShellTest::hasVisibleScrollBar(QQuickItem* scroll) const
{
    if (!scroll)
        return false;
    const auto children = scroll->findChildren<QQuickItem*>();
    for (QQuickItem* child : children) {
        if (QString::fromLatin1(child->metaObject()->className()).contains(QStringLiteral("ScrollBar"))
            && child->isVisible()) {
            return true;
        }
    }
    return false;
}

void UiShellTest::pagesScrollWithWheel_data()
{
    QTest::addColumn<QString>("page");
    QTest::addColumn<QString>("scrollName");
    QTest::newRow("flash") << QStringLiteral("flash") << QStringLiteral("flashScroll");
    QTest::newRow("devices") << QStringLiteral("devices") << QStringLiteral("devicesScroll");
    QTest::newRow("settings") << QStringLiteral("settings") << QStringLiteral("settingsScroll");
}

void UiShellTest::pagesScrollWithWheel()
{
    QFETCH(QString, page);
    QFETCH(QString, scrollName);

    resizeWindow(900, 540);
    navigate(page);

    QQuickItem* scroll = scrollView(scrollName);
    QVERIFY2(scroll, qPrintable(QStringLiteral("Missing scroll view %1").arg(scrollName)));
    QVERIFY2(scroll->isVisible(), qPrintable(QStringLiteral("%1 scroll view is not visible").arg(page)));
    QQuickItem* content = flickable(scroll);
    QVERIFY2(content, "Scroll view has no flickable content item");

    const qreal contentHeight = content->property("contentHeight").toReal();
    QVERIFY2(contentHeight > content->height() + 1.0,
             qPrintable(QStringLiteral("%1 content does not overflow the viewport: content=%2 viewport=%3")
                            .arg(page)
                            .arg(contentHeight)
                            .arg(content->height())));

    content->setProperty("contentY", 0);
    QTest::qWait(80);
    QVERIFY2(hasVisibleScrollBar(scroll), qPrintable(QStringLiteral("%1 scrollbar is not visible").arg(page)));

    const QPointF pos = scenePoint(scroll, 0.5, 0.45);
    QVERIFY(sendWheel(pos, -120));
    QTest::qWait(200);
    const qreal scrolledDown = content->property("contentY").toReal();
    QVERIFY2(scrolledDown > 0.0,
             qPrintable(QStringLiteral("%1 did not scroll down on wheel: contentY=%2").arg(page).arg(scrolledDown)));

    QVERIFY(sendWheel(pos, 120));
    QTest::qWait(200);
    const qreal scrolledUp = content->property("contentY").toReal();
    QVERIFY2(scrolledUp < scrolledDown,
             qPrintable(QStringLiteral("%1 did not scroll up on wheel: %2 -> %3")
                            .arg(page)
                            .arg(scrolledDown)
                            .arg(scrolledUp)));
}

void UiShellTest::historyListScrollsWithWheel()
{
    // Seed enough sessions to make the history list taller than its viewport.
    for (int i = 0; i < 10; ++i) {
        HistoryEntry entry;
        entry.id = QStringLiteral("ui-scroll-%1").arg(i);
        entry.timestampMs = QDateTime::currentMSecsSinceEpoch() - i * 60000;
        entry.firmwareName = QStringLiteral("demo_blinky.hex");
        entry.targetName = QStringLiteral("Virtual target");
        entry.backend = QStringLiteral("simulator");
        entry.status = QStringLiteral("success");
        entry.format = QStringLiteral("hex");
        entry.sizeBytes = 262144;
        entry.sha256 = QString(64, QLatin1Char('b'));
        entry.durationMs = 2900;
        entry.bytesWritten = 262144;
        entry.erase = true;
        entry.verify = true;
        entry.reset = true;
        m_history->addEntry(entry);
    }

    resizeWindow(360, 640);
    navigate(QStringLiteral("history"));

    QQuickItem* list = m_root->findChild<QQuickItem*>(QStringLiteral("historyList"));
    QVERIFY2(list, "History page has no list view");
    QVERIFY2(list->isVisible(), "History list is not visible");
    QTRY_VERIFY_WITH_TIMEOUT(list->property("contentHeight").toReal() > list->height() + 1.0, 2000);

    list->setProperty("contentY", 0);
    QTest::qWait(80);
    const QPointF pos = scenePoint(list, 0.5, 0.5);
    QVERIFY(sendWheel(pos, -120));
    QTest::qWait(200);
    const qreal scrolled = list->property("contentY").toReal();
    QVERIFY2(scrolled > 0.0,
             qPrintable(QStringLiteral("History list did not scroll on wheel: contentY=%1").arg(scrolled)));
}

void UiShellTest::compactPagesScrollWithWheel()
{
    resizeWindow(360, 640);
    const struct {
        const char* page;
        const char* scrollName;
    } pages[] = {
        {"flash", "flashScroll"},
        {"devices", "devicesScroll"},
        {"settings", "settingsScroll"},
    };

    for (const auto& item : pages) {
        const QString page = QString::fromLatin1(item.page);
        navigate(page);
        QQuickItem* scroll = scrollView(QString::fromLatin1(item.scrollName));
        QVERIFY2(scroll && scroll->isVisible(), qPrintable(QStringLiteral("Missing compact scroll view for %1").arg(page)));
        QQuickItem* content = flickable(scroll);
        QVERIFY(content);
        QVERIFY2(content->property("contentHeight").toReal() > content->height() + 1.0,
                 qPrintable(QStringLiteral("Compact %1 content does not overflow").arg(page)));

        content->setProperty("contentY", 0);
        QTest::qWait(80);
        const QPointF pos = scenePoint(scroll, 0.5, 0.45);
        QVERIFY(sendWheel(pos, -120));
        QTest::qWait(200);
        const qreal scrolled = content->property("contentY").toReal();
        QVERIFY2(scrolled > 0.0,
                 qPrintable(QStringLiteral("Compact %1 did not scroll on wheel: contentY=%2").arg(page).arg(scrolled)));
    }
}

void UiShellTest::shortcutsDialogScrollsWithWheel()
{
    resizeWindow(360, 640);
    navigate(QStringLiteral("flash"));
    QVERIFY(QMetaObject::invokeMethod(m_root, "openShortcutsDialog"));
    QTest::qWait(500);

    QQuickItem* scroll = scrollView(QStringLiteral("shortcutsScroll"));
    QVERIFY2(scroll, "Shortcuts dialog has no scroll view");
    QVERIFY2(scroll->isVisible(), "Shortcuts dialog scroll view is not visible");
    QQuickItem* content = flickable(scroll);
    QVERIFY(content);
    QVERIFY2(content->property("contentHeight").toReal() > content->height() + 1.0,
             "Shortcuts dialog content does not overflow the dialog");
    QVERIFY2(hasVisibleScrollBar(scroll), "Shortcuts dialog scrollbar is not visible");

    content->setProperty("contentY", 0);
    QTest::qWait(80);
    const QPointF pos = scenePoint(scroll, 0.5, 0.5);
    QVERIFY(sendWheel(pos, -120));
    QTest::qWait(200);
    const qreal scrolled = content->property("contentY").toReal();
    QVERIFY2(scrolled > 0.0,
             qPrintable(QStringLiteral("Shortcuts dialog did not scroll on wheel: contentY=%1").arg(scrolled)));

    QVERIFY(QMetaObject::invokeMethod(m_root, "closeDialogs"));
    QTest::qWait(200);
}

void UiShellTest::historyDetailDialogScrollsWithWheel()
{
    resizeWindow(360, 640);
    navigate(QStringLiteral("flash"));

    QVariantMap entry;
    entry.insert(QStringLiteral("entryId"), QStringLiteral("ui-test-entry"));
    entry.insert(QStringLiteral("status"), QStringLiteral("success"));
    entry.insert(QStringLiteral("firmwareName"), QStringLiteral("demo_blinky.hex"));
    entry.insert(QStringLiteral("targetName"), QStringLiteral("Virtual target"));
    entry.insert(QStringLiteral("backend"), QStringLiteral("simulator"));
    entry.insert(QStringLiteral("format"), QStringLiteral("hex"));
    entry.insert(QStringLiteral("whenText"), QStringLiteral("2026-12-15 14:00"));
    entry.insert(QStringLiteral("durationText"), QStringLiteral("2.9 s"));
    entry.insert(QStringLiteral("sizeText"), QStringLiteral("256.0 KB"));
    entry.insert(QStringLiteral("sha256"), QString(64, QLatin1Char('a')));
    entry.insert(QStringLiteral("sha256Short"), QStringLiteral("aaaaaaaaaaaa"));
    entry.insert(QStringLiteral("erase"), true);
    entry.insert(QStringLiteral("verify"), true);
    entry.insert(QStringLiteral("reset"), true);
    entry.insert(QStringLiteral("baudRate"), 115200);

    QVERIFY(QMetaObject::invokeMethod(m_root, "openHistoryDetail", Q_ARG(QVariant, entry)));
    QTest::qWait(500);

    QQuickItem* scroll = scrollView(QStringLiteral("historyDetailScroll"));
    QVERIFY2(scroll, "History detail dialog has no scroll view");
    QVERIFY2(scroll->isVisible(), "History detail dialog scroll view is not visible");
    QQuickItem* content = flickable(scroll);
    QVERIFY(content);
    QVERIFY2(content->property("contentHeight").toReal() > content->height() + 1.0,
             "History detail content does not overflow the dialog");
    QVERIFY2(hasVisibleScrollBar(scroll), "History detail scrollbar is not visible");

    content->setProperty("contentY", 0);
    QTest::qWait(80);
    const QPointF pos = scenePoint(scroll, 0.5, 0.5);
    QVERIFY(sendWheel(pos, -120));
    QTest::qWait(200);
    const qreal scrolled = content->property("contentY").toReal();
    QVERIFY2(scrolled > 0.0,
             qPrintable(QStringLiteral("History detail dialog did not scroll on wheel: contentY=%1").arg(scrolled)));

    QVERIFY(QMetaObject::invokeMethod(m_root, "closeDialogs"));
    QTest::qWait(200);
}

QTEST_MAIN(UiShellTest)
#include "tst_ui_shell.moc"
