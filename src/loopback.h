#pragma once

#include <QImage>
#include <QSocketNotifier>
#include <memory>

class Loopback : public QObject {
    Q_OBJECT
public:
    enum class Status { Missing, Ready, Unavailable };
    static constexpr auto Name = "Fondo Virtual Camera";

    ~Loopback() override;
    Status start();
    bool send(const QImage &frame);
    bool active() const { return fd >= 0; }

signals:
    void demandChanged(bool needed);
    void failed();

private:
    void readEvents();
    void clearBuffers();

    struct Buffer {
        uchar *data;
        size_t length;
    };
    QList<Buffer> buffers;
    std::unique_ptr<QSocketNotifier> events;
    int fd = -1;
    bool streaming = false;
};
