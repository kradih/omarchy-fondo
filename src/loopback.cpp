#include "loopback.h"
#include "segmenter.h"

#include <QDir>
#include <QFile>
#include <libyuv.h>
#include <linux/videodev2.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {
int control(int fd, unsigned long request, void *argument) {
    int result;
    do {
        result = ioctl(fd, request, argument);
    } while (result < 0 && errno == EINTR);
    return result;
}
}

Loopback::~Loopback() {
    if (fd >= 0) close(fd);
}

Loopback::Status Loopback::start() {
    // Match the dedicated virtual device by label and driver. Device numbers
    // change between machines and can also belong to a real camera.
    QDir sys("/sys/class/video4linux");
    for (const auto &entry : sys.entryList({"video*"}, QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile name(sys.filePath(entry + "/name"));
        if (!name.open(QIODevice::ReadOnly) || name.readLine().trimmed() != Name) continue;
        const QByteArray path = QFile::encodeName("/dev/" + entry);
        fd = open(path.constData(), O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
        if (fd < 0) return Status::Unavailable;

        v4l2_capability cap{};
        if (control(fd, VIDIOC_QUERYCAP, &cap) < 0 ||
            std::strcmp(reinterpret_cast<const char *>(cap.driver), "v4l2 loopback") != 0 ||
            std::strcmp(reinterpret_cast<const char *>(cap.card), Name) != 0 ||
            !(cap.device_caps & V4L2_CAP_VIDEO_OUTPUT))
            return Status::Unavailable;

        // Exclusive caps expose this as a capture device to WebRTC clients
        // once we negotiate an output format and keep the writer open.
        v4l2_format format{};
        format.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
        auto &pix = format.fmt.pix;
        pix.width = Width;
        pix.height = Height;
        pix.pixelformat = V4L2_PIX_FMT_YUYV;
        pix.field = V4L2_FIELD_NONE;
        pix.bytesperline = Width * 2;
        pix.sizeimage = Width * Height * 2;
        pix.colorspace = V4L2_COLORSPACE_SRGB;
        if (control(fd, VIDIOC_S_FMT, &format) < 0 ||
            pix.width != Width || pix.height != Height || pix.pixelformat != V4L2_PIX_FMT_YUYV ||
            pix.bytesperline != Width * 2 || pix.sizeimage != Width * Height * 2)
            return Status::Unavailable;

        v4l2_streamparm rate{};
        rate.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
        rate.parm.output.timeperframe = {1, 30};
        control(fd, VIDIOC_S_PARM, &rate);
        yuyv.resize(Width * Height * 2);
        return Status::Ready;
    }
    return Status::Missing;
}

bool Loopback::send(const QImage &frame) {
    if (!active() || frame.size() != QSize(Width, Height) || frame.format() != QImage::Format_RGB32)
        return false;
    if (libyuv::ARGBToYUY2(frame.constBits(), frame.bytesPerLine(),
                           reinterpret_cast<uchar *>(yuyv.data()), Width*2, Width, Height) != 0)
        return false;
    ssize_t written;
    do {
        written = write(fd, yuyv.constData(), yuyv.size());
    } while (written < 0 && errno == EINTR);
    // Each write is one full video frame. Skip it if the driver is still busy.
    return written == yuyv.size() || (written < 0 && errno == EAGAIN);
}
