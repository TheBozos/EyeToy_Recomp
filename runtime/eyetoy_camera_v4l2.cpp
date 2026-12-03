// The webcam on Linux (runtime/eyetoy_camera_mf.h's openWebcam / webcamFrame): Video4Linux2, read by a thread.
//
// Any V4L2 capture device: an ordinary webcam (YUYV, or MJPEG decoded through FFmpeg's libavcodec when the build has
// it), or the EyeToy itself, which the kernel's gspca_ov519 driver serves as JPEG pictures. The EyeToy comes first in
// the device order (webcam:0), so a player with one plugged in gets it without choosing. Its pictures come unmirrored
// (gspca leaves the sensor's mirror bit, which Sony's OV519.IRX sets, off; HFLIP is set off here to be sure), so they
// are mirrored as every webcam's are (EYETOY_CAMERA_MIRROR).
// Opened only by the shown window build, when the game starts the camera; never in a headless, hidden or scripted run.
#if defined(__linux__) && defined(EYETOY_WITH_WINDOW)
#include "eyetoy_camera_mf.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <mutex>
#include <poll.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <thread>
#include <unistd.h>
#include <vector>

#ifdef EYETOY_HAVE_AVCODEC
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
}
#endif

namespace eyetoy::cameramf
{
    namespace
    {
        int xioctl(int fd, unsigned long request, void *arg)
        {
            int r;
            do
                r = ioctl(fd, request, arg);
            while (r == -1 && errno == EINTR);
            return r;
        }

        struct Device
        {
            std::string path, driver, card;
            bool eyetoy = false;
        };

        // The capture devices, the EyeToy (gspca's "ov519" driver) first.
        std::vector<Device> devices()
        {
            std::vector<Device> list;
            for (int i = 0; i < 64; ++i)
            {
                const std::string path = "/dev/video" + std::to_string(i);
                const int fd = open(path.c_str(), O_RDWR | O_NONBLOCK);
                if (fd < 0)
                    continue;
                v4l2_capability cap{};
                if (xioctl(fd, VIDIOC_QUERYCAP, &cap) == 0)
                {
                    const uint32_t caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;
                    if ((caps & V4L2_CAP_VIDEO_CAPTURE) && (caps & V4L2_CAP_STREAMING))
                    {
                        Device d;
                        d.path = path;
                        d.driver = reinterpret_cast<const char *>(cap.driver);
                        d.card = reinterpret_cast<const char *>(cap.card);
                        d.eyetoy = d.driver == "ov519";
                        list.push_back(d);
                    }
                }
                ::close(fd);
            }
            std::stable_sort(list.begin(), list.end(), [](const Device &a, const Device &b) { return a.eyetoy > b.eyetoy; });
            return list;
        }

        struct Webcam
        {
            int fd = -1;
            uint32_t width = 0, height = 0, format = 0, stride = 0;
            bool eyetoy = false;
            std::vector<std::pair<void *, size_t>> buffers;
            std::thread reader;
            std::atomic<bool> stop{false};
            std::mutex lock;
            Frame latest;      // the newest picture (lock)
            Frame work;        // the picture being made (the reader's)
            uint64_t taken = 0; // the serial webcamFrame last gave
#ifdef EYETOY_HAVE_AVCODEC
            AVCodecContext *codec = nullptr;
            AVPacket *packet = nullptr;
            AVFrame *picture = nullptr;
#endif
        } g_cam;

        // Full-range (JPEG) samples to video range, as Media Foundation's webcams give them on Windows.
        uint8_t lumaRange(int v) { return static_cast<uint8_t>(16 + v * 219 / 255); }
        uint8_t chromaRange(int v) { return static_cast<uint8_t>(128 + (v - 128) * 224 / 255); }

        void sizeWork(uint32_t w, uint32_t h)
        {
            Frame &f = g_cam.work;
            f.width = w;
            f.height = h;
            f.y.resize(size_t(w) * h);
            f.cb.resize(size_t(w) * h);
            f.cr.resize(size_t(w) * h);
        }

        // YUYV (Y0 Cb Y1 Cr): Y per pixel, the pair's Cb and Cr for both.
        bool fromYuyv(const uint8_t *data, size_t bytes)
        {
            const uint32_t w = g_cam.width, h = g_cam.height, stride = g_cam.stride ? g_cam.stride : w * 2;
            if (bytes < size_t(stride) * h)
                return false;
            sizeWork(w, h);
            Frame &f = g_cam.work;
            for (uint32_t y = 0; y < h; ++y)
            {
                const uint8_t *s = data + size_t(y) * stride;
                uint8_t *py = f.y.data() + size_t(y) * w, *pb = f.cb.data() + size_t(y) * w, *pr = f.cr.data() + size_t(y) * w;
                for (uint32_t x = 0; x + 1 < w; x += 2, s += 4)
                {
                    py[x] = s[0];
                    py[x + 1] = s[2];
                    pb[x] = pb[x + 1] = s[1];
                    pr[x] = pr[x + 1] = s[3];
                }
            }
            return true;
        }

#ifdef EYETOY_HAVE_AVCODEC
        // A JPEG / MJPEG picture through libavcodec (gspca's JPEG has no Huffman tables: the decoder's defaults are the
        // standard ones it leaves out). Planar 4:2:0, 4:2:2 or 4:4:4, full range (yuvj) or not.
        bool fromJpeg(const uint8_t *data, size_t bytes)
        {
            Webcam &c = g_cam;
            if (!c.codec)
                return false;
            c.packet->data = const_cast<uint8_t *>(data);
            c.packet->size = static_cast<int>(bytes);
            if (avcodec_send_packet(c.codec, c.packet) < 0)
                return false;
            if (avcodec_receive_frame(c.codec, c.picture) < 0)
                return false;
            const AVFrame *p = c.picture;
            const AVPixelFormat fmt = static_cast<AVPixelFormat>(p->format);
            int sx = 0, sy = 0; // the chroma planes' shifts
            bool full = false;
            switch (fmt)
            {
            case AV_PIX_FMT_YUVJ420P: full = true; [[fallthrough]];
            case AV_PIX_FMT_YUV420P: sx = sy = 1; break;
            case AV_PIX_FMT_YUVJ422P: full = true; [[fallthrough]];
            case AV_PIX_FMT_YUV422P: sx = 1; break;
            case AV_PIX_FMT_YUVJ444P: full = true; [[fallthrough]];
            case AV_PIX_FMT_YUV444P: break;
            default:
                return false;
            }
            const uint32_t w = static_cast<uint32_t>(p->width), h = static_cast<uint32_t>(p->height);
            sizeWork(w, h);
            Frame &f = c.work;
            for (uint32_t y = 0; y < h; ++y)
            {
                const uint8_t *sy0 = p->data[0] + size_t(y) * p->linesize[0];
                const uint8_t *sb = p->data[1] + size_t(y >> sy) * p->linesize[1];
                const uint8_t *sr = p->data[2] + size_t(y >> sy) * p->linesize[2];
                uint8_t *py = f.y.data() + size_t(y) * w, *pb = f.cb.data() + size_t(y) * w, *pr = f.cr.data() + size_t(y) * w;
                for (uint32_t x = 0; x < w; ++x)
                {
                    py[x] = full ? lumaRange(sy0[x]) : sy0[x];
                    pb[x] = full ? chromaRange(sb[x >> sx]) : sb[x >> sx];
                    pr[x] = full ? chromaRange(sr[x >> sx]) : sr[x >> sx];
                }
            }
            return true;
        }
#endif

        void readLoop()
        {
            Webcam &c = g_cam;
            while (!c.stop)
            {
                pollfd p{c.fd, POLLIN, 0};
                const int r = poll(&p, 1, 200);
                if (r <= 0)
                    continue;
                v4l2_buffer b{};
                b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
                b.memory = V4L2_MEMORY_MMAP;
                if (xioctl(c.fd, VIDIOC_DQBUF, &b) < 0)
                {
                    if (errno == EAGAIN)
                        continue;
                    std::fprintf(stderr, "[eyetoy:camera] the webcam stopped (%s)\n", std::strerror(errno));
                    return;
                }
                const uint8_t *data = static_cast<const uint8_t *>(c.buffers[b.index].first);
                bool made = false;
                if (!(b.flags & V4L2_BUF_FLAG_ERROR) && b.bytesused > 0)
                {
                    if (c.format == V4L2_PIX_FMT_YUYV)
                        made = fromYuyv(data, b.bytesused);
#ifdef EYETOY_HAVE_AVCODEC
                    else
                        made = fromJpeg(data, b.bytesused);
#endif
                }
                xioctl(c.fd, VIDIOC_QBUF, &b);
                if (made)
                {
                    std::lock_guard<std::mutex> guard(c.lock);
                    c.work.serial = c.latest.serial + 1;
                    std::swap(c.latest, c.work);
                }
            }
        }

        // The device's formats: YUYV first, then (with libavcodec) MJPEG and JPEG.
        uint32_t chooseFormat(int fd)
        {
            bool yuyv = false, mjpeg = false, jpeg = false;
            v4l2_fmtdesc d{};
            d.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            for (d.index = 0; xioctl(fd, VIDIOC_ENUM_FMT, &d) == 0; ++d.index)
            {
                yuyv |= d.pixelformat == V4L2_PIX_FMT_YUYV;
                mjpeg |= d.pixelformat == V4L2_PIX_FMT_MJPEG;
                jpeg |= d.pixelformat == V4L2_PIX_FMT_JPEG;
            }
            if (yuyv)
                return V4L2_PIX_FMT_YUYV;
#ifdef EYETOY_HAVE_AVCODEC
            if (mjpeg)
                return V4L2_PIX_FMT_MJPEG;
            if (jpeg)
                return V4L2_PIX_FMT_JPEG;
#endif
            return 0;
        }
    } // namespace

    bool openWebcam(int index)
    {
        Webcam &c = g_cam;
        if (c.fd >= 0)
            return true;
        const std::vector<Device> list = devices();
        if (index < 0 || index >= static_cast<int>(list.size()))
        {
            std::fprintf(stderr, "[eyetoy:camera] no webcam %d (%zu found)\n", index, list.size());
            return false;
        }
        const Device &dev = list[static_cast<size_t>(index)];
        const int fd = open(dev.path.c_str(), O_RDWR | O_NONBLOCK);
        if (fd < 0)
        {
            std::fprintf(stderr, "[eyetoy:camera] %s: %s\n", dev.path.c_str(), std::strerror(errno));
            return false;
        }
        const uint32_t format = chooseFormat(fd);
        if (!format)
        {
            std::fprintf(stderr, "[eyetoy:camera] %s (%s): no YUYV%s\n", dev.path.c_str(), dev.card.c_str(),
#ifdef EYETOY_HAVE_AVCODEC
                         " or JPEG"
#else
                         " (this build has no JPEG decoder)"
#endif
            );
            ::close(fd);
            return false;
        }
        // The game's camera picture is 320 x 240 (or 640 x 480): the driver's nearest size to 640 x 480.
        v4l2_format f{};
        f.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        f.fmt.pix.width = 640;
        f.fmt.pix.height = 480;
        f.fmt.pix.pixelformat = format;
        f.fmt.pix.field = V4L2_FIELD_ANY;
        if (xioctl(fd, VIDIOC_S_FMT, &f) < 0 || f.fmt.pix.pixelformat != format)
        {
            std::fprintf(stderr, "[eyetoy:camera] %s: the format is refused (%s)\n", dev.path.c_str(), std::strerror(errno));
            ::close(fd);
            return false;
        }
        v4l2_requestbuffers req{};
        req.count = 4;
        req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        req.memory = V4L2_MEMORY_MMAP;
        if (xioctl(fd, VIDIOC_REQBUFS, &req) < 0 || req.count < 2)
        {
            std::fprintf(stderr, "[eyetoy:camera] %s: no buffers (%s)\n", dev.path.c_str(), std::strerror(errno));
            ::close(fd);
            return false;
        }
        c.buffers.clear();
        for (uint32_t i = 0; i < req.count; ++i)
        {
            v4l2_buffer b{};
            b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            b.memory = V4L2_MEMORY_MMAP;
            b.index = i;
            void *m = MAP_FAILED;
            if (xioctl(fd, VIDIOC_QUERYBUF, &b) == 0)
                m = mmap(nullptr, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, b.m.offset);
            if (m == MAP_FAILED || xioctl(fd, VIDIOC_QBUF, &b) < 0)
            {
                std::fprintf(stderr, "[eyetoy:camera] %s: buffer %u (%s)\n", dev.path.c_str(), i, std::strerror(errno));
                if (m != MAP_FAILED)
                    munmap(m, b.length);
                close();
                ::close(fd);
                return false;
            }
            c.buffers.emplace_back(m, b.length);
        }
#ifdef EYETOY_HAVE_AVCODEC
        if (format != V4L2_PIX_FMT_YUYV)
        {
            const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_MJPEG);
            c.codec = codec ? avcodec_alloc_context3(codec) : nullptr;
            if (!c.codec || avcodec_open2(c.codec, codec, nullptr) < 0)
            {
                std::fprintf(stderr, "[eyetoy:camera] no MJPEG decoder\n");
                close();
                ::close(fd);
                return false;
            }
            c.packet = av_packet_alloc();
            c.picture = av_frame_alloc();
        }
#endif
        v4l2_control hflip{V4L2_CID_HFLIP, 0}; // the picture as the camera sees it (not every device has the control)
        xioctl(fd, VIDIOC_S_CTRL, &hflip);
        v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        if (xioctl(fd, VIDIOC_STREAMON, &type) < 0)
        {
            std::fprintf(stderr, "[eyetoy:camera] %s: the stream does not start (%s)\n", dev.path.c_str(), std::strerror(errno));
            close();
            ::close(fd);
            return false;
        }
        c.fd = fd;
        c.width = f.fmt.pix.width;
        c.height = f.fmt.pix.height;
        c.stride = f.fmt.pix.bytesperline;
        c.format = format;
        c.eyetoy = dev.eyetoy;
        c.stop = false;
        c.reader = std::thread(readLoop);
        char fourcc[5] = {char(format), char(format >> 8), char(format >> 16), char(format >> 24), 0};
        std::printf("[eyetoy:camera] %s: %s (%s), %ux%u %s\n", dev.path.c_str(), dev.card.c_str(), dev.driver.c_str(),
                    c.width, c.height, fourcc);
        return true;
    }

    bool webcamFrame(Frame &out)
    {
        Webcam &c = g_cam;
        if (c.fd < 0)
            return false;
        std::lock_guard<std::mutex> guard(c.lock);
        if (c.latest.serial == 0 || c.latest.serial == c.taken)
            return out.serial != 0; // nothing new: keep the last
        c.taken = c.latest.serial;
        out.width = c.latest.width;
        out.height = c.latest.height;
        out.serial = c.latest.serial;
        out.y = c.latest.y;
        out.cb = c.latest.cb;
        out.cr = c.latest.cr;
        return true;
    }

    void close()
    {
        Webcam &c = g_cam;
        c.stop = true;
        if (c.reader.joinable())
            c.reader.join();
        if (c.fd >= 0)
        {
            v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            xioctl(c.fd, VIDIOC_STREAMOFF, &type);
        }
        for (auto &b : c.buffers)
            munmap(b.first, b.second);
        c.buffers.clear();
#ifdef EYETOY_HAVE_AVCODEC
        avcodec_free_context(&c.codec);
        av_packet_free(&c.packet);
        av_frame_free(&c.picture);
#endif
        if (c.fd >= 0)
            ::close(c.fd);
        c.fd = -1;
    }
} // namespace eyetoy::cameramf
#endif
