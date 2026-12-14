#include "tray.h"
#include "backend.h"

#include <QApplication>
#include <QScreen>
#include <QWindow>
#ifdef HAVE_LAYER_SHELL
#include <LayerShellQt/Window>
#endif

Tray::Tray(Backend &backend, QWindow &mainWindow, QWindow &panel)
    : backend(backend), mainWindow(mainWindow), panel(panel) {
    capture = menu.addAction({}, &backend, &Backend::toggle);
    cameraMenu = menu.addMenu(QString());
    noCamera.setEnabled(false);
    connect(&menu, &QMenu::aboutToShow, &backend, &Backend::prepareCameras);
    connect(cameraMenu, &QMenu::aboutToShow, &backend, &Backend::prepareCameras);
    open = menu.addAction({}, this, &Tray::Show);
    menu.addSeparator();
    quit = menu.addAction({}, qApp, &QCoreApplication::quit);
    setContextMenu(&menu);
    connect(&panel, SIGNAL(openRequested()), this, SLOT(Show()));
    connect(this, &QSystemTrayIcon::activated, this, [this](ActivationReason reason) {
        if (reason == Trigger) togglePanel();
        if (reason == DoubleClick) Show();
    });
    connect(&backend, &Backend::sourcesChanged, this, &Tray::refreshCameras);
    connect(&backend, &Backend::statusChanged, this, &Tray::refresh);
    refreshCameras();
    refresh();

#ifdef HAVE_LAYER_SHELL
    // Hyprland tiles normal top-level windows and ignores client coordinates.
    // Only the popover gets a layer surface, on the monitor with the tray.
    if (qApp->platformName() == "wayland" && !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE")) {
        using Layer = LayerShellQt::Window;
        auto *layer = Layer::get(&panel);
        layer->setScope("fondo-tray");
        layer->setLayer(Layer::LayerOverlay);
        layer->setAnchors({Layer::AnchorTop, Layer::AnchorRight});
        layer->setMargins({0, 8, 10, 0});
        layer->setExclusiveZone(0);
        layer->setWantsToBeOnActiveScreen(true);
        layer->setKeyboardInteractivity(Layer::KeyboardInteractivityOnDemand);
    }
#endif
}

void Tray::refresh() {
    const auto &symbol = backend.capturing() ? cameraOn : backend.running() ? cameraIdle : cameraOff;
    if (icon().cacheKey() != symbol.cacheKey()) setIcon(symbol);
    const QString state = backend.live() ? tr("Live") : backend.idle() ? tr("Idle")
                          : backend.running() ? tr("Starting…") : tr("Camera off");
    QString tip = "Fondo · " + state;
    if (!backend.running() && !backend.notice().isEmpty()) tip += "\n" + backend.notice();
    if (toolTip() != tip) setToolTip(tip);
    capture->setText(backend.running() ? tr("Stop camera") : tr("Start camera"));
    cameraMenu->setTitle(tr("Camera"));
    cameraChoices.setEnabled(!backend.hasReaders());
    noCamera.setText(tr("No camera detected"));
    open->setText(tr("Open Fondo"));
    quit->setText(tr("Quit"));
}

void Tray::refreshCameras() {
    // Keep the actions alive when a selection changes, including while a
    // desktop tray host is displaying the menu over D-Bus.
    const auto names = backend.cameras();
    if (cameraMenu->isEmpty() || cameraNames != names) {
        cameraMenu->clear();
        cameraNames = names;
        if (names.isEmpty()) cameraMenu->addAction(&noCamera);
        for (int i = 0; i < names.size(); ++i) {
            auto *action = cameraMenu->addAction(QString(names[i]).replace("&", "&&"), this,
                                                 [this, i] { backend.selectCamera(i); });
            action->setCheckable(true);
            cameraChoices.addAction(action);
        }
    }
    if (auto *current = cameraChoices.actions().value(backend.camera())) current->setChecked(true);
}

void Tray::Show() {
    panel.hide();
    if (mainWindow.visibility() == QWindow::Minimized) mainWindow.showNormal();
    else mainWindow.show();
    if (qApp->platformName() == "xcb") mainWindow.raise();
    mainWindow.requestActivate();
}

void Tray::togglePanel() {
    if (panel.isVisible()) {
        panel.hide();
        return;
    }
    if (qApp->platformName() == "xcb") {
        const auto anchor = geometry().isValid() ? geometry().center() : QCursor::pos();
        if (auto *screen = QGuiApplication::screenAt(anchor)) {
            const QRect area = screen->availableGeometry().adjusted(8, 8, -8, -8);
            const int x = qBound(area.left(), anchor.x() - panel.width()/2, area.right() - panel.width());
            panel.setPosition(x, anchor.y() < area.center().y() ? area.top() : area.bottom() - panel.height());
        }
    }
    panel.show();
    panel.requestActivate();
}
