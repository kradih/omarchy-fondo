#pragma once

#include "cameracontrols.h"
#include "segmenter.h"
#include "virtualcamera.h"

#include <QCamera>
#include <QElapsedTimer>
#include <QHash>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QProcess>
#include <QQuickImageProvider>
#include <QTimer>
#include <QVideoSink>

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QStringList cameras READ cameras NOTIFY sourcesChanged)
    Q_PROPERTY(QStringList processors READ processors NOTIFY sourcesChanged)
    Q_PROPERTY(int camera READ camera NOTIFY sourcesChanged)
    Q_PROPERTY(int processor READ processor NOTIFY sourcesChanged)
    Q_PROPERTY(int quality READ quality NOTIFY sourcesChanged)
    Q_PROPERTY(QStringList resolutions READ resolutions NOTIFY sourcesChanged)
    Q_PROPERTY(int resolution READ resolution NOTIFY sourcesChanged)
    Q_PROPERTY(QVariantMap controls READ controls NOTIFY controlsChanged)
    Q_PROPERTY(QString controlsError READ controlsError NOTIFY controlsChanged)
    Q_PROPERTY(bool autoFrame READ autoFrame NOTIFY controlsChanged)
    Q_PROPERTY(bool previewMask READ previewMask NOTIFY statusChanged)
    Q_PROPERTY(int style READ style NOTIFY galleryChanged)
    Q_PROPERTY(int gallery READ gallery NOTIFY galleryChanged)
    Q_PROPERTY(int revision READ revision NOTIFY frameChanged)
    Q_PROPERTY(bool running READ running NOTIFY statusChanged)
    Q_PROPERTY(bool hasReaders READ hasReaders NOTIFY statusChanged)
    Q_PROPERTY(bool capturing READ capturing NOTIFY statusChanged)
    Q_PROPERTY(bool idle READ idle NOTIFY statusChanged)
    Q_PROPERTY(bool live READ live NOTIFY statusChanged)
    Q_PROPERTY(int fps READ fps NOTIFY statusChanged)
    Q_PROPERTY(bool mirror READ mirror NOTIFY statusChanged)
    Q_PROPERTY(bool loopback READ loopback NOTIFY statusChanged)
    Q_PROPERTY(bool published READ published NOTIFY statusChanged)
    Q_PROPERTY(bool generating READ generating NOTIFY statusChanged)
    Q_PROPERTY(QString notice READ notice NOTIFY statusChanged)
    Q_PROPERTY(bool hasCustom READ hasCustom NOTIFY galleryChanged)

public:
    explicit Backend(const QImage &sample = {}, QObject *parent = nullptr);
    ~Backend() override;
    virtual QStringList cameras() const { return names; }
    QStringList processors() const { return engines; }
    int camera() const { return selected; }
    int processor() const { return device; }
    int quality() const { return mode; }
    QStringList resolutions() const;
    int resolution() const { return formatIndex; }
    QVariantMap controls() const { return settings; }
    QString controlsError() const { return settingsError; }
    bool autoFrame() const { return framingOverrides.value(inputs.value(selected).id(), cameraTracking); }
    bool previewMask() const { return showMask; }
    int style() const { return scene; }
    int gallery() const { return generation; }
    int revision() const { return serial; }
    bool running() const { return bool(output); }
    bool hasReaders() const { return requested; }
    bool capturing() const { return active; }
    bool idle() const { return ready && !requested; }
    bool live() const { return active && !composite.isNull(); }
    int fps() const { return rate; }
    bool mirror() const { return mirrored; }
    bool loopback() const { return output && output->usesLoopback(); }
    bool published() const { return ready; }
    bool generating() const { return busy; }
    QString notice() const { return message; }
    bool hasCustom() const;
    QImage image(const QString &id) const;

    Q_INVOKABLE void prepare();
    void prepareCameras();
    Q_INVOKABLE void selectCamera(int index);
    Q_INVOKABLE void selectResolution(int index);
    Q_INVOKABLE void openControls();
    Q_INVOKABLE void closeControls();
    Q_INVOKABLE void setControl(const QString &name, int value);
    Q_INVOKABLE void setAutoFrame(bool enabled);
    Q_INVOKABLE void setPreviewMask(bool enabled);
    Q_INVOKABLE void selectProcessor(int index);
    Q_INVOKABLE void selectQuality(int index);
    Q_INVOKABLE void choose(int index);
    Q_INVOKABLE void regenerate();
    Q_INVOKABLE void toggle();
    Q_INVOKABLE void setMirror(bool enabled);
    Q_INVOKABLE void generate(const QString &prompt);
    Q_INVOKABLE void dismiss();

    // Called by the virtual output, or by the standalone hardware check.
    void setDemand(bool needed);

signals:
    void controlsChanged();
    void sourcesChanged();
    void statusChanged();
    void galleryChanged();
    void frameChanged();

protected:
    virtual std::unique_ptr<VirtualCamera> createOutput();

private:
    void resetSession();
    void refresh();
    void updateFormats();
    void startIfNeeded();
    void releaseCapture();
    void stop(const QString &reason = {});
    void submit(const QVideoFrame &frame);
    void show(const QImage &frame);
    void rebuild(int index);
    void report(const QString &reason);

    QList<QCameraDevice> inputs;
    QStringList names, engines{"CPU"};
    int selected = -1, device = 0;
    Segmenter::Quality mode = Segmenter::Balanced;
    QImage sample;
    QList<QImage> backgrounds;
    QImage composite, mask;
    QHash<QByteArray, bool> framingOverrides;
    bool cameraTracking = false, showMask = false;
    int formatIndex = -1;
    QList<QCameraFormat> formats;
    QHash<QByteArray, QSize> chosenSizes;
    std::unique_ptr<CameraControls> hardware;
    QVariantMap settings;
    QString settingsError;
    int scene = 0, generation = 0, serial = 0, count = 0, rate = 0;
    bool processing = false, active = false, mirrored = false, ready = false, busy = false, rendering = false;
    bool prepared = false, processorsReady = false, requested = false;
    QString message;
    QElapsedTimer clock;
    QTimer watchdog, demoTimer;
    std::shared_ptr<Segmenter> session;
    std::unique_ptr<QMediaDevices> devices;
    std::unique_ptr<QMediaCaptureSession> capture;
    std::unique_ptr<QCamera> source;
    std::unique_ptr<QVideoSink> sink;
    std::unique_ptr<VirtualCamera> output;
    QProcess fantasi;
};

class PreviewProvider : public QQuickImageProvider {
public:
    explicit PreviewProvider(Backend &backend) : QQuickImageProvider(Image), backend(backend) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &) override {
        auto image = backend.image(id);
        if (size) *size = image.size();
        return image;
    }
private:
    Backend &backend;
};
