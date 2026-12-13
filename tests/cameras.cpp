#include "backend.h"

#include <QGuiApplication>
#include <QTest>

// Only launched explicitly. It never writes pictures or opens a video output.
int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    Backend backend;
    backend.prepare();
    if (!QTest::qWaitFor([&] { return backend.gallery() && backend.camera() >= 0; }, 8000)) {
        qCritical() << "No cameras detected";
        return 1;
    }
    if (app.arguments().contains("--controls")) {
        const auto cameras = backend.cameras();
        for (int i = 0; i < cameras.size(); ++i) {
            backend.selectCamera(i);
            const bool follow = backend.autoFrame();
            backend.openControls();
            const auto sizes = backend.resolutions();
            qInfo() << cameras.at(i) << sizes << backend.controls().keys() << "Follow me" << follow;
            if (follow != backend.controls().value("tracking").toBool()) return 1;
            // Software changes must neither write to the camera nor disappear
            // when the controls panel is reopened.
            backend.setAutoFrame(!follow);
            backend.closeControls();
            backend.openControls();
            if (backend.autoFrame() == follow || backend.controls().value("tracking").toBool() != follow) return 1;
            backend.closeControls();
            if (!backend.controls().isEmpty() || backend.capturing() || backend.running()) return 1;
            if (sizes.isEmpty()) continue;
            const int initial = backend.resolution();
            if (initial < 0 || initial >= sizes.size()) return 1;
            const int other = (initial + 1) % sizes.size();
            backend.selectResolution(other);
            backend.selectCamera((i + 1) % cameras.size());
            backend.selectCamera(i);
            if (backend.resolution() != other || backend.resolutions() != sizes || backend.autoFrame() == follow)
                return 1;
            backend.selectResolution(initial);
        }
        return 0;
    }
    const auto processors = Segmenter::processors();
    if (!QTest::qWaitFor([&] { return processors == backend.processors(); }, 5000)) return 1;
    const auto cameras = backend.cameras();
    bool success = true;
    for (int i=0; i<cameras.size(); ++i) {
        backend.selectCamera(i);
        backend.selectProcessor(i % processors.size());
        const int before = backend.revision();
        qInfo() << "Opening" << cameras.at(i) << "using" << backend.processors().at(backend.processor());
        backend.setDemand(true);
        const bool finished = QTest::qWaitFor([&] {
            return (!backend.capturing() && !backend.notice().isEmpty())
                || (backend.fps() > 0 && backend.revision() >= before+20);
        }, 14000);
        const int frames = backend.revision()-before;
        const int fps = backend.fps();
        const bool ok = finished && backend.live() && frames >= 20 && !backend.running() && backend.notice().isEmpty();
        qInfo() << (ok ? "PASS" : "FAIL") << frames << "frames," << fps << "fps" << backend.notice();
        backend.setDemand(false);
        success &= ok;
    }
    return success ? 0 : 1;
}
