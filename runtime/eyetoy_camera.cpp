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
// opened), "clip:FILE" (a recorded clip: YUV4MPEG2 read here, below; any other video Windows plays, through Media
// Foundation: runtime/eyetoy_camera_mf.cpp), "webcam[:N]" (the PC's webcam, in the window build only, opened when the
// game starts the camera). A headless or hidden run never opens a real camera: the headless build has no webcam code.
#include "eyetoy_camera_mf.h"
#include "eyetoy_port.h"
#include "bozo/ee/dispatcher.h"
#include "bozo/runtime.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace eyetoy
{
    namespace
    {
        uint8_t *g_ram = nullptr;

        bool trace() { static const bool on = std::getenv("EYETOY_TRACE_CAMERA") != nullptr; return on; }

        // A recorded clip (EYETOY_CAMERA=clip:FILE): YUV4MPEG2 (.y4m), 8-bit 4:2:0 or 4:4:4, any size and rate, as FFmpeg
        // writes it from any recording ("ffmpeg -i in.mp4 -vf scale=320:240 -pix_fmt yuv420p clip.y4m"). It plays in the
        // game's time (its frame rate against the game's 60 frames a second) from the stream's start, and loops.
        struct Clip
        {
            std::FILE *file = nullptr;
            uint32_t width = 0, height = 0, chromaW = 0, chromaH = 0, rateNum = 30, rateDen = 1, frames = 0;
            long first = 0;      // the first FRAME header's offset
            size_t frameBytes = 0; // a frame's planes (Y, then Cb, then Cr)
            int64_t loaded = -1;
            std::vector<uint8_t> planes;
        } g_clip;

        bool openClip(const std::string &path)
        {
            Clip &c = g_clip;
            c.file = std::fopen(path.c_str(), "rb");
            if (!c.file)
            {
                std::fprintf(stderr, "[eyetoy:camera] clip %s: cannot open it\n", path.c_str());
                return false;
            }
            char header[512] = {};
            if (!std::fgets(header, sizeof(header), c.file) || std::strncmp(header, "YUV4MPEG2 ", 10) != 0)
            {
                std::fprintf(stderr, "[eyetoy:camera] clip %s: not a YUV4MPEG2 file\n", path.c_str());
                return false;
            }
            std::string chroma = "420jpeg";
            for (char *t = std::strtok(header + 10, " \n"); t; t = std::strtok(nullptr, " \n"))
                switch (t[0])
                {
                case 'W': c.width = static_cast<uint32_t>(std::atoi(t + 1)); break;
                case 'H': c.height = static_cast<uint32_t>(std::atoi(t + 1)); break;
                case 'F': std::sscanf(t + 1, "%u:%u", &c.rateNum, &c.rateDen); break;
                case 'C': chroma = t + 1; break;
                default: break;
                }
            const bool c444 = chroma.rfind("444", 0) == 0 && chroma != "444alpha";
            if (!c444 && chroma.rfind("420", 0) != 0)
            {
                std::fprintf(stderr, "[eyetoy:camera] clip %s: chroma C%s (4:2:0 or 4:4:4 only)\n", path.c_str(), chroma.c_str());
                return false;
            }
            if (!c.width || !c.height || c.width > 4096 || c.height > 4096 || !c.rateNum || !c.rateDen)
            {
                std::fprintf(stderr, "[eyetoy:camera] clip %s: size %ux%u, rate %u:%u\n", path.c_str(), c.width, c.height, c.rateNum, c.rateDen);
                return false;
            }
            c.chromaW = c444 ? c.width : (c.width + 1) / 2;
            c.chromaH = c444 ? c.height : (c.height + 1) / 2;
            c.frameBytes = size_t(c.width) * c.height + 2 * size_t(c.chromaW) * c.chromaH;
            c.first = std::ftell(c.file);
            std::fseek(c.file, 0, SEEK_END);
            const long end = std::ftell(c.file);
            c.frames = static_cast<uint32_t>((end - c.first) / static_cast<long>(6 + c.frameBytes)); // "FRAME\n" + planes
            c.planes.resize(c.frameBytes);
            std::printf("[eyetoy:camera] clip %s: %ux%u, %u:%u frames/s, C%s, %u frames\n", path.c_str(), c.width, c.height,
                        c.rateNum, c.rateDen, chroma.c_str(), c.frames);
            return c.frames > 0;
        }

        // The clip's frame `index` (looping) into g_clip.planes; false when it cannot be read.
        bool loadClipFrame(uint64_t index)
        {
            Clip &c = g_clip;
            const int64_t i = static_cast<int64_t>(index % c.frames);
            if (i == c.loaded)
                return true;
            char tag[6];
            if (std::fseek(c.file, c.first + static_cast<long>(i * (6 + c.frameBytes)), SEEK_SET) != 0 ||
                std::fread(tag, 1, 6, c.file) != 6 || std::memcmp(tag, "FRAME", 5) != 0 || tag[5] != '\n' ||
                std::fread(c.planes.data(), 1, c.frameBytes, c.file) != c.frameBytes)
            {
                std::fprintf(stderr, "[eyetoy:camera] clip: frame %lld unreadable (FRAME headers with parameters are not read)\n",
                             static_cast<long long>(i));
                return false;
            }
            c.loaded = i;
            return true;
        }

        enum class Source { None, Synthetic, Clip, Video, Webcam };
        bool g_webcamAllowed = false; // the window build, shown: set by eyetoy_main.cpp
        int g_webcamIndex = 0;
        Source source()
        {
            static const Source s = [] {
                const char *v = std::getenv("EYETOY_CAMERA");
                const std::string name = v ? v : "synthetic";
                if (name == "none")
                    return Source::None;
                if (name.rfind("clip:", 0) == 0)
                {
                    const std::string path = name.substr(5);
                    std::string lower = path;
                    for (char &ch : lower)
                        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    const bool y4m = lower.size() >= 4 && lower.compare(lower.size() - 4, 4, ".y4m") == 0;
                    if (y4m && openClip(path))
                        return Source::Clip;
#ifdef _WIN32
                    if (!y4m && cameramf::openFile(path))
                        return Source::Video;
#endif
                    std::fprintf(stderr, "[eyetoy:camera] the clip is not played: synthetic\n");
                    return Source::Synthetic;
                }
                if (name == "webcam" || name.rfind("webcam:", 0) == 0)
                {
#if defined(_WIN32) && defined(EYETOY_WITH_WINDOW)
                    if (g_webcamAllowed)
                    {
                        g_webcamIndex = name.size() > 7 ? std::atoi(name.c_str() + 7) : 0;
                        return Source::Webcam;
                    }
#endif
                    std::fprintf(stderr, "[eyetoy:camera] no webcam in a headless or hidden run: synthetic\n");
                    return Source::Synthetic;
                }
                if (name != "synthetic")
                    std::fprintf(stderr, "[eyetoy:camera] EYETOY_CAMERA=%s is not a source (none, synthetic, clip:FILE, webcam[:N]): synthetic\n", name.c_str());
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
                        !state ? "no camera" : source() == Source::Clip || source() == Source::Video ? "recorded clip" : source() == Source::Webcam ? "webcam" : "synthetic camera");
            ret(ctx, state ? state : -1);
        }

        // ov519VideoStream::status(this) 0x15c3a0: the state. (On the console it also reads SIF register 0x1f, which
        // OV519.IRX sets while a camera is plugged in.)
        void streamStatus(uint8_t *, R5900Context *ctx, Runtime *)
        {
            ret(ctx, rd8(ctx->r[4].uw[0] + 0x24));
        }

        uint64_t g_streamStart = 0; // the game frame the stream started at (the clip's time)

        // ov519VideoStream::start / stop (this) 0x15c7f0 / 0x15c890: started (3) / initialised (2), as
        // sceVideoStream::start / stop set them; on the console they also tell the camera to stream or stop.
        void streamStart(uint8_t *, R5900Context *ctx, Runtime *)
        {
            const uint32_t self = ctx->r[4].uw[0];
            if (rd8(self + 0x24) >= 2)
                wr8(self + 0x24, 3);
            g_streamStart = gameFrames();
#if defined(_WIN32) && defined(EYETOY_WITH_WINDOW)
            // The webcam opens when the game first starts the camera (and stays open for the session).
            static bool tried = false;
            if (source() == Source::Webcam && !tried)
            {
                tried = true;
                if (!cameramf::openWebcam(g_webcamIndex))
                    std::fprintf(stderr, "[eyetoy:camera] the webcam is not used: a grey picture\n");
            }
#endif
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
            if (trace())
                std::printf("[eyetoy:camera] setAttribute(%u, %u, %u)\n", ctx->r[5].uw[0], ctx->r[6].uw[0], ctx->r[7].uw[0]);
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

        // A plane of the clip (w x h bytes) scaled into an attached image (nearest sample), mirrored left to right: the
        // game draws the camera's picture as it gets it (the clip's text reads the right way round), and players see
        // themselves as in a mirror, so the EyeToy's pictures come mirrored, unlike a recording's.
        // EYETOY_CAMERA_MIRROR=0: the clip as it is (one recorded mirrored already).
        void blit16(uint32_t image, const uint8_t *plane, uint32_t w, uint32_t h)
        {
            static const bool mirror = [] { const char *v = std::getenv("EYETOY_CAMERA_MIRROR"); return !(v && *v == '0'); }();
            if (!image)
                return;
            const uint32_t iw = rd32(image + 4), ih = rd32(image + 8), data = rd32(image + 0x14);
            if (!data || !iw || !ih || iw > 1024 || ih > 1024)
                return;
            uint8_t *p = g_ram + (data & 0x1FFFFFFu);
            for (uint32_t y = 0; y < ih; ++y)
            {
                const uint8_t *row = plane + size_t(y * h / ih) * w;
                for (uint32_t x = 0; x < iw; ++x)
                {
                    const uint16_t v = row[(mirror ? iw - 1 - x : x) * w / iw];
                    std::memcpy(p + (size_t(y) * iw + x) * 2, &v, 2);
                }
            }
        }

        // A Media Foundation picture (Y, Cb, Cr at full size) into the images (Y, Cr, Cb).
        [[maybe_unused]] void blitFrame(uint32_t self, const cameramf::Frame &f)
        {
            blit16(rd32(self + 0x18), f.y.data(), f.width, f.height);
            blit16(rd32(self + 0x1c), f.cr.data(), f.width, f.height);
            blit16(rd32(self + 0x20), f.cb.data(), f.width, f.height);
        }
        [[maybe_unused]] cameramf::Frame g_webcamFrame;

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
            // The clip's frame at the game's time since the stream started (Y, then Cb and Cr: the images are Y, Cr, Cb).
            // Otherwise the synthetic picture: an even mid grey (Y 128, Cr / Cb 128: no colour). The wave's hand on top
            // when asked.
            const Clip &c = g_clip;
            if (source() == Source::Clip &&
                loadClipFrame((gameFrames() - g_streamStart) * c.rateNum / (uint64_t(c.rateDen) * 60)))
            {
                const uint8_t *y = c.planes.data(), *cb = y + size_t(c.width) * c.height, *cr = cb + size_t(c.chromaW) * c.chromaH;
                blit16(rd32(self + 0x18), y, c.width, c.height);
                blit16(rd32(self + 0x1c), cr, c.chromaW, c.chromaH);
                blit16(rd32(self + 0x20), cb, c.chromaW, c.chromaH);
            }
#ifdef _WIN32
            else if (const cameramf::Frame *f = source() == Source::Video
                                                    ? cameramf::fileFrameAt(static_cast<int64_t>((gameFrames() - g_streamStart) * 10000000ull / 60))
                                                    : nullptr)
                blitFrame(self, *f);
#endif
#if defined(_WIN32) && defined(EYETOY_WITH_WINDOW)
            else if (source() == Source::Webcam && cameramf::webcamFrame(g_webcamFrame))
                blitFrame(self, g_webcamFrame);
#endif
            else
            {
                fill16(rd32(self + 0x18), 128);
                fill16(rd32(self + 0x1c), 128);
                fill16(rd32(self + 0x20), 128);
            }
            const Wave &w = wave();
            const uint64_t now = gameFrames();
            if (w.on && now >= w.from && now <= w.to)
            {
                const int swing = (frame & 1) ? 16 : -16; // every frame: the motion buttons fill as long as they see motion
                rect16(rd32(self + 0x18), w.x - 20 + swing, w.y - 20, 40, 40, 235);
            }
            if (trace() && (frame <= 2 || frame % 600 == 0))
                std::printf("[eyetoy:camera] frame %u (images %x %x %x), game frame %llu, %llu since the stream started\n",
                            frame, rd32(self + 0x18), rd32(self + 0x1c), rd32(self + 0x20),
                            static_cast<unsigned long long>(gameFrames()),
                            static_cast<unsigned long long>(gameFrames() - g_streamStart));
            ret(ctx, frame);
        }
    } // namespace

    void allowWebcam(bool allowed) { g_webcamAllowed = allowed; }
    void closeCamera()
    {
#ifdef _WIN32
        cameramf::close();
#endif
    }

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
