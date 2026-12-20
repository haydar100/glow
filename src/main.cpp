// glow — finds the WiZ lights on the local network and controls them.

#include <QApplication>
#include <QGuiApplication>
#include <QSystemTrayIcon>
#include <QIcon>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>
#include <memory>

#ifdef Q_OS_WIN
#include <cstdio>
#include <windows.h>
#endif

#include "backend.h"
#include "cli.h"
#include "instance.h"
#include "scheduler.h"
#include "tray.h"
#include "theme.h"
#include "translator.h"

int main(int argc, char *argv[]) {
    // Commands run without a window, so they work from the bar, a script, or
    // a terminal with no display; QGuiApplication would abort without one.
    QStringList arguments;
    for (int i = 0; i < argc; ++i)
        arguments << QString::fromLocal8Bit(argv[i]);
    if (cli::isCommand(arguments)) {
#ifdef Q_OS_WIN
        // On Windows glow is a GUI program, so a command typed in a terminal
        // has nowhere to print; borrow the terminal's console, unless the
        // output is already going to a pipe or a file.
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_UNKNOWN)
                freopen("CONOUT$", "w", stdout);
            if (GetFileType(GetStdHandle(STD_ERROR_HANDLE)) == FILE_TYPE_UNKNOWN)
                freopen("CONOUT$", "w", stderr);
        }
#endif
        QCoreApplication app(argc, argv);
        app.setApplicationName("glow");
        app.setApplicationVersion("0.4.0");
        return cli::run(arguments);
    }

#ifdef Q_OS_WIN
    // The tray icon and its menu are Qt Widgets, which need a QApplication.
    QApplication app(argc, argv);
#else
    QGuiApplication app(argc, argv);
#endif
    app.setApplicationName("glow");
    app.setApplicationVersion("0.4.0");

    // Matches the window to glow.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("glow");
    app.setWindowIcon(QIcon::fromTheme("glow", QIcon(":/glow.svg")));

    QQuickStyle::setStyle("Material");

    // One Glow per user: opening it again brings the running window forward.
    // `omarchy agent look` draws a copy of its own, beside a running Glow.
    Instance instance;
    if (!qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT") && !instance.listen()) {
        instance.send("show");
        return 0;
    }

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend;
    Scheduler scheduler;
    backend.setScheduler([&scheduler](bool on) { scheduler.apply(on); });
    // Rewrites the job in case glow has moved since it was made.
    if (backend.circadianCount() > 0)
        scheduler.apply(true);

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
#ifdef Q_OS_WIN
    // Started at sign-in, Glow waits in the tray rather than opening its window.
    const bool inTray = arguments.contains("--tray") && QSystemTrayIcon::isSystemTrayAvailable();
    if (inTray)
        engine.setInitialProperties({{"visible", false}});
#endif
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

#ifdef Q_OS_WIN
    // With a tray icon, closing the window leaves Glow in the tray; Quit in
    // its menu, or Q in the window, ends it.
    std::unique_ptr<Tray> tray;
    if (QSystemTrayIcon::isSystemTrayAvailable()) {
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        tray = std::make_unique<Tray>(&backend, [window] {
            window->show();
            window->raise();
            window->requestActivate();
        });
        QObject::connect(&translator, &Translator::changed, tray.get(), &Tray::rebuild);
        tray->show();
        app.setQuitOnLastWindowClosed(false);
    }
#endif

    // `glow quit`, from the bar widget's Quit Glow, ends this window; opening
    // Glow again shows it.
    QObject::connect(&instance, &Instance::quitRequested, &app, &QCoreApplication::quit);
    QObject::connect(&instance, &Instance::showRequested, &app, [&engine] {
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst())) {
            window->show();
            window->raise();
            window->requestActivate();
        }
    });

    // The window is up first; the lights fill its list as they answer.
    QTimer::singleShot(0, &backend, &Backend::scan);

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
