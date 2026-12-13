#include "segmenter.h"

#include <QCoreApplication>
#include <QFile>
#include <libyuv.h>
#include <net.h>
#include <command.h>
#include <gpu.h>
#include <onnxruntime_cxx_api.h>
#include <algorithm>
#include <array>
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

// RVM's four recurrent outputs become the next frame's inputs. Each session
// starts with zero state, including after switching quality or processor.
struct StudioModel {
    ncnn::Net net;
    ncnn::Mat state[4];
    // These pools must outlive all four GPU-resident recurrent tensors.
    std::unique_ptr<ncnn::VkBlobAllocator> blobs;
    std::unique_ptr<ncnn::VkStagingAllocator> staging;
    ncnn::VkMat gpuState[4];

    explicit StudioModel(int processor) {
        if (processor) {
            if (processor < 0 || processor > gpuIds().size()) throw std::runtime_error("Invalid Vulkan device");
            net.opt.use_vulkan_compute = true;
            net.set_vulkan_device(gpuIds().at(processor - 1));
            if (!net.vulkan_device()) throw std::runtime_error("Vulkan unavailable");
        }
        net.opt.num_threads = processor ? 2 : 6;
        const QString app = QCoreApplication::applicationDirPath();
        QString base = app + "/models/studio.ncnn";
        if (!QFile::exists(base + ".param")) base = app + "/../share/fondo/studio.ncnn";
        if (net.load_param(QFile::encodeName(base + ".param").constData()) ||
            net.load_model(QFile::encodeName(base + ".bin").constData()) ||
            (processor && !net.opt.use_vulkan_compute))
            throw std::runtime_error("Cannot load Studio model");

        if (processor) {
            blobs = std::make_unique<ncnn::VkBlobAllocator>(net.vulkan_device());
            staging = std::make_unique<ncnn::VkStagingAllocator>(net.vulkan_device());
        }
        constexpr int channels[] = {16, 20, 40, 64};
        for (int i = 0; i < 4; ++i) {
            state[i].create(256 >> i, 144 >> i, channels[i]);
            state[i].fill(0.f);
        }
    }

    void infer(QImage &camera, uchar *mask) {
        auto rgb = ncnn::Mat::from_pixels(camera.constBits(), ncnn::Mat::PIXEL_BGRA2RGB, Width, Height);
        constexpr float scale[] = {1.f/255, 1.f/255, 1.f/255};
        rgb.substract_mean_normalize(nullptr, scale);
        auto ex = net.create_extractor();
        constexpr const char *inputs[] = {"in1", "in2", "in3", "in4"};
        constexpr const char *outputs[] = {"out2", "out3", "out4", "out5"};
        if (ex.input("in0", rgb)) throw std::runtime_error("Invalid Studio input");
        for (int i = 0; i < 4; ++i) {
            int status = gpuState[i].empty() ? ex.input(inputs[i], state[i]) : ex.input(inputs[i], gpuState[i]);
            if (status) throw std::runtime_error("Invalid Studio state");
        }

        ncnn::Mat alpha, foreground;
        if (blobs) {
            // Submit once and download only the two images for compositing.
            auto opt = net.opt;
            opt.blob_vkallocator = opt.workspace_vkallocator = blobs.get();
            opt.staging_vkallocator = staging.get();
            ex.set_blob_vkallocator(blobs.get());
            ex.set_workspace_vkallocator(blobs.get());
            ex.set_staging_vkallocator(staging.get());
            ncnn::VkCompute cmd(net.vulkan_device());
            ncnn::VkMat opacity, colour;
            if (ex.extract("out1", opacity, cmd) || ex.extract("out0", colour, cmd))
                throw std::runtime_error("Invalid Studio Vulkan output");
            cmd.record_download(opacity, alpha, opt);
            cmd.record_download(colour, foreground, opt);
            for (int i = 0; i < 4; ++i)
                if (ex.extract(outputs[i], gpuState[i], cmd) || gpuState[i].empty())
                    throw std::runtime_error("Invalid Studio Vulkan state");
            if (cmd.submit_and_wait()) throw std::runtime_error("Studio Vulkan submission failed");
        } else {
            if (ex.extract("out1", alpha) || ex.extract("out0", foreground))
                throw std::runtime_error("Invalid Studio CPU output");
            for (int i = 0; i < 4; ++i)
                if (ex.extract(outputs[i], state[i]) || state[i].empty())
                    throw std::runtime_error("Invalid Studio CPU state");
        }
        auto valid = [](const ncnn::Mat &result, int channels) {
            return result.w == Width && result.h == Height && result.c == channels &&
                   result.elemsize == sizeof(float) && result.elempack == 1;
        };
        if (!valid(alpha, 1) || !valid(foreground, 3)) throw std::runtime_error("Invalid Studio output shape");

        // RVM estimates both opacity and foreground colour at the hairline.
        constexpr float bytes[] = {255, 255, 255};
        alpha.substract_mean_normalize(nullptr, bytes);
        foreground.substract_mean_normalize(nullptr, bytes);
        alpha.to_pixels(mask, ncnn::Mat::PIXEL_GRAY);
        foreground.to_pixels(camera.bits(), ncnn::Mat::PIXEL_RGB2BGRA);
    }
};

namespace {
// Joint bilateral upsampling. Interpolate the four neighbouring mask values,
// favouring samples with luminance close to the full-resolution camera pixel.
void guidedUpscale(const uchar *mask, const uchar *small, const uchar *guide, uchar *output) {
    static const auto range = [] {
        std::array<float, 256> weights;
        for (int i = 0; i < 256; ++i) weights[i] = 1.f / (1.f + i*i / 576.f);
        return weights;
    }();
    for (int y = 0; y < Height; ++y) {
        const float sy = std::clamp((y + .5f) * Side / Height - .5f, 0.f, Side - 1.f);
        const int row = int(sy) * Side;
        const int next = std::min(row + Side, Area - Side);
        const float fy = sy - int(sy);
        for (int x = 0; x < Width; ++x) {
            const float sx = std::clamp((x + .5f) * Side / Width - .5f, 0.f, Side - 1.f);
            const int left = int(sx), right = std::min(left + 1, Side - 1);
            const int a = row + left, b = row + right, c = next + left, d = next + right;
            const int index = y * Width + x;
            if (mask[a] == mask[b] && mask[a] == mask[c] && mask[a] == mask[d]) {
                output[index] = mask[a];
                continue;
            }
            const float fx = sx - left;
            auto similarity = [&](int i) { return range[std::abs(guide[index] - small[i])]; };
            const float wa = (1-fx)*(1-fy)*similarity(a), wb = fx*(1-fy)*similarity(b);
            const float wc = (1-fx)*fy*similarity(c), wd = fx*fy*similarity(d);
            output[index] = uchar(.5f + (wa*mask[a]+wb*mask[b]+wc*mask[c]+wd*mask[d]) / (wa+wb+wc+wd));
        }
    }
}
}

struct Segmenter::Model {
    std::unique_ptr<CpuModel> cpu;
    std::unique_ptr<GpuModel> gpu;
    std::unique_ptr<StudioModel> studio;
    std::vector<float> prob, history;
    std::vector<uchar> mask, luma, small, previous;
    QImage full{Width, Height, QImage::Format_Grayscale8};
    bool first = true;
    QRectF framing{0, 0, Width, Height};
    int missed = 0;

    // Locate the upper silhouette. A single hand or a few stray pixels at an
    // edge shouldn't steer the camera, so use percentiles instead of extrema.
    QRectF subjectFrame() const {
        constexpr int step = 8;
        std::array<int, Height / step> rows{};
        std::array<int, Width / step> columns{};
        int count = 0;
        for (int y = 0; y < Height; y += step) {
            const auto *line = full.constScanLine(y);
            for (int x = 0; x < Width; x += step)
                if (line[x] >= 160) ++rows[y / step];
            count += rows[y / step];
        }
        if (count < 150) return {};

        auto quantile = [](const auto &bins, int rank) {
            for (int i = 0; i < int(bins.size()); ++i)
                if ((rank -= bins[i]) < 0) return i * step;
            return int(bins.size()-1) * step;
        };
        const int top = quantile(rows, count / 100);
        const int bottom = quantile(rows, count * 99 / 100);
        const int shoulder = top + (bottom - top) * 2 / 5;
        int upper = 0;
        for (int y = top; y <= shoulder; y += step) {
            const auto *line = full.constScanLine(y);
            for (int x = 0; x < Width; x += step)
                if (line[x] >= 160) ++columns[x / step];
            upper += rows[y / step];
        }
        if (!upper) return {};
        const int left = quantile(columns, upper / 20);
        const int right = quantile(columns, upper * 19 / 20);
        const int centre = quantile(columns, upper / 2);

        // A seated person's torso often reaches the bottom. Reserve room to
        // pan even then, and expand the view for a wide group of people.
        const double scale = std::clamp((right - left + 192.) / Width, .74, 1.);
        const double w = Width * scale, h = Height * scale;
        const double x = std::clamp(centre - w / 2, 0., Width - w);
        const double y = std::clamp(std::min((top + bottom - h) / 2, top - h * .14), 0., Height - h);
        return QRectF(x, y, w, h);
    }

    QRect crop(bool enabled) {
        const QRect bounds = full.rect();
        if (!enabled) {
            framing = bounds;
            missed = 0;
            return bounds;
        }
        QRectF target = subjectFrame();
        if (target.isEmpty()) {
            // Hold a brief detection dropout, then ease back to the full view.
            if (missed < 5) {
                ++missed;
                return framing.toRect().intersected(bounds);
            }
            target = bounds;
        } else {
            missed = 0;
        }
        // Pan promptly on a large move, without chasing small mask changes.
        const auto delta = target.center() - framing.center();
        const double speed = std::clamp(delta.manhattanLength() / 300., .14, .36);
        if (delta.manhattanLength() > 5 || std::abs(target.width() - framing.width()) > 4)
            framing = QRectF(framing.topLeft() * (1-speed) + target.topLeft() * speed,
                             framing.size() * (1-speed) + target.size() * speed);
        return framing.toRect().intersected(bounds);
    }

    Model(int processor, Quality quality) {
        if (quality == Studio) {
            studio = std::make_unique<StudioModel>(processor);
            return;
        }
        if (processor == 0) cpu = std::make_unique<CpuModel>();
        else gpu = std::make_unique<GpuModel>(processor);
        prob.resize(Area);
        history.resize(Area);
        mask.resize(Area);
        if (quality == Balanced) {
            luma.resize(Width * Height);
            small.resize(Area);
            previous.resize(Area);
        }
    }

    void infer(QImage &image) {
        if (studio) return studio->infer(image, full.bits());
        if (cpu) cpu->infer(image, prob.data());
        else gpu->infer(image, prob.data());
        const bool guided = !luma.empty();
        if (guided) {
            libyuv::ARGBToJ400(image.constBits(), image.bytesPerLine(), luma.data(), Width, Width, Height);
            libyuv::ScalePlane(luma.data(), Width, Width, Height, small.data(), Side, Side, Side, libyuv::kFilterBox);
        }
        for (int i = 0; i < Area; ++i) {
            float p = prob[i];
            if (!first) {
                const float delta = std::abs(p - history[i]);
                // Eco retains the original filter. Balanced fades the history
                // continuously as the scene or the model prediction changes.
                float weight = delta < .24f ? .42f : 0.f;
                if (guided) {
                    const float motion = std::abs(small[i] - previous[i]) / 28.f;
                    weight = .56f / (1.f + 36.f*delta*delta + motion*motion);
                }
                p += weight * (history[i] - p);
            }
            history[i] = p;
            float t = std::clamp((p - .43f) / .42f, 0.f, 1.f);
            mask[i] = static_cast<uchar>(255.f * (t * t * (3.f - 2.f * t)) + .5f);
        }
        first = false;
        if (guided) {
            guidedUpscale(mask.data(), small.data(), luma.data(), full.bits());
            previous.swap(small);
        } else {
            libyuv::ScalePlane(mask.data(), Side, Side, Side, full.bits(), Width, Width, Height, libyuv::kFilterBilinear);
        }
    }
};

Segmenter::Segmenter(int processor, Quality quality) : processor(processor), quality(quality) {}
Segmenter::~Segmenter() = default;

QImage Segmenter::compose(const QImage &source, const QImage &background, bool mirror,
                          bool autoFrame, QImage *previewMask) {
    if (source.isNull() || background.size() != QSize(Width, Height) || background.format() != QImage::Format_RGB32)
        return {};
    if (!model) model = std::make_unique<Model>(processor, quality);
    auto camera = cover(source);
    model->infer(camera);
    const QRect crop = model->crop(autoFrame);
    QImage alpha = model->full;
    if (crop != camera.rect()) {
        camera = camera.copy(crop).scaled(Width, Height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        alpha = alpha.copy(crop).scaled(Width, Height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    // Keep temporal state in camera coordinates even when mirror changes.
    if (mirror) {
        camera.flip(Qt::Horizontal);
        alpha.flip(Qt::Horizontal);
    }

    if (previewMask) *previewMask = alpha;

    // In little-endian RGB32, libyuv sees B, G, R, A bytes. Premultiply the
    // foreground once before compositing it over the generated image.
    auto *fg = camera.bits();
    const int stride = camera.bytesPerLine();
    libyuv::ARGBCopyYToAlpha(alpha.constBits(), Width, fg, stride, Width, Height);
    libyuv::ARGBAttenuate(fg, stride, fg, stride, Width, Height);
    QImage result(Width, Height, QImage::Format_RGB32);
    libyuv::ARGBBlend(fg, stride, background.constBits(), background.bytesPerLine(),
                      result.bits(), result.bytesPerLine(), Width, Height);
    return result;
}
