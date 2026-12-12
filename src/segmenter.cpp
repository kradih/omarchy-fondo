#include "segmenter.h"

#include <QFile>
#include <libyuv.h>
#include <net.h>
#include <gpu.h>
#include <onnxruntime_cxx_api.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace {
constexpr int Side = 256;
constexpr int Area = Side * Side;
constexpr int64_t Shape[] = {1, Side, Side, 3};
const char *const Inputs[] = {"input_1:0"};
const char *const Outputs[] = {"activation_10"};
}

QImage cover(const QImage &image) {
    if (image.isNull()) return {};
    const QSize target(Width, Height);
    auto scaled = image.scaled(target, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    if (scaled.size() != target)
        scaled = scaled.copy((scaled.width() - Width) / 2, image.height() >= image.width() ? 0 : (scaled.height() - Height) / 2, Width, Height);
    return scaled.convertToFormat(QImage::Format_RGB32);
}

namespace {
const QList<int> &gpuIds() {
    static const QList<int> ids = [] {
        QList<int> result;
        for (int i=0; i<ncnn::get_gpu_count(); ++i)
            if (ncnn::get_gpu_info(i).type() != 3) result.append(i);
        std::stable_sort(result.begin(), result.end(), [](int a, int b) {
            return ncnn::get_gpu_info(a).rough_score() > ncnn::get_gpu_info(b).rough_score();
        });
        return result;
    }();
    return ids;
}
}

QStringList Segmenter::processors() {
    QStringList names{"CPU"};
    for (int index : gpuIds())
        names.append(QStringLiteral("GPU · %1").arg(QString::fromUtf8(ncnn::get_gpu_info(index).device_name())));
    return names;
}

struct CpuModel {
    Ort::Env env{ORT_LOGGING_LEVEL_ERROR, "fondo"};
    Ort::Session session{nullptr};
    Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    std::vector<float> input = std::vector<float>(Area * 3);
    CpuModel() {
        QFile file(":/selfie.onnx");
        if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Missing segmentation model");
        const auto data = file.readAll();
        Ort::SessionOptions options;
        options.SetIntraOpNumThreads(2);
        options.SetInterOpNumThreads(1);
        options.AddConfigEntry("session.intra_op.allow_spinning", "0");
        session = Ort::Session(env, data.constData(), data.size(), options);
    }

    void infer(const QImage &image, float *prob) {
        const auto small = image.scaled(Side, Side, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        auto *pixels = reinterpret_cast<const QRgb *>(small.constBits());
        for (int i = 0; i < Area; ++i) {
            input[3*i] = qRed(pixels[i]) / 255.f;
            input[3*i+1] = qGreen(pixels[i]) / 255.f;
            input[3*i+2] = qBlue(pixels[i]) / 255.f;
        }
        auto tensor = Ort::Value::CreateTensor<float>(memory, input.data(), input.size(), Shape, 4);
        const auto out = session.Run(Ort::RunOptions{nullptr}, Inputs, &tensor, 1, Outputs, 1);
        std::copy_n(out[0].GetTensorData<float>(), Area, prob);
    }
};

struct GpuModel {
    QByteArray weights;
    ncnn::Net net;

    explicit GpuModel(int processor) {
        if (processor <= 0 || processor > gpuIds().size()) throw std::runtime_error("Invalid Vulkan device");
        QFile param(":/gpu.param"), bin(":/gpu.bin");
        if (!param.open(QIODevice::ReadOnly) || !bin.open(QIODevice::ReadOnly))
            throw std::runtime_error("Missing Vulkan model");
        weights = bin.readAll();
        net.opt.use_vulkan_compute = true;
        net.opt.num_threads = 2;
        net.set_vulkan_device(gpuIds().at(processor-1));
        if (!net.vulkan_device() || net.load_param_mem(param.readAll().constData()) != 0 ||
            net.load_model(reinterpret_cast<const unsigned char *>(weights.constData())) != size_t(weights.size()) ||
            !net.opt.use_vulkan_compute)
            throw std::runtime_error("Unable to initialize the Vulkan network");
    }

    void infer(const QImage &image, float *prob) {
        auto rgb = ncnn::Mat::from_pixels_resize(image.constBits(), ncnn::Mat::PIXEL_BGRA2RGB,
                                                 Width, Height, Side, Side);
        for (int c=0; c<3; ++c) {
            float *channel = rgb.channel(c);
            for (int j=0; j<Area; ++j) channel[j] *= 1.f/255.f;
        }
        ncnn::Extractor ex = net.create_extractor();
        ncnn::Mat output;
        if (ex.input("in0", rgb) != 0 || ex.extract("out0", output) != 0 ||
            output.w != Side || output.h != Side || output.c != 1 || output.elemsize != sizeof(float))
            throw std::runtime_error("Invalid Vulkan mask");
        std::copy_n(static_cast<const float *>(output), Area, prob);
    }
};

struct Segmenter::Model {
    std::unique_ptr<CpuModel> cpu;
    std::unique_ptr<GpuModel> gpu;
    std::vector<float> prob = std::vector<float>(Area);
    std::vector<float> history = std::vector<float>(Area);
    std::vector<uchar> mask = std::vector<uchar>(Area);
    std::vector<uchar> full = std::vector<uchar>(Width * Height);
    bool first = true;


    explicit Model(int processor) {
        if (processor == 0) cpu = std::make_unique<CpuModel>();
        else gpu = std::make_unique<GpuModel>(processor);
    }

    void infer(const QImage &image) {
        if (cpu) cpu->infer(image, prob.data());
        else gpu->infer(image, prob.data());
        for (int i = 0; i < Area; ++i) {
            // Dampen small variations at the hairline, but follow fast movements.
            float p = prob[i];
            if (!first && std::abs(p - history[i]) < .24f)
                p = .58f * p + .42f * history[i];
            history[i] = p;
            float t = std::clamp((p - .43f) / .42f, 0.f, 1.f);
            mask[i] = static_cast<uchar>(255.f * (t * t * (3.f - 2.f * t)) + .5f);
        }
        first = false;
        libyuv::ScalePlane(mask.data(), Side, Side, Side, full.data(), Width, Width, Height, libyuv::kFilterBilinear);
    }
};

Segmenter::Segmenter(int processor) : processor(processor) {}
Segmenter::~Segmenter() = default;

QImage Segmenter::compose(const QImage &source, const QImage &background, bool mirror) {
    if (source.isNull() || background.size() != QSize(Width, Height) || background.format() != QImage::Format_RGB32)
        return {};
    if (!model) model = std::make_unique<Model>(processor);
    auto camera = cover(source);
    if (mirror) camera.flip(Qt::Horizontal);
    model->infer(camera);

    // In little-endian RGB32, libyuv sees B, G, R, A bytes. Premultiply the
    // foreground once before compositing it over the generated image.
    auto *fg = camera.bits();
    const int stride = camera.bytesPerLine();
    libyuv::ARGBCopyYToAlpha(model->full.data(), Width, fg, stride, Width, Height);
    libyuv::ARGBAttenuate(fg, stride, fg, stride, Width, Height);
    QImage result(Width, Height, QImage::Format_RGB32);
    libyuv::ARGBBlend(fg, stride, background.constBits(), background.bytesPerLine(),
                      result.bits(), result.bytesPerLine(), Width, Height);
    return result;
}
