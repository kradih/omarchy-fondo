#include "backend.h"
#include "scenes.h"

#include <QFutureWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QtConcurrentRun>
#include <cmath>
#include <turbojpeg.h>

namespace {
struct Render {
    QImage frame;
    bool damaged = false;
};

// Some USB cameras deliver truncated MJPEG packets. A permissive decoder
// substitutes gray rows, which would otherwise reach both the model and viewer.
QImage decode(QVideoFrame frame) {
    if (frame.pixelFormat() != QVideoFrameFormat::Format_Jpeg) return frame.toImage();
    if (!frame.map(QVideoFrame::ReadOnly)) return {};
    QImage result;
    auto decoder = tj3Init(TJINIT_DECOMPRESS);
    const auto *bytes = frame.bits(0);
    const auto size = frame.mappedBytes(0);
    if (decoder && bytes && size > 0 && tj3Set(decoder, TJPARAM_STOPONWARNING, 1) == 0 &&
        tj3DecompressHeader(decoder, bytes, size) == 0 &&
        tj3Get(decoder, TJPARAM_JPEGWIDTH) == frame.width() &&
        tj3Get(decoder, TJPARAM_JPEGHEIGHT) == frame.height()) {
        result = QImage(frame.size(), QImage::Format_RGB32);
        if (result.isNull() || tj3Decompress8(decoder, bytes, size, result.bits(), result.bytesPerLine(), TJPF_BGRA) != 0)
            result = {};
    }
    if (decoder) tj3Destroy(decoder);
    frame.unmap();
    return result;
}

QCameraFormat preferredFormat(const QCameraDevice &camera) {
    double best = 1e9;
    QCameraFormat choice;
    for (const auto &f : camera.videoFormats()) {
        auto s = f.resolution();
        double score = std::abs(s.width()-Width) + std::abs(s.height()-Height)
            + std::abs(30-f.maxFrameRate()) * (f.maxFrameRate()<25 ? 150 : 4);
        if (score < best) {
            best = score;
            choice = f;
        }
    }
    return choice;
}
}

Backend::Backend(const QImage &demo, QObject *parent) : QObject(parent), sample(demo) {
    rebuild(-1);
    QTimer::singleShot(0, this, &Backend::discover);
    watchdog.setSingleShot(true);
    connect(&watchdog, &QTimer::timeout, this, [this] {
        stop(tr("No frames received. Check camera access or close other camera apps."));
    });
    demoTimer.setTimerType(Qt::PreciseTimer);
    connect(&demoTimer, &QTimer::timeout, this, [this] { submit({}); });
    connect(&fantasi, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            busy = false;
            report(tr("Fantasi is unavailable. Use a built-in scene or install Fantasi."));
        }
    });
    connect(&fantasi, &QProcess::finished, this, [this](int code, QProcess::ExitStatus exit) {
        const auto json = QJsonDocument::fromJson(fantasi.readAllStandardOutput()).object();
        const auto path = json.value("path").toString();
        const auto error = QString::fromUtf8(fantasi.readAllStandardError()).trimmed();
        if (code != 0 || exit != QProcess::NormalExit || path.isEmpty()) {
            busy = false;
            report(error.isEmpty() ? tr("Start an image model in Fantasi and try again.") : error.left(350));
            return;
        }
        auto *job = new QFutureWatcher<QImage>(this);
        connect(job, &QFutureWatcher<QImage>::finished, this, [this,job] {
            auto result = job->result();
            job->deleteLater();
            busy = false;
            if (result.isNull()) {
                report(tr("Could not read the generated image."));
                return;
            }
            if (hasCustom()) backgrounds.last() = result;
            else backgrounds.append(result);
            choose(Scenes::Count);
            emit statusChanged();
        });
        job->setFuture(QtConcurrent::run([path] { return cover(QImage(path)); }));
    });
}

Backend::~Backend() {
    stop();
    if (fantasi.state() != QProcess::NotRunning) {
        fantasi.disconnect(this);
        fantasi.kill();
    }
}

void Backend::discover() {
    auto *job = new QFutureWatcher<QStringList>(this);
    connect(job, &QFutureWatcher<QStringList>::finished, this, [this,job] {
        engines = job->result();
        job->deleteLater();
        if (!active && engines.size() > 1) device = 1;
        emit sourcesChanged();
    });
    job->setFuture(QtConcurrent::run(&Segmenter::processors));
    if (!sample.isNull()) {
        names = {tr("Demo portrait")};
        selected = 0;
        emit sourcesChanged();
        return;
    }
    devices = std::make_unique<QMediaDevices>();
    connect(devices.get(), &QMediaDevices::videoInputsChanged, this, &Backend::refresh);
    refresh();
}

void Backend::refresh() {
    const auto previous = inputs.value(selected).id();
    const auto available = QMediaDevices::videoInputs();
    names.clear();
    inputs.clear();
    selected = -1;
    for (const auto &camera : available) {
        QString label = camera.description();
        if (label == "Fondo" || label.startsWith(Loopback::Name) || camera.id() == "fondo.video") continue;
        if (previous == camera.id()) selected = inputs.size();
        if (label.contains(": ")) label = label.section(": ", 0, 0).trimmed();
        if (names.contains(label)) label += QStringLiteral(" (%1)").arg(QString::fromUtf8(camera.id()));
        inputs << camera;
        names << label;
    }
    if (selected < 0 && active) stop(tr("The camera was disconnected."));
    if (selected < 0 && !inputs.isEmpty()) {
        selected = 0;
        for (int i=0; i<inputs.size(); ++i) {
            if (inputs[i].position() == QCameraDevice::FrontFace ||
                names[i].contains("Integrated", Qt::CaseInsensitive)) {
                selected = i;
                break;
            }
        }
    }
    emit sourcesChanged();
}

bool Backend::hasCustom() const { return backgrounds.size() > Scenes::Count; }

QImage Backend::image(const QString &id) const {
    if (id.startsWith("tile/"))
        return backgrounds.value(id.section('/', 1, 1).toInt()).scaled(304,171,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    return live() ? composite : backgrounds.value(scene);
}

void Backend::rebuild(int index) {
    if (rendering) return;
    rendering = true;
    const auto seed = QRandomGenerator::global()->generate();
    auto *job = new QFutureWatcher<QList<QImage>>(this);
    connect(job, &QFutureWatcher<QList<QImage>>::finished, this, [this,index,job] {
        const auto images = job->result();
        job->deleteLater();
        rendering = false;
        if (index < 0) backgrounds = images;
        else backgrounds[index] = images.first();
        ++generation;
        ++serial;
        emit galleryChanged();
        emit frameChanged();
    });
    job->setFuture(QtConcurrent::run([index, seed] {
        QList<QImage> results;
        if (index < 0) {
            for (int i=0; i<Scenes::Count; ++i) results << Scenes::render(i, seed+i);
        } else results << Scenes::render(index, seed);
        return results;
    }));
}

void Backend::choose(int index) {
    if (index < 0 || index >= backgrounds.size()) return;
    scene = index;
    ++generation;
    ++serial;
    emit galleryChanged();
    emit frameChanged();
}

void Backend::regenerate() {
    if (scene < Scenes::Count) rebuild(scene);
}

void Backend::selectCamera(int index) {
    if (active || index < 0 || index >= names.size()) return;
    selected = index;
    dismiss();
    emit sourcesChanged();
}

void Backend::selectProcessor(int index) {
    if (index < 0 || index >= engines.size() || index == device) return;
    device = index;
    dismiss();
    if (active) resetSession();
    emit sourcesChanged();
}

void Backend::selectQuality(int index) {
    if (index < Segmenter::Eco || index > Segmenter::Studio || index == mode) return;
    mode = Segmenter::Quality(index);
    dismiss();
    if (active) resetSession();
    emit sourcesChanged();
}

void Backend::resetSession() {
    session = std::make_shared<Segmenter>(device, mode);
    clock.invalidate();
    rate = count = 0;
    watchdog.start(12000);
}

void Backend::toggle() {
    if (active) { stop(); return; }
    if (selected < 0 || backgrounds.isEmpty()) return;
    resetSession();
    active = true;
    message.clear();
    emit statusChanged();
    if (!sample.isNull()) {
        demoTimer.start(33);
        return;
    }
    const auto &input = inputs.at(selected);
    capture = std::make_unique<QMediaCaptureSession>();
    source = std::make_unique<QCamera>(input);
    sink = std::make_unique<QVideoSink>();
    connect(sink.get(), &QVideoSink::videoFrameChanged, this, &Backend::submit);
    connect(source.get(), &QCamera::errorOccurred, this, [this](QCamera::Error, const QString &text) {
        if (sender() == source.get() && active) stop(tr("Camera error. %1").arg(text));
    }, Qt::QueuedConnection);
    auto format = preferredFormat(input);
    if (!format.isNull()) source->setCameraFormat(format);
    capture->setCamera(source.get());
    capture->setVideoSink(sink.get());
    source->start();
}

void Backend::stop(const QString &reason) {
    active = false;
    session.reset();
    watchdog.stop();
    demoTimer.stop();
    output.reset();
    ready = false;
    if (source) source->stop();
    capture.reset();
    sink.reset();
    source.reset();
    composite = {};
    rate = count = 0;
    clock.invalidate();
    ++serial;
    emit frameChanged();
    report(reason);
}

void Backend::submit(const QVideoFrame &frame) {
    if (!active || (!frame.isValid() && sample.isNull())) return;
    // Never queue a backlog of camera frames while the model is busy.
    if (processing) return;
    processing = true;
    auto model = session;
    auto *job = new QFutureWatcher<Render>(this);
    connect(job, &QFutureWatcher<Render>::finished, this, [this,job,model] {
        processing = false;
        job->deleteLater();
        if (!active || model != session) return;
        const auto rendered = job->result();
        if (rendered.damaged) return;
        const QImage &result = rendered.frame;
        if (result.isNull()) {
            if (device != 0) {
                selectProcessor(0);
                report(tr("GPU unavailable. Switched to CPU."));
            } else if (mode == Segmenter::Studio) {
                selectQuality(Segmenter::Balanced);
                report(tr("Studio model unavailable. Switched to Balanced."));
            } else stop(tr("Could not process video. Check your camera and restart."));
            return;
        }
        show(result);
    });
    job->setFuture(QtConcurrent::run([model,frame,demo=sample,bg=backgrounds[scene],flip=mirrored] {
        try {
            const auto input = demo.isNull() ? decode(frame) : demo;
            if (input.isNull()) return Render{{}, true};
            return Render{model->compose(input, bg, flip)};
        } catch (const std::exception &e) {
            qWarning() << "Fondo:" << e.what();
            return Render{};
        }
    }));
}

void Backend::show(const QImage &frame) {
    watchdog.start(5000);
    composite = frame;
    if (output) output->push(frame);
    ++serial;
    emit frameChanged();
    if (!clock.isValid()) {
        clock.start();
        emit statusChanged();
    } else {
        ++count;
        if (clock.elapsed() < 1000) return;
        rate = qRound(count * 1000. / clock.restart());
        count = 0;
        emit statusChanged();
    }
}

void Backend::setMirror(bool enabled) {
    mirrored = enabled;
    emit statusChanged();
}

void Backend::publish(bool enabled) {
    output.reset();
    ready = false;
    if (enabled && live()) {
        message.clear();
        output = std::make_unique<VirtualCamera>();
        connect(output.get(), &VirtualCamera::available, this, [this] {
            if (output && sender() == output.get()) { ready = true; emit statusChanged(); }
        }, Qt::QueuedConnection);
        connect(output.get(), &VirtualCamera::failed, this, [this] {
            if (output && sender() == output.get()) {
                publish(false);
                report(tr("Virtual camera stopped. Check the device and try again."));
            }
        }, Qt::QueuedConnection);
        if (!output->start()) {
            output.reset();
            message = tr("Could not open the virtual camera. Check permissions and close other camera writers.");
        } else output->push(composite);
    }
    emit statusChanged();
}

void Backend::report(const QString &reason) { message = reason; emit statusChanged(); }
void Backend::dismiss() { report({}); }

void Backend::generate(const QString &prompt) {
    if (busy || backgrounds.isEmpty() || prompt.trimmed().isEmpty()) return;
    busy = true;
    dismiss();
    fantasi.start("fantasi", {"generate", prompt.trimmed(), "--width", "1344", "--height", "768", "--json"});
}
