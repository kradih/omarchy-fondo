#pragma once

#include <QVariantMap>
#include <functional>

// Query the selected device without starting a stream. Only the controls
// panel keeps a descriptor open between requests.
class CameraControls {
public:
    using Request = std::function<int(unsigned long, void *)>;

    explicit CameraControls(const QByteArray &id);
    ~CameraControls();
    CameraControls(const CameraControls &) = delete;
    CameraControls &operator=(const CameraControls &) = delete;

    bool trackingEnabled() const;
    QVariantMap read() const;
    bool write(const QString &name, int value) const;

    // Separate the V4L2 protocol from the descriptor for offscreen tests.
    static QVariantMap read(const Request &request);
    static bool write(const Request &request, const QString &name, int value);

private:
    int fd = -1;
    Request request;
};
