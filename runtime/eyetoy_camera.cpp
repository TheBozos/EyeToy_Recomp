// The EyeToy camera, answered natively at the game's video library (Sony's sceVideo / sceCamera, linked into the game):
// no USB, no OV519.IRX, no IPU is modelled (docs/RECOMP_NOTES.md, "The camera").
//
// sceVideo::init(source, format, size, framerate, pool) 0x158bc0 makes a stream for its source (1 ov511, 3 svideo,
// 4 a file, 5 ov519: the EyeToy) and calls its virtual init. The EyeToy's stream, ov519VideoStream, is answered here
// at its own functions, on a camera source of the port's:
//   +0x04 the sceVideo   +0x0c the frame number   +0x10 / +0x14 width, height (size 0: 320x240, 1: 160x112,
//   2: 640x480)   +0x18 / +0x1c / +0x20 the attached images (sceVideoStream::attach: Y, Cr, Cb as the format has them)
//   +0x24 the state: 0 no camera, 1 not initialised, 2 initialised, 3 started (sceVideoStream::start / stop: 3 / 2)
// On the console its acquire takes the newest frame from sceCamera's buffers (OV519.IRX sends them) and decodes the
// camera's "ipum" bitstream on the IPU into those images; here the source writes the images directly.
//
// Camera sources (EYETOY_CAMERA): "none" (no camera: the game's own "camera unplugged" path, with sceCamera::init
// answered -1 as a driver with nothing attached fails), "synthetic" (the default: a generated picture, no device is
// opened). A recorded clip and the PC's webcam come later; a headless run never opens a real camera.
#include "eyetoy_port.h"
#include "bozo/ee/dispatcher.h"
#include "bozo/runtime.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace eyetoy
{
    namespace
    {
        uint8_t *g_ram = nullptr;

        bool trace() { static const bool on = std::getenv("EYETOY_TRACE_CAMERA") != nullptr; return on; }

        enum class Source { None, Synthetic };
        Source source()
        {
            static const Source s = [] {
                const char *v = std::getenv("EYETOY_CAMERA");
                const std::string name = v ? v : "synthetic";
                if (name == "none")
                    return Source::None;
                if (name != "synthetic")
                    std::fprintf(stderr, "[eyetoy:camera] EYETOY_CAMERA=%s is not a source (none, synthetic): synthetic\n", name.c_str());
                return Source::Synthetic;
            }();
            return s;
        }

        uint32_t rd32(uint32_t a) { uint32_t v; std::memcpy(&v, g_ram + (a & 0x1FFFFFFu), 4); return v; }
        void wr32(uint32_t a, uint32_t v) { std::memcpy(g_ram + (a & 0x1FFFFFFu), &v, 4); }
        uint8_t rd8(uint32_t a) { return g_ram[a & 0x1FFFFFFu]; }
        void wr8(uint32_t a, uint8_t v) { g_ram[a & 0x1FFFFFFu] = v; }

        void ret(R5900Context *ctx, int64_t v)
        {
            ctx->r[2].sd[0] = v;
            ctx->pc = ctx->r[31].uw[0];
        }

        // sceCamera::init(this, index) 0x158260: only reached with no camera source. -1: no camera.
        void cameraInit(uint8_t *, R5900Context *ctx, Runtime *)
        {
            if (trace())
                std::printf("[eyetoy:camera] sceCamera::init(%x, %u): no camera\n", ctx->r[4].uw[0], ctx->r[5].uw[0]);
            ret(ctx, -1);
        }

        // BindAudioDevice() 0x16c570: binds the camera's microphone (OV519's RPC service 0x80000213) until it answers,
        // then sends it two set-up calls; 1 when bound, 0 when the bind fails. No microphone yet: 0 (the game then
        // prints "Vision failed to bind to ov519 audio device." and records video messages without sound).
        void bindAudioDevice(uint8_t *, R5900Context *ctx, Runtime *)
        {
            if (trace())
                std::printf("[eyetoy:camera] BindAudioDevice: no microphone\n");
            ret(ctx, 0);
        }

        // ov519VideoStream::init(this, format, size, framerate) 0x15bd70: the stream's size set (sceVideoStream::init's
        // table), the camera configured. With a source: initialised (2). Without: no camera (0), as sceCamera::init
        // failing leaves it.
        void streamInit(uint8_t *, R5900Context *ctx, Runtime *)
        {
            const uint32_t self = ctx->r[4].uw[0];
            const uint32_t size = ctx->r[6].uw[0] & 0xFFu;
            wr32(self + 0x0c, 0);
            wr32(self + 0x10, size == 1 ? 160 : size == 2 ? 640 : 320);
            wr32(self + 0x14, size == 1 ? 112 : size == 2 ? 480 : 240);
            const uint8_t state = source() == Source::None ? 0 : 2;
            wr8(self + 0x24, state);
            std::printf("[eyetoy:camera] ov519VideoStream::init: format %u, size %u (%ux%u), %u fps: %s\n",
                        ctx->r[5].uw[0] & 0xFFu, size, rd32(self + 0x10), rd32(self + 0x14), ctx->r[7].uw[0],
                        state ? "synthetic camera" : "no camera");
            ret(ctx, state ? state : -1);
        }

        // ov519VideoStream::status(this) 0x15c3a0: the state. (On the console it also reads SIF register 0x1f, which
        // OV519.IRX sets while a camera is plugged in.)
        void streamStatus(uint8_t *, R5900Context *ctx, Runtime *)
        {
            ret(ctx, rd8(ctx->r[4].uw[0] + 0x24));
        }

        // ov519VideoStream::start / stop (this) 0x15c7f0 / 0x15c890: started (3) / initialised (2), as
        // sceVideoStream::start / stop set them; on the console they also tell the camera to stream or stop.
        void streamStart(uint8_t *, R5900Context *ctx, Runtime *)
        {
            const uint32_t self = ctx->r[4].uw[0];
            if (rd8(self + 0x24) >= 2)
                wr8(self + 0x24, 3);
            ret(ctx, 0);
        }
        void streamStop(uint8_t *, R5900Context *ctx, Runtime *)
        {
            const uint32_t self = ctx->r[4].uw[0];
            if (rd8(self + 0x24) >= 2)
                wr8(self + 0x24, 2);
            ret(ctx, 0);
        }

        // ov519VideoStream::setAttribute(this, attribute, a, b) 0x15c790: the camera's settings (exposure, ...).
        void streamSetAttribute(uint8_t *, R5900Context *ctx, Runtime *)
        {
            ret(ctx, 0);
        }

        // An attached sceImage (+4 width, +8 height, +0x14 the pixels: 16 bits each, row by row, as Vision reads them:
        // image_count_rect16 0x13c160 takes data + (y * width + x) * 2) filled with one value.
        void fill16(uint32_t image, uint16_t value)
        {
            if (!image)
                return;
            const uint32_t w = rd32(image + 4), h = rd32(image + 8), data = rd32(image + 0x14);
            if (!data || w > 1024 || h > 1024)
                return;
            uint8_t *p = g_ram + (data & 0x1FFFFFFu);
            for (uint32_t i = 0; i < w * h; ++i)
                std::memcpy(p + i * 2, &value, 2);
        }

        // A rectangle of an image (clipped to it) set to one value.
        void rect16(uint32_t image, int x0, int y0, int w, int h, uint16_t value)
        {
            if (!image)
                return;
            const int iw = static_cast<int>(rd32(image + 4)), ih = static_cast<int>(rd32(image + 8));
            const uint32_t data = rd32(image + 0x14);
            if (!data || iw > 1024 || ih > 1024)
                return;
            uint8_t *p = g_ram + (data & 0x1FFFFFFu);
            for (int y = std::max(y0, 0); y < std::min(y0 + h, ih); ++y)
                for (int x = std::max(x0, 0); x < std::min(x0 + w, iw); ++x)
                    std::memcpy(p + (y * iw + x) * 2, &value, 2);
        }

        // EYETOY_CAMERA_WAVE=x,y[,from-to]: the synthetic picture's "hand": a bright 40 x 40 square at camera pixel
        // (x, y) of the 320 x 240 picture, swinging 16 pixels side to side every camera frame, between game frames
        // from and to (always without them). What the game's motion buttons take for a wave over them.
        struct Wave
        {
            bool on = false;
            int x = 0, y = 0;
            uint32_t from = 0, to = ~0u;
        };
        const Wave &wave()
        {
            static const Wave w = [] {
                Wave v;
                if (const char *e = std::getenv("EYETOY_CAMERA_WAVE"))
                {
                    unsigned from = 0, to = ~0u;
                    const int n = std::sscanf(e, "%d,%d,%u-%u", &v.x, &v.y, &from, &to);
                    v.on = n >= 2;
                    if (n == 4)
                        v.from = from, v.to = to;
                }
                return v;
            }();
            return w;
        }

        // ov519VideoStream::acquire(this) 0x15c410: the newest frame into the attached images; its number, or -1
        // when the stream is not started.
        void streamAcquire(uint8_t *, R5900Context *ctx, Runtime *)
        {
            const uint32_t self = ctx->r[4].uw[0];
            if (rd8(self + 0x24) != 3)
            {
                ret(ctx, -1);
                return;
            }
            const uint32_t frame = rd32(self + 0x0c) + 1;
            wr32(self + 0x0c, frame);
            // The synthetic picture: an even mid grey (Y 128, Cr / Cb 128: no colour), and the wave's hand when asked.
            fill16(rd32(self + 0x18), 128);
            fill16(rd32(self + 0x1c), 128);
            fill16(rd32(self + 0x20), 128);
            const Wave &w = wave();
            const uint64_t now = gameFrames();
            if (w.on && now >= w.from && now <= w.to)
            {
                const int swing = (frame & 1) ? 16 : -16; // every frame: the motion buttons fill as long as they see motion
                rect16(rd32(self + 0x18), w.x - 20 + swing, w.y - 20, 40, 40, 235);
            }
            if (trace() && (frame <= 2 || frame % 600 == 0))
                std::printf("[eyetoy:camera] frame %u (images %x %x %x)\n", frame, rd32(self + 0x18),
                            rd32(self + 0x1c), rd32(self + 0x20));
            ret(ctx, frame);
        }
    } // namespace

    void installCamera(Runtime &rt, bozo::port::Registry &r)
    {
        g_ram = rt.memory.ram();
        r.registerFunction(0x158260, cameraInit);         // sceCamera::init
        r.registerFunction(0x16c570, bindAudioDevice);    // BindAudioDevice
        r.registerFunction(0x15bd70, streamInit);         // ov519VideoStream::init
        r.registerFunction(0x15c3a0, streamStatus);       // ov519VideoStream::status
        r.registerFunction(0x15c410, streamAcquire);      // ov519VideoStream::acquire
        r.registerFunction(0x15c790, streamSetAttribute); // ov519VideoStream::setAttribute
        r.registerFunction(0x15c7f0, streamStart);        // ov519VideoStream::start
        r.registerFunction(0x15c890, streamStop);         // ov519VideoStream::stop
    }
} // namespace eyetoy
