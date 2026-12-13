#pragma once

#include <QMenu>
#include <QSystemTrayIcon>

class Backend;
class QWindow;

class Tray : public QSystemTrayIcon {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.kradih.Fondo")

public:
    Tray(Backend &backend, QWindow &mainWindow, QWindow &panel);

    void refresh();

public slots:
    Q_SCRIPTABLE void Show();

private:
    void togglePanel();

    Backend &backend;
    QWindow &mainWindow;
    QWindow &panel;
    QMenu menu;
    QAction *capture, *open, *quit;
    const QIcon cameraOff{":/camera-off.svg"}, cameraIdle{":/camera-idle.svg"}, cameraOn{":/camera-on.svg"};
};
