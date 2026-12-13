#include "virtualcamera.h"
#include "segmenter.h"

#include <pipewire/pipewire.h>
#include <spa/param/video/format-utils.h>
#include <libyuv.h>

struct VirtualCamera::Output {
    VirtualCamera *owner;
    pw_thread_loop *loop = nullptr;
    pw_stream *stream = nullptr;
    pw_stream_events events{};
    bool started = false;
    bool ready = false;
    QImage latest;
    uint64_t sequence = 0;

    explicit Output(VirtualCamera *owner) : owner(owner) {}

    ~Output() {
        if (started) pw_thread_loop_stop(loop);
        if (stream) pw_stream_destroy(stream);
        if (loop) pw_thread_loop_destroy(loop);
    }

    static void state(void *ptr, pw_stream_state previous, pw_stream_state current, const char *) {
        auto &self = *static_cast<Output *>(ptr);
        if (current == PW_STREAM_STATE_PAUSED && !self.ready) {
            self.ready = true;
            emit self.owner->available();
        }
        if (current == PW_STREAM_STATE_STREAMING) {
            emit self.owner->demandChanged(true);
        } else if (previous == PW_STREAM_STATE_STREAMING) {
            self.latest = {};
            emit self.owner->demandChanged(false);
        }
        if (current == PW_STREAM_STATE_ERROR || (current == PW_STREAM_STATE_UNCONNECTED && self.ready))
            emit self.owner->failed();
    }

    static void format(void *ptr, uint32_t id, const spa_pod *param) {
        if (!param || id != SPA_PARAM_Format) return;
        auto &self = *static_cast<Output *>(ptr);
        uint8_t bytes[1024];
        spa_pod_builder b = SPA_POD_BUILDER_INIT(bytes, sizeof(bytes));
        const spa_pod *params[] = {
            static_cast<spa_pod *>(spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers,
                SPA_PARAM_BUFFERS_buffers, SPA_POD_CHOICE_RANGE_Int(4, 2, 16),
                SPA_PARAM_BUFFERS_blocks, SPA_POD_Int(1),
                SPA_PARAM_BUFFERS_size, SPA_POD_Int(Width*Height*3/2),
                SPA_PARAM_BUFFERS_stride, SPA_POD_Int(Width))),
            static_cast<spa_pod *>(spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta,
                SPA_PARAM_META_type, SPA_POD_Id(SPA_META_Header),
                SPA_PARAM_META_size, SPA_POD_Int(sizeof(spa_meta_header))))
        };
        pw_stream_update_params(self.stream, params, 2);
    }

    static void process(void *ptr) {
        auto &self = *static_cast<Output *>(ptr);
        pw_buffer *b = pw_stream_dequeue_buffer(self.stream);
        if (!b) return;
        auto *buf = b->buffer;
        auto &data = buf->datas[0];
        auto *dst = static_cast<uint8_t *>(data.data);
        constexpr int plane = Width*Height;
        data.chunk->offset = 0;
        data.chunk->stride = Width;
        data.chunk->size = 0;
        if (dst && data.maxsize >= plane*3/2 && !self.latest.isNull()) {
            libyuv::ARGBToI420(self.latest.constBits(), self.latest.bytesPerLine(), dst, Width,
                               dst+plane, Width/2, dst+plane+plane/4, Width/2, Width, Height);
            data.chunk->size = plane*3/2;
            auto *header = static_cast<spa_meta_header *>(spa_buffer_find_meta_data(buf, SPA_META_Header,
                                                                                   sizeof(spa_meta_header)));
            if (header) {
                header->pts = pw_stream_get_nsec(self.stream);
                header->dts_offset = 0;
                header->seq = self.sequence++;
                header->flags = 0;
            }
        }
        pw_stream_queue_buffer(self.stream, b);
    }

    bool start() {
        static const auto init = [] { pw_init(nullptr, nullptr); return true; }();
        Q_UNUSED(init);
        loop = pw_thread_loop_new("fondo-video", nullptr);
        if (!loop) return false;
        events.version = PW_VERSION_STREAM_EVENTS;
        events.state_changed = state;
        events.param_changed = format;
        events.process = process;
        auto *props = pw_properties_new(PW_KEY_MEDIA_CLASS, "Video/Source",
            PW_KEY_MEDIA_ROLE, "Camera", PW_KEY_MEDIA_TYPE, "Video",
            PW_KEY_NODE_NAME, "fondo.video", PW_KEY_NODE_DESCRIPTION, "Fondo",
            PW_KEY_NODE_VIRTUAL, "true", nullptr);
        stream = pw_stream_new_simple(pw_thread_loop_get_loop(loop), "Fondo", props, &events, this);
        if (!stream) return false;
        uint8_t bytes[1024];
        spa_pod_builder b = SPA_POD_BUILDER_INIT(bytes, sizeof(bytes));
        spa_video_info_raw video{};
        video.format = SPA_VIDEO_FORMAT_I420;
        video.size = {Width, Height};
        video.framerate = {30, 1};
        const spa_pod *param = spa_format_video_raw_build(&b, SPA_PARAM_EnumFormat, &video);
        auto flags = static_cast<pw_stream_flags>(PW_STREAM_FLAG_DRIVER | PW_STREAM_FLAG_MAP_BUFFERS);
        if (pw_stream_connect(stream, PW_DIRECTION_OUTPUT, PW_ID_ANY, flags, &param, 1) < 0)
            return false;
        started = pw_thread_loop_start(loop) >= 0;
        return started;
    }
};

VirtualCamera::VirtualCamera(QObject *parent) : QObject(parent), out(std::make_unique<Output>(this)) {
    connect(&loopback, &Loopback::demandChanged, this, &VirtualCamera::demandChanged);
    connect(&loopback, &Loopback::failed, this, &VirtualCamera::failed);
}
VirtualCamera::~VirtualCamera() = default;
bool VirtualCamera::start() {
    switch (loopback.start()) {
    case Loopback::Status::Ready:
        emit available();
        return true;
    case Loopback::Status::Unavailable:
        return false;
    case Loopback::Status::Missing:
        return out->start();
    }
    return false;
}

void VirtualCamera::push(const QImage &frame) {
    if (loopback.active()) {
        if (!loopback.send(frame)) emit failed();
        return;
    }
    if (!out->started || frame.size() != QSize(Width, Height) || frame.format() != QImage::Format_RGB32)
        return;
    // The callbacks run on the PipeWire loop. Share only the last composite.
    pw_thread_loop_lock(out->loop);
    if (pw_stream_get_state(out->stream, nullptr) == PW_STREAM_STATE_STREAMING) {
        out->latest = frame;
        pw_stream_trigger_process(out->stream);
    }
    pw_thread_loop_unlock(out->loop);
}
