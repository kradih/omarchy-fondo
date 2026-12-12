#pragma once
#include "loopback.h"
#include <QObject>
#include <QImage>
#include <memory>

class VirtualCamera : public QObject {
    Q_OBJECT
public:
    explicit VirtualCamera(QObject *parent = nullptr);
    ~VirtualCamera() override;
    bool start();
    bool usesLoopback() const { return loopback.active(); }
    void push(const QImage &frame);

signals:
    void available();
    void failed();

private:
    Loopback loopback;
    struct Output;
    std::unique_ptr<Output> out;
};
