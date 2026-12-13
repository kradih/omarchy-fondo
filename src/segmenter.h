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
    enum Quality { Eco, Balanced, Studio };
    static QStringList processors();
    explicit Segmenter(int processor = 0, Quality quality = Balanced);
    ~Segmenter();
    QImage compose(const QImage &source, const QImage &background, bool mirror = false,
                   bool autoFrame = false, QImage *previewMask = nullptr);

private:
    int processor;
    Quality quality;
    struct Model;
    std::unique_ptr<Model> model;
};
