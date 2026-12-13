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
    virtual bool start();
    bool usesLoopback() const { return loopback.active(); }
    virtual void push(const QImage &frame);

signals:
    void available();
    void demandChanged(bool needed);
    void failed();

private:
    Loopback loopback;
    struct Output;
    std::unique_ptr<Output> out;
};
