#pragma once
#include <QObject>
#include <QImage>
#include <memory>

class VirtualCamera : public QObject {
    Q_OBJECT
public:
    explicit VirtualCamera(QObject *parent = nullptr);
    ~VirtualCamera() override;
    bool start();
    void push(const QImage &frame);

signals:
    void available();
    void failed();

private:
    struct Output;
    std::unique_ptr<Output> out;
};
