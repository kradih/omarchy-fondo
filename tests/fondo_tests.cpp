#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QPainter>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>
#include <linux/videodev2.h>
#include <linux/uvcvideo.h>

#include "backend.h"
#include "scenes.h"
#include "segmenter.h"
#include "theme.h"
#include "translator.h"
#include "tray.h"

namespace {

// Pretend to be a virtual camera client. Never advertise a device from tests.
struct TestCamera : VirtualCamera {
    bool start() override {
        emit available();
        return true;
    }
    void push(const QImage &frame) override {
        if (!frame.isNull()) ++frames;
    }
    int frames = 0;
};

struct TestBackend : Backend {
    TestBackend() : Backend(cover(QImage(PORTRAIT))) {}
    std::unique_ptr<VirtualCamera> createOutput() override {
        auto camera = std::make_unique<TestCamera>();
        client = camera.get();
        return camera;
    }
    QPointer<TestCamera> client;
};

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class FondoTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void rendersFreshBackgrounds() {
        for (int style = 0; style < Scenes::Count; ++style) {
            const QImage a = Scenes::render(style, 23);
            QCOMPARE(a.size(), QSize(1280,720));
            QCOMPARE(a.format(), QImage::Format_RGB32);
            QCOMPARE(a, Scenes::render(style, 23));
            QVERIFY(a != Scenes::render(style, 77));
        }
        QVERIFY(Scenes::render(-1, 1).isNull());
    }

    void replacesEmptyScene() {
        Segmenter model;
        QImage blank(640, 480, QImage::Format_RGB32);
        blank.fill(Qt::black);
        const QImage scene = Scenes::render(0, 41);
        const QImage result = model.compose(blank, scene);
        QCOMPARE(result.size(), scene.size());
        QCOMPARE(result.pixel(640,360), scene.pixel(640,360));
        QCOMPARE(result.pixel(37,32), scene.pixel(37,32));
        QVERIFY(model.compose({}, scene).isNull());
    }

    void keepsPersonInFront() {
        Segmenter model;
        const QImage portrait = cover(QImage(PORTRAIT));
        QVERIFY(!portrait.isNull());
        const QImage scene = Scenes::render(0, 3);
        QImage result = model.compose(portrait, scene);
        QCOMPARE(result.size(), portrait.size());
        int fg = 0, bg = 0;
        for (int y=0; y<Height; y+=8) {
            for (int x=0; x<Width; x+=8) {
                if (result.pixel(x,y) == scene.pixel(x,y)) ++bg;
                if (result.pixel(x,y) == portrait.pixel(x,y)) ++fg;
            }
        }
        qInfo() << "Exact foreground / background samples:" << fg << bg;
        QVERIFY(fg > 1200);
        QVERIFY(bg > 1200);
        QElapsedTimer timer;
        timer.start();
        for (int i=0; i<20; ++i)
            QVERIFY(!model.compose(portrait, scene).isNull());
        qInfo() << timer.elapsed()/20.0 << "ms per 720p frame";
    }

    void vulkanMatchesCpu() {
        const auto devices = Segmenter::processors();
        const auto input = cover(QImage(PORTRAIT));
        const auto scene = Scenes::render(1, 21);
        const auto cpu = Segmenter().compose(input, scene);
        for (int i = 1; i < devices.size(); ++i) {
            qInfo() << "Checking" << devices[i];
            Segmenter model(i);
            const auto result = model.compose(input, scene);
            QCOMPARE(result.size(), cpu.size());
            double error = 0;
            for (int y=0; y<Height; y+=3)
                for (int x=0; x<Width; x+=3)
                    error += qAbs(qGreen(result.pixel(x,y)) - qGreen(cpu.pixel(x,y)));
            error *= 9.0/(Width*Height);
            QElapsedTimer timer;
            timer.start();
            for (int k=0; k<30; ++k)
                QVERIFY(!model.compose(input, scene).isNull());
            qInfo() << devices[i] << "mean green difference" << error << "ms/frame" << timer.elapsed()/30.0;
            QVERIFY(error < 6);
        }
    }

    void qualityModesFollowMovement() {
        const auto portrait = cover(QImage(PORTRAIT));
        QImage moved(Width, Height, QImage::Format_RGB32);
        moved.fill(Qt::black);
        QPainter painter(&moved);
        painter.drawImage(120, 0, portrait);
        painter.end();
        const auto scene = Scenes::render(1, 21);
        const auto eco = Segmenter(0, Segmenter::Eco).compose(portrait, scene);
        const auto balanced = Segmenter(0, Segmenter::Balanced).compose(portrait, scene);
        QVERIFY(!eco.isNull() && !balanced.isNull() && eco != balanced);

        QImage reference;
        const auto devices = Segmenter::processors();
        for (int i = 0; i < devices.size(); ++i) {
            Segmenter model(i, Segmenter::Studio);
            const auto still = model.compose(portrait, scene);
            QElapsedTimer timer;
            timer.start();
            const auto next = model.compose(moved, scene);
            qInfo() << "Studio, second frame" << devices[i] << timer.elapsed() << "ms";
            QCOMPARE(next.size(), scene.size());
            QVERIFY(next != still && next != scene && next != moved);
            if (!i) {
                reference = next;
                // The second frame should carry information from the first.
                QVERIFY(next != Segmenter(0, Segmenter::Studio).compose(moved, scene));
                QCOMPARE(still, Segmenter(0, Segmenter::Studio).compose(portrait, scene));
            } else {
                // A low average error can hide thousands of isolated holes.
                int outliers = 0;
                double error = 0;
                for (int y = 0; y < Height; ++y) {
                    for (int x = 0; x < Width; ++x) {
                        const int delta = qAbs(qGreen(next.pixel(x,y)) - qGreen(reference.pixel(x,y)));
                        error += delta;
                        if (delta > 64) ++outliers;
                    }
                }
                qInfo() << "Studio mean error" << error / (Width*Height) << "outliers" << outliers;
                QVERIFY(error / (Width*Height) < 2);
                QVERIFY(outliers < Width*Height / 1000);
            }
        }
    }

    void cameraControlProtocol() {
        int zoom = 140, writes = 0;
        unsigned tracking = 1, supported = 1;
        bool reject = false;
        CameraControls::Request request = [&](unsigned long op, void *arg) -> int {
            if (op == VIDIOC_QUERYCTRL) {
                auto &info = *static_cast<v4l2_queryctrl *>(arg);
                if (info.id == V4L2_CID_ZOOM_ABSOLUTE || info.id == V4L2_CID_PAN_ABSOLUTE) {
                    info.type = V4L2_CTRL_TYPE_INTEGER;
                    info.minimum = 100;
                    info.maximum = 300;
                    info.default_value = 120;
                    info.step = 10;
                    if (info.id == V4L2_CID_PAN_ABSOLUTE) info.flags = V4L2_CTRL_FLAG_READ_ONLY;
                    return 0;
                }
#ifdef V4L2_CID_UVC_REGION_OF_INTEREST_AUTO
                if (info.id == V4L2_CID_UVC_REGION_OF_INTEREST_AUTO) {
                    info.type = V4L2_CTRL_TYPE_BITMASK;
                    info.maximum = supported;
                    return 0;
                }
#endif
                return -1;
            }
            auto &control = *static_cast<v4l2_control *>(arg);
            if (op == VIDIOC_G_CTRL) {
                control.value = control.id == V4L2_CID_ZOOM_ABSOLUTE ? zoom : int(tracking);
                return 0;
            }
            if (op != VIDIOC_S_CTRL || reject) return -1;
            ++writes;
            if (control.id == V4L2_CID_ZOOM_ABSOLUTE) zoom = control.value;
            else tracking = control.value;
            return 0;
        };
        auto values = CameraControls::read(request);
        QCOMPARE(values.keys(), QStringList{"zoom"});
        QCOMPARE(values["zoom"].toMap()["value"].toInt(), 140);
        QVERIFY(!CameraControls::write(request, "pan", 110));
        QVERIFY(!CameraControls::write(request, "invalid", 0));
        QVERIFY(!CameraControls::write(request, "tracking", 1));
        QCOMPARE(writes, 0);
        QVERIFY(CameraControls::write(request, "zoom", 169));
        QCOMPARE(zoom, 160);
        QVERIFY(CameraControls::write(request, "zoom", 800));
        QCOMPARE(zoom, 300);
        reject = true;
        QVERIFY(!CameraControls::write(request, "zoom", 120));
        QCOMPARE(zoom, 300);
#ifdef V4L2_CID_UVC_REGION_OF_INTEREST_AUTO
        reject = false;
        supported |= V4L2_UVC_REGION_OF_INTEREST_AUTO_DETECT_AND_TRACK;
        QVERIFY(CameraControls::read(request).contains("tracking"));
        QVERIFY(CameraControls::write(request, "tracking", 1));
        QCOMPARE(tracking, 0x21u);
        QVERIFY(CameraControls::read(request)["tracking"].toBool());
        QVERIFY(CameraControls::write(request, "tracking", 0));
        QCOMPARE(tracking, 1u);
#endif
        CameraControls missing("demo");
        QVERIFY(missing.read().isEmpty());
        QVERIFY(!missing.write("zoom", 125));
    }

    void followsClosePortrait_data() {
        QTest::addColumn<int>("quality");
        QTest::newRow("Eco") << int(Segmenter::Eco);
        QTest::newRow("Balanced") << int(Segmenter::Balanced);
        QTest::newRow("Studio") << int(Segmenter::Studio);
    }

    void followsClosePortrait() {
        QFETCH(int, quality);
        Segmenter model(0, Segmenter::Quality(quality));
        const auto portrait = cover(QImage(PORTRAIT));
        QImage scene(Width, Height, QImage::Format_RGB32);
        scene.fill(Qt::darkBlue);
        auto position = [&](int dx) {
            QImage source = scene.copy();
            QPainter painter(&source);
            painter.drawImage(dx, 0, portrait);
            painter.end();
            return source;
        };
        auto headX = [](const QImage &mask) {
            int sum = 0, count = 0;
            for (int y = 0; y < 300; y += 2)
                for (int x = 0; x < Width; x += 2)
                    if (mask.constScanLine(y)[x] >= 160) {
                        sum += x;
                        ++count;
                    }
            return count ? sum / count : -1;
        };
        // At this distance the shoulders reach the bottom of the frame.
        // Compare both ends of a 300 px move with and without following.
        QImage mask;
        const auto left = position(-60), right = position(240);
        model.compose(left, scene, false, false, &mask);
        const int initial = headX(mask);
        QVERIFY(initial > 0 && initial < Width/2 - 100);
        for (int i = 0; i < 10; ++i) model.compose(left, scene, false, true, &mask);
        const int followedLeft = headX(mask);
        for (int i = 1; i <= 5; ++i) model.compose(position(-60 + i*60), scene, false, true, &mask);
        for (int i = 0; i < 10; ++i) model.compose(right, scene, false, true, &mask);
        const int followedRight = headX(mask);
        model.compose(right, scene, false, false, &mask);
        const int finalX = headX(mask);
        qInfo() << "Head X, original" << initial << finalX << "framed" << followedLeft << followedRight;
        QVERIFY(finalX - initial > 280);
        QVERIFY(qAbs(followedLeft - Width/2) < 40);
        QVERIFY(qAbs(followedRight - Width/2) < 40);
    }

    void framingKeepsMaskAligned() {
        QImage source(Width, Height, QImage::Format_RGB32);
        source.fill(Qt::black);
        QPainter painter(&source);
        painter.drawImage(QRect(200, 160, 560, 560), QImage(PORTRAIT));
        painter.end();
        const auto scene = Scenes::render(1, 21);
        Segmenter model;
        QImage before, after;
        model.compose(source, scene, false, false, &before);
        for (int i = 0; i < 6; ++i)
            model.compose(source, scene, false, true, &after);
        QCOMPARE(after.format(), QImage::Format_Grayscale8);
        QCOMPARE(after.size(), source.size());
        QVERIFY(before != after);
        auto coverage = [](const QImage &mask) {
            int pixels = 0;
            for (int i = 0; i < Width*Height; ++i)
                if (mask.constBits()[i] > 160) ++pixels;
            return pixels;
        };
        QVERIFY(coverage(after) > coverage(before));
        QImage mirrored;
        const auto composite = model.compose(source, scene, true, false, &mirrored);
        for (int y = 0; y < Height; y += 16) {
            for (int x = 0; x < Width; x += 16) {
                if (mirrored.constScanLine(y)[x] == 0) QCOMPARE(composite.pixel(x,y), scene.pixel(x,y));
                else if (mirrored.constScanLine(y)[x] == 255) QCOMPARE(composite.pixel(x,y), source.pixel(Width-1-x,y));
            }
        }
    }

    void idleUntilRequested() {
        TestBackend backend;
        backend.toggle();
        QTRY_VERIFY(backend.idle());
        QVERIFY(backend.running() && backend.published());
        QVERIFY(!backend.capturing() && !backend.live());
        QCOMPARE(backend.gallery(), 0);
        QCOMPARE(backend.camera(), -1);
        QCOMPARE(backend.client->frames, 0);

        // A brief request may end before asynchronous discovery finishes.
        emit backend.client->demandChanged(true);
        emit backend.client->demandChanged(false);
        QTRY_VERIFY(backend.gallery() > 0 && backend.idle());
        QTRY_COMPARE(backend.processors(), Segmenter::processors());
        backend.selectProcessor(0);
        QCOMPARE(backend.client->frames, 0);
        for (int i = 0; i < 2; ++i) {
            const int before = backend.client->frames;
            emit backend.client->demandChanged(true);
            QTRY_VERIFY_WITH_TIMEOUT(backend.client->frames > before + 1, 12000);
            QVERIFY(backend.live() && !backend.idle());
            emit backend.client->demandChanged(false);
            QTRY_VERIFY(backend.idle());
            QVERIFY(backend.published() && !backend.capturing() && !backend.live());
            QCOMPARE(backend.fps(), 0);
            const int after = backend.client->frames;
            QTest::qWait(150);
            QCOMPARE(backend.client->frames, after);
        }
        emit backend.client->demandChanged(true);
        backend.toggle();
        QVERIFY(!backend.client && !backend.running());
        backend.toggle();
        QTRY_VERIFY(backend.idle());
        QVERIFY(!backend.capturing());
        emit backend.client->failed();
        QTRY_VERIFY(!backend.running());
        QVERIFY(!backend.notice().isEmpty());
    }

    void cameraLifecycle() {
        TestBackend backend;
        backend.prepare();
        QTRY_VERIFY(backend.gallery() > 0 && backend.camera() == 0);
        QTRY_COMPARE(backend.processors(), Segmenter::processors());
        backend.selectProcessor(0);
        QCOMPARE(backend.processor(), 0);
        backend.choose(2);
        QCOMPARE(backend.style(), 2);
        backend.toggle();
        emit backend.client->demandChanged(true);
        QTRY_VERIFY_WITH_TIMEOUT(backend.live(), 12000);
        const auto frame = backend.image("preview");
        QVERIFY(!frame.isNull());
        QCOMPARE(backend.quality(), Segmenter::Balanced);
        backend.selectQuality(-1);
        backend.selectQuality(3);
        QCOMPARE(backend.quality(), Segmenter::Balanced);
        for (auto quality : {Segmenter::Eco, Segmenter::Studio, Segmenter::Balanced}) {
            backend.selectQuality(quality);
            const int revision = backend.revision();
            QTRY_VERIFY_WITH_TIMEOUT(backend.revision() > revision, 12000);
            QCOMPARE(backend.quality(), quality);
            QVERIFY(backend.live() && backend.notice().isEmpty());
        }
        backend.setPreviewMask(true);
        QTRY_COMPARE(backend.image("preview/1").format(), QImage::Format_Grayscale8);
        QCOMPARE(backend.image("frame/1").format(), QImage::Format_RGB32);
        backend.setPreviewMask(false);
        QCOMPARE(backend.image("preview/1"), backend.image("frame/1"));
        backend.setMirror(true);
        QTRY_VERIFY(backend.image("preview") != frame);
        if (backend.processors().size() > 1) {
            backend.selectProcessor(1);
            QCOMPARE(backend.processor(), 1);
            const int serial = backend.revision();
            QTRY_VERIFY_WITH_TIMEOUT(backend.revision() > serial, 12000);
            QCOMPARE(backend.processor(), 1);
        }
        backend.toggle();
        QVERIFY(!backend.live());
        QVERIFY(!backend.running());
        QVERIFY(backend.image("preview") != frame);
    }

    void appliesFantasiBackground() {
        QTemporaryDir bin;
        QVERIFY(bin.isValid());
        const auto fake = bin.filePath("fantasi");
        const auto fixture = bin.filePath("result.png");
        const auto replacement = Scenes::render(2, 231);
        QVERIFY(replacement.save(fixture));
        QVERIFY(write(fake, "#!/bin/sh\ntest \"$1\" = generate || exit 1\ntest \"$2\" = 'A sunny valley' || exit 1\n"
                           "printf '{\"path\":\"%s/result.png\"}' \"${0%/*}\"\n"));
        QVERIFY(QFile::setPermissions(fake, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        Backend backend(cover(QImage(PORTRAIT)));
        backend.prepare();
        QTRY_VERIFY(backend.gallery() > 0);
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", bin.path().toUtf8());
        backend.generate("A sunny valley");
        qputenv("PATH", path);
        QTRY_VERIFY(!backend.generating());
        QVERIFY2(backend.hasCustom(), qPrintable(backend.notice()));
        QCOMPARE(backend.style(), int(Scenes::Count));
        QCOMPARE(backend.image("preview"), replacement);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void traySwitchesCamerasWithoutRestarting() {
        // Both inputs use the demo portrait without touching physical cameras.
        struct TwoCameras : TestBackend {
            bool usbConnected = true;
            QStringList cameras() const override {
                auto names = Backend::cameras();
                if (usbConnected && !names.isEmpty()) names << "USB webcam";
                return names;
            }
        } backend;
        QTemporaryDir dir;
        Theme theme(dir.path());
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("fondo", new PreviewProvider(backend));
        engine.setInitialProperties({{"trayAvailable", true}, {"visible", false}});
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        auto *panel = window->findChild<QQuickWindow *>("trayPanel");
        QVERIFY(panel);
        Tray tray(backend, *window, *panel);
        auto *menu = tray.contextMenu()->actions().at(1)->menu();
        auto *picker = item(panel->contentItem(), "trayCamera");
        auto *editor = item(window->contentItem(), "camera");
        QVERIFY(menu && picker && editor);
        QVERIFY(!picker->isEnabled());
        backend.toggle();
        QTRY_VERIFY(backend.idle());
        const auto output = backend.client;

        // The context menu can be the first UI opened after login.
        emit tray.contextMenu()->aboutToShow();
        QCOMPARE(backend.gallery(), 0);
        const auto choices = menu->actions();
        QCOMPARE(choices.size(), 2);
        QVERIFY(choices.first()->isChecked());
        QCOMPARE(choices.last()->text(), "USB webcam");
        choices.last()->trigger();
        QCOMPARE(backend.camera(), 1);
        QCOMPARE(picker->property("currentIndex").toInt(), 1);
        QCOMPARE(editor->property("currentIndex").toInt(), 1);
        QVERIFY(!window->isVisible() && !panel->isVisible());

        // The first reader locks the input even before preparation completes.
        backend.setDemand(true);
        QVERIFY(!backend.capturing());
        QVERIFY(!picker->isEnabled() && !editor->isEnabled() && !choices.first()->isEnabled());
        backend.selectCamera(0);
        QCOMPARE(backend.camera(), 1);
        backend.setDemand(false);
        tray.activated(QSystemTrayIcon::Trigger);
        QVERIFY(QTest::qWaitForWindowActive(panel));
        auto *popup = picker->property("popup").value<QObject *>();
        QVERIFY(popup);
        auto openPicker = [&] {
            QTest::mouseClick(panel, Qt::LeftButton, Qt::NoModifier,
                              picker->mapToScene(picker->boundingRect().center()).toPoint());
            QTRY_VERIFY(popup->property("opened").toBool());
        };
        openPicker();
        QTest::keyClick(panel, Qt::Key_Home);
        QTest::keyClick(panel, Qt::Key_Return);
        QTRY_VERIFY(!popup->property("visible").toBool());
        QCOMPARE(backend.camera(), 0);
        QCOMPARE(editor->property("currentIndex").toInt(), 0);
        QVERIFY(choices.first()->isChecked() && !choices.last()->isChecked());
        QVERIFY(backend.client == output && backend.idle() && !backend.capturing());
        QCOMPARE(output->frames, 0);

        // A reader arriving with the list open must not allow a stale selection.
        openPicker();
        backend.selectProcessor(0);
        emit output->demandChanged(true);
        QTRY_VERIFY_WITH_TIMEOUT(backend.live(), 12000);
        QTRY_VERIFY(!popup->property("visible").toBool());
        QVERIFY(!picker->isEnabled() && !editor->isEnabled() && !choices.last()->isEnabled());
        choices.last()->trigger();
        backend.selectCamera(1);
        QCOMPARE(backend.camera(), 0);
        emit output->demandChanged(false);
        QTRY_VERIFY(backend.idle());
        QVERIFY(picker->isEnabled() && editor->isEnabled() && choices.last()->isEnabled());
        choices.last()->trigger();
        QCOMPARE(backend.camera(), 1);
        QVERIFY(backend.client == output && backend.idle() && !backend.capturing());

        backend.toggle();
        choices.first()->trigger();
        QCOMPARE(backend.camera(), 0);
        QVERIFY(!backend.running());
        backend.usbConnected = false;
        emit backend.sourcesChanged();
        QCOMPARE(menu->actions().size(), 1);
        QVERIFY(menu->actions().first()->isChecked());
        QCOMPARE(picker->property("count").toInt(), 1);
    }

    void traySharesCameraSession() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        TestBackend backend;
        QStringList warnings;
        QQmlApplicationEngine engine;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors) warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("fondo", new PreviewProvider(backend));
        engine.setInitialProperties({{"trayAvailable", true}, {"visible", false}});
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window && !window->isVisible());
        auto *panel = window->findChild<QQuickWindow *>("trayPanel");
        QVERIFY(panel && !panel->isVisible());

        // Drive the real tray actions without registering with the desktop.
        Tray tray(backend, *window, *panel);
        const auto actions = tray.contextMenu()->actions();
        auto *start = actions.first();
        const auto offIcon = tray.icon().cacheKey();
        QVERIFY(!tray.icon().isNull());
        QTRY_VERIFY(start->isEnabled());
        QVERIFY(!backend.running());
        QCOMPARE(start->text(), "Start camera");
        backend.toggle();
        QTRY_VERIFY(backend.idle());
        const auto idleIcon = tray.icon().cacheKey();
        QVERIFY(offIcon != idleIcon);
        QVERIFY(tray.toolTip().contains("Idle"));

        // With focus following the mouse, the window under the gap between
        // the bar and the panel gets focus before the pointer reaches us.
        QWindow desktop;
        desktop.setGeometry(0, 0, 800, 600);
        desktop.show();
        QVERIFY(QTest::qWaitForWindowActive(&desktop));
        panel->setPosition(400, 36);
        auto crossGap = [&] {
            QTest::mouseMove(&desktop, {700, 12});
            tray.activated(QSystemTrayIcon::Trigger);
            QVERIFY(QTest::qWaitForWindowActive(panel));
            QTest::mouseMove(&desktop, {700, 32});
            desktop.requestActivate();
            QVERIFY(QTest::qWaitForWindowActive(&desktop));
            QVERIFY(panel->isVisible());
        };
        crossGap();
        QTest::mouseMove(panel, {16, 8});
        panel->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(panel));
        QTest::mouseMove(&desktop, {700, 12});
        desktop.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&desktop));
        QVERIFY(!panel->isVisible());

        // A second tray click can still dismiss the panel mid-crossing.
        crossGap();
        tray.activated(QSystemTrayIcon::Trigger);
        QVERIFY(!panel->isVisible());
        desktop.hide();

        tray.activated(QSystemTrayIcon::Trigger);
        QVERIFY(QTest::qWaitForWindowExposed(panel));
        QVERIFY(!window->isVisible());
        QTRY_VERIFY(backend.gallery() > 0);
        backend.selectProcessor(0);
        auto click = [](QQuickWindow *surface, const QString &name) {
            auto *control = item(surface->contentItem(), name);
            QVERIFY2(control && control->isVisible() && control->isEnabled(), qPrintable(name));
            QTest::mouseClick(surface, Qt::LeftButton, Qt::NoModifier,
                              control->mapToScene(control->boundingRect().center()).toPoint());
        };
        click(panel, "trayScene2");
        QCOMPARE(backend.style(), 2);
        click(panel, "trayMirror");
        click(panel, "trayFollow");
        QVERIFY(backend.mirror() && backend.autoFrame());
        QVERIFY(backend.idle() && !backend.capturing());
        QCOMPARE(start->text(), "Stop camera");
        emit backend.client->demandChanged(true);
        QTRY_VERIFY_WITH_TIMEOUT(backend.live(), 12000);
        QVERIFY(idleIcon != tray.icon().cacheKey());
        QVERIFY(tray.toolTip().contains("Live"));
        click(panel, "trayOpen");
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(!panel->isVisible());
        QVERIFY(item(window->contentItem(), "followPerson")->property("checked").toBool());
        QCOMPARE(item(window->contentItem(), "startButton")->property("text").toString(), "Stop camera");
        click(window, "hideToTray");
        QVERIFY(!window->isVisible() && backend.live());
        start->trigger();
        QVERIFY(!backend.running());
        QCOMPARE(tray.icon().cacheKey(), offIcon);
        start->trigger();
        QVERIFY(backend.running());
        actions.at(2)->trigger();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(window->close());
        QVERIFY(backend.running());
        tray.activated(QSystemTrayIcon::Trigger);
        QVERIFY(QTest::qWaitForWindowActive(panel));
        click(panel, "trayCapture");
        QVERIFY(!backend.running());
        click(panel, "trayCapture");
        QTRY_VERIFY(backend.idle() && !backend.capturing());
        QTest::keyClick(panel, Qt::Key_Escape);
        QTRY_VERIFY(!panel->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        TestBackend backend;

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.addImageProvider("fondo", new PreviewProvider(backend));
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QVERIFY(!item(window->contentItem(), "hideToTray")->isVisible());
        QTRY_VERIFY(backend.gallery() > 0);
        QTRY_COMPARE(backend.processors(), Segmenter::processors());
        backend.selectProcessor(0);
        auto *button = item(window->contentItem(), "startButton");
        QVERIFY(button && button->isEnabled());
        auto *quality = item(window->contentItem(), "quality");
        QVERIFY(quality);
        QCOMPARE(quality->property("count").toInt(), 3);
        QCOMPARE(quality->property("currentIndex").toInt(), int(Segmenter::Balanced));
        QVERIFY(QMetaObject::invokeMethod(quality, "activated", Q_ARG(int, 0)));
        QCOMPARE(backend.quality(), Segmenter::Eco);
        QVERIFY(backend.resolutions().isEmpty());
        backend.selectResolution(0);
        QCOMPARE(backend.resolution(), -1);
        auto *follow = item(window->contentItem(), "followPerson");
        QVERIFY(follow && follow->isVisible() && !follow->property("checked").toBool());
        QTest::keyClick(window, Qt::Key_C);
        auto *panel = window->findChild<QObject *>("cameraPanel");
        QVERIFY(panel);
        QTRY_VERIFY(panel->property("opened").toBool());
        QVERIFY(backend.controls().isEmpty());
        QVERIFY(!item(window->contentItem(), "resolution")->isVisible());
        QVERIFY(!item(window->contentItem(), "tracking")->isVisible());
        auto *framing = item(window->contentItem(), "autoFrame");
        QVERIFY(framing && framing->isVisible());
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(!backend.running());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, framing->mapToScene(framing->boundingRect().center()).toPoint());
        QVERIFY(backend.autoFrame());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!panel->property("visible").toBool());
        QVERIFY(follow->property("checked").toBool());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, follow->mapToScene(follow->boundingRect().center()).toPoint());
        QVERIFY(!backend.autoFrame());
        QVERIFY(!framing->property("checked").toBool());
        QTest::keyClick(window, Qt::Key_3);
        QCOMPARE(backend.style(), 2);
        const auto old = backend.image("preview");
        QTest::keyClick(window, Qt::Key_R);
        QTRY_VERIFY(backend.image("preview") != old);
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(backend.idle());
        emit backend.client->demandChanged(true);
        QTRY_VERIFY(backend.live());
        QTest::keyClick(window, Qt::Key_F);
        QCOMPARE(window->property("clean").toBool(), true);
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(window->property("clean").toBool(), false);
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(!backend.running());
        QTest::keyClick(window, Qt::Key_T);
        auto *prompt = window->findChild<QObject *>("prompt");
        QVERIFY(prompt);
        QTRY_VERIFY(prompt->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!prompt->property("visible").toBool());
        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(FondoTests)
#include "fondo_tests.moc"
