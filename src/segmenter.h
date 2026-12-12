#pragma once

#include <QImage>
#include <QStringList>
#include <memory>

inline constexpr int Width = 1280;
inline constexpr int Height = 720;
QImage cover(const QImage &image);

// Each live camera session owns one model and its own temporal history.
// Only one frame may be processed by that session at a time.
class Segmenter {
public:
    static QStringList processors();
    explicit Segmenter(int processor = 0);
    ~Segmenter();
    QImage compose(const QImage &source, const QImage &background, bool mirror = false);

private:
    int processor;
    struct Model;
    std::unique_ptr<Model> model;
};
