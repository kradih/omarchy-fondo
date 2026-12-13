#include "loopback.h"
#include "segmenter.h"

#include <QDir>
#include <QFile>
#include <libyuv.h>
#include <linux/videodev2.h>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace {
// V4L2_EVENT_PRI_CLIENT_USAGE is defined in v4l2loopback.c, not the
// installed V4L2 headers. Its payload starts with a native __u32 count.
constexpr quint32 ClientUsage = V4L2_EVENT_PRIVATE_START + 0x08E00000 + 1;
constexpr int FrameBytes = Width * Height * 2;

int control(int fd, unsigned long request, void *argument) {
    int result;
    do {
        result = ioctl(fd, request, argument);
    } while (result < 0 && errno == EINTR);
    return result;
}
}

Loopback::~Loopback() {
    events.reset();
    clearBuffers();
    for (const auto &buffer : buffers) munmap(buffer.data, buffer.length);
    if (fd >= 0) close(fd);
}

void Loopback::clearBuffers() {
    // A reconnecting reader can map the previous session's last buffers.
    // Erase them in place with neutral YUYV black, without queuing a frame.
    for (const auto &buffer : buffers)
        std::fill_n(reinterpret_cast<quint16 *>(buffer.data), FrameBytes / 2, quint16(0x8010));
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

        v4l2_event_subscription subscription{};
        subscription.type = ClientUsage;
        subscription.flags = V4L2_EVENT_SUB_FL_SEND_INITIAL;
        if (control(fd, VIDIOC_SUBSCRIBE_EVENT, &subscription) < 0)
            return Status::Unavailable;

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
        // With exclusive_caps the camera is invisible until STREAMON.
        // Use the streaming API so we can advertise it without a first write.
        v4l2_requestbuffers request{};
        request.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
        request.memory = V4L2_MEMORY_MMAP;
        request.count = 2;
        if (control(fd, VIDIOC_REQBUFS, &request) < 0 || !request.count) return Status::Unavailable;
        for (quint32 i = 0; i < request.count; ++i) {
            v4l2_buffer buffer{};
            buffer.type = request.type;
            buffer.memory = request.memory;
            buffer.index = i;
            if (control(fd, VIDIOC_QUERYBUF, &buffer) < 0 || buffer.length < FrameBytes)
                return Status::Unavailable;
            void *data = mmap(nullptr, buffer.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, buffer.m.offset);
            if (data == MAP_FAILED) return Status::Unavailable;
            buffers.append({static_cast<uchar *>(data), buffer.length});
        }
        clearBuffers();
        if (control(fd, VIDIOC_STREAMON, &request.type) < 0) return Status::Unavailable;
        events = std::make_unique<QSocketNotifier>(fd, QSocketNotifier::Exception);
        connect(events.get(), &QSocketNotifier::activated, this, &Loopback::readEvents);
        return Status::Ready;
    }
    return Status::Missing;
}

void Loopback::readEvents() {
    v4l2_event event{};
    bool needed = streaming;
    while (control(fd, VIDIOC_DQEVENT, &event) == 0) {
        if (event.type != ClientUsage) continue;
        quint32 readers;
        std::memcpy(&readers, event.u.data, sizeof(readers));
        needed = readers > 0;
    }
    // Non-blocking DQEVENT reports ENOENT when the queue is empty.
    if (errno != ENOENT && errno != EAGAIN) {
        events->setEnabled(false);
        emit failed();
        return;
    }
    if (needed == streaming) return;
    streaming = needed;
    if (!streaming) clearBuffers();
    emit demandChanged(streaming);
}

bool Loopback::send(const QImage &frame) {
    if (!streaming) return true;
    if (frame.size() != QSize(Width, Height) || frame.format() != QImage::Format_RGB32)
        return false;
    v4l2_buffer buffer{};
    buffer.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    buffer.memory = V4L2_MEMORY_MMAP;
    if (control(fd, VIDIOC_DQBUF, &buffer) < 0) return errno == EAGAIN;
    if (buffer.index >= quint32(buffers.size()) ||
        libyuv::ARGBToYUY2(frame.constBits(), frame.bytesPerLine(),
                          buffers[buffer.index].data, Width*2, Width, Height) != 0)
        return false;
    buffer.bytesused = FrameBytes;
    buffer.timestamp = {};
    return control(fd, VIDIOC_QBUF, &buffer) == 0;
}
