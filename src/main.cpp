// Fondo replaces a live camera background with a generated scene.

#include <QApplication>
#include <QCommandLineParser>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QIcon>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>

#include "backend.h"
#include "theme.h"
#include "translator.h"
#include "tray.h"

int main(int argc, char *argv[]) {
    for (int i = 1; i < argc; ++i) {
        const QByteArray arg(argv[i]);
        if (arg == "--help" || arg == "-h" || arg == "--version" || arg == "-v")
            qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    // Set the Wayland app_id before QApplication registers with the portal.
    QGuiApplication::setDesktopFileName("fondo");
    QApplication app(argc, argv);
    app.setApplicationName("fondo");
    app.setApplicationVersion("0.2.0");

    // The compiled-in fallback covers runs from build/ and needs qt6-svg.
    app.setWindowIcon(QIcon::fromTheme("fondo", QIcon(":/fondo.svg")));

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    QImage demo;
    QCommandLineParser parser;
    parser.setApplicationDescription("Replace your camera background with a generated scene.");
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption({ "demo", "Use a still image as the camera input.", "image" });
    parser.addOption({ "tray", "Start in the tray at login, even if the bar is still loading." });
    parser.addOption({ "window", "Show the full window at startup." });
    parser.process(app);
    if (parser.isSet("demo")) {
        demo = cover(QImage(parser.value("demo")));
        if (demo.isNull()) {
            qCritical() << "Pass a readable portrait image to --demo";
            return 1;
        }
    }
    const bool interactive = app.platformName() != "offscreen" && !qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT");
    const bool hasTray = interactive && (QSystemTrayIcon::isSystemTrayAvailable() || parser.isSet("tray"));
    const QString service = "io.github.kradih.Fondo";
    auto bus = QDBusConnection::sessionBus();
    // Launching Fondo again should reopen the running camera session. Keep
    // demos independent so they can never take over a real webcam.
    const bool singleInstance = interactive && demo.isNull() && bus.isConnected();
    if (singleInstance && !bus.registerService(service)) {
        if (parser.isSet("tray")) return 0;
        const auto show = QDBusMessage::createMethodCall(service, "/Fondo", service, "Show");
        const auto reply = bus.call(show, QDBus::Block, 2000);
        if (reply.type() == QDBusMessage::ReplyMessage) return 0;
        qWarning() << "Could not activate Fondo:" << reply.errorMessage();
        return 1;
    }

    Backend backend(demo);

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.addImageProvider("fondo", new PreviewProvider(backend));
    engine.setInitialProperties({{"trayAvailable", hasTray}, {"visible", !hasTray || parser.isSet("window")}});
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    std::unique_ptr<Tray> tray;
    if (hasTray || singleInstance) {
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        auto *panel = window ? window->findChild<QWindow *>("trayPanel") : nullptr;
        if (!panel) return 1;
        tray = std::make_unique<Tray>(backend, *window, *panel);
        QObject::connect(&translator, &Translator::changed, tray.get(), &Tray::refresh);
        if (singleInstance)
            bus.registerObject("/Fondo", tray.get(), QDBusConnection::ExportScriptableSlots);
        if (hasTray) {
            tray->show();
            app.setQuitOnLastWindowClosed(false);
            if (!QSystemTrayIcon::isSystemTrayAvailable()) {
                // At login the shell may register after the app. Qt adds
                // the icon once the tray appears. Never strand a hidden app.
                QTimer::singleShot(15000, window, [window] {
                    if (QSystemTrayIcon::isSystemTrayAvailable()) return;
                    window->setProperty("trayAvailable", false);
                    QGuiApplication::setQuitOnLastWindowClosed(true);
                    window->show();
                });
            }
        }
    }
    if (interactive) backend.toggle();

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
