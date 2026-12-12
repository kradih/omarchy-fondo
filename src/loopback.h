#pragma once

#include <QImage>

class Loopback {
public:
    enum class Status { Missing, Ready, Unavailable };
    static constexpr auto Name = "Fondo Virtual Camera";

    Loopback() = default;
    Loopback(const Loopback &) = delete;
    Loopback &operator=(const Loopback &) = delete;
    ~Loopback();
    Status start();
    bool send(const QImage &frame);
    bool active() const { return fd >= 0; }

private:
    int fd = -1;
    QByteArray yuyv;
};
