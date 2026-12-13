#include "cameracontrols.h"

#include <QRegularExpression>
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <linux/uvcvideo.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {
struct Setting {
    const char *name;
    unsigned id;
};

// UVC region-of-interest controls are absent from older build headers.
#ifdef V4L2_CID_UVC_REGION_OF_INTEREST_AUTO
constexpr unsigned Tracking = V4L2_CID_UVC_REGION_OF_INTEREST_AUTO;
constexpr unsigned TrackFace = V4L2_UVC_REGION_OF_INTEREST_AUTO_DETECT_AND_TRACK;
#else
constexpr unsigned Tracking = 0;
constexpr unsigned TrackFace = 0;
#endif

constexpr Setting settings[] = {
    {"tracking", Tracking},
    {"zoom", V4L2_CID_ZOOM_ABSOLUTE},
    {"pan", V4L2_CID_PAN_ABSOLUTE},
    {"tilt", V4L2_CID_TILT_ABSOLUTE},
    {"brightness", V4L2_CID_BRIGHTNESS},
    {"contrast", V4L2_CID_CONTRAST},
    {"saturation", V4L2_CID_SATURATION},
    {"sharpness", V4L2_CID_SHARPNESS},
};

bool query(const CameraControls::Request &request, unsigned id,
           v4l2_queryctrl &info, v4l2_control &current) {
    info.id = current.id = id;
    if (!id || request(VIDIOC_QUERYCTRL, &info) < 0 ||
        info.flags & (V4L2_CTRL_FLAG_DISABLED | V4L2_CTRL_FLAG_INACTIVE | V4L2_CTRL_FLAG_READ_ONLY |
                      V4L2_CTRL_FLAG_WRITE_ONLY | V4L2_CTRL_FLAG_GRABBED)) return false;
    if (id == Tracking) {
        if (info.type != V4L2_CTRL_TYPE_BITMASK || !(info.maximum & TrackFace)) return false;
    } else if (info.type != V4L2_CTRL_TYPE_INTEGER || info.minimum >= info.maximum || info.step <= 0) {
        return false;
    }
    return request(VIDIOC_G_CTRL, &current) == 0;
}
}

CameraControls::CameraControls(const QByteArray &id) {
    static const QRegularExpression node("^/dev/video[0-9]+$");
    if (!node.match(QString::fromLatin1(id)).hasMatch()) return;
    fd = open(id.constData(), O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return;
    request = [this](unsigned long op, void *arg) {
        int result;
        do result = ioctl(fd, op, arg); while (result < 0 && errno == EINTR);
        return result;
    };
    v4l2_capability cap{};
    if (request(VIDIOC_QUERYCAP, &cap) < 0 ||
        !(cap.device_caps & (V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_VIDEO_CAPTURE_MPLANE)))
        request = {};
}

CameraControls::~CameraControls() {
    if (fd >= 0) close(fd);
}

bool CameraControls::trackingEnabled() const {
    v4l2_queryctrl info{};
    v4l2_control current{};
    return request && query(request, Tracking, info, current) && (current.value & TrackFace);
}

QVariantMap CameraControls::read() const {
    return request ? read(request) : QVariantMap{};
}

bool CameraControls::write(const QString &name, int value) const {
    return request && write(request, name, value);
}

QVariantMap CameraControls::read(const Request &request) {
    QVariantMap values;
    for (const auto &setting : settings) {
        v4l2_queryctrl info{};
        v4l2_control current{};
        if (!query(request, setting.id, info, current)) continue;
        if (setting.id == Tracking)
            values.insert(setting.name, bool(current.value & TrackFace));
        else
            values.insert(setting.name, QVariantMap{{"minimum", info.minimum}, {"maximum", info.maximum},
                                                   {"step", info.step}, {"value", current.value},
                                                   {"initial", info.default_value}});
    }
    return values;
}

bool CameraControls::write(const Request &request, const QString &name, int value) {
    for (const auto &setting : settings) {
        if (name != QLatin1String(setting.name)) continue;
        v4l2_queryctrl info{};
        v4l2_control current{};
        if (!query(request, setting.id, info, current)) return false;
        int target;
        if (setting.id == Tracking) {
            // Preserve all other auto controls, including exposure and focus.
            target = value ? current.value | TrackFace : current.value & ~TrackFace;
        } else {
            const qint64 offset = qint64(std::clamp(value, info.minimum, info.maximum)) - info.minimum;
            target = int(info.minimum + offset / info.step * info.step);
        }
        if (target == current.value) return true;
        current.value = target;
        if (request(VIDIOC_S_CTRL, &current) < 0 || request(VIDIOC_G_CTRL, &current) < 0) return false;
        return setting.id == Tracking ? bool(current.value & TrackFace) == bool(value) : current.value == target;
    }
    return false;
}
