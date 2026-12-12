#include "backend.h"

#include <QGuiApplication>
#include <QTest>

// Only launched explicitly. It never writes pictures or opens a video output.
int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    Backend backend;
    if (!QTest::qWaitFor([&] { return backend.gallery() && backend.camera() >= 0; }, 8000)) {
        qCritical() << "No cameras detected";
        return 1;
    }
    const auto processors = Segmenter::processors();
    QTest::qWaitFor([&] { return processors == backend.processors(); }, 5000);
    const auto cameras = backend.cameras();
    bool success = true;
    for (int i=0; i<cameras.size(); ++i) {
        backend.selectCamera(i);
        backend.selectProcessor(i % processors.size());
        const int before = backend.revision();
        qInfo() << "Opening" << cameras.at(i) << "using" << backend.processors().at(backend.processor());
        backend.toggle();
        QTest::qWaitFor([&] { return !backend.running() || (backend.fps() > 0 && backend.revision() >= before+20); }, 14000);
        const int frames = backend.revision()-before;
        const int fps = backend.fps();
        const bool ok = backend.live() && frames >= 20 && !backend.publishing() && backend.notice().isEmpty();
        qInfo() << (ok ? "PASS" : "FAIL") << frames << "frames," << fps << "fps" << backend.notice();
        if (backend.running()) backend.toggle();
        success &= ok;
    }
    return success ? 0 : 1;
}
