// The EyeToy camera, answered natively at the game's video library (Sony's sceVideo / sceCamera, linked into the game):
// no USB, no OV519.IRX, no IPU is modelled (docs/RECOMP_NOTES.md, "The camera").
//
// sceCamera::init(this, index) 0x158260 binds the camera driver's RPC service 0x1394998 + the camera's index (OV519's
// cam_dispatch) and sends it function 0xb; sceCamera::send 0x1583c0 and sendBuffer 0x158310 carry the other commands
// (a 4-word packet at 0x3f9e10, the result in reply word 0). With no camera source the port answers init as a driver
// with no camera attached would fail: -1, nothing bound, so the game takes its own "camera unplugged" path. The camera
// sources (none, synthetic or recorded clip, webcam) come here; a headless run never opens a real camera.
#include "eyetoy_port.h"
#include "bozo/libs/guest.h"
#include <cstdio>
#include <cstdlib>

namespace eyetoy
{
    namespace
    {
        bool trace() { static const bool on = std::getenv("EYETOY_TRACE_CAMERA") != nullptr; return on; }

        // sceCamera::init(this, index): -1, no camera.
        void cameraInit(uint8_t *, R5900Context *ctx, Runtime *)
        {
            if (trace())
                std::printf("[eyetoy:camera] sceCamera::init(%x, %u): no camera\n", ctx->r[4].uw[0], ctx->r[5].uw[0]);
            ctx->r[2].sd[0] = -1;
            ctx->pc = ctx->r[31].uw[0];
        }

        // BindAudioDevice() 0x16c570: binds the camera's microphone (OV519's RPC service 0x80000213) until it answers,
        // then sends it two set-up calls; 1 when bound, 0 when the bind fails. No camera, no microphone: 0 (the game
        // then prints "Vision failed to bind to ov519 audio device." and records video messages without sound).
        void bindAudioDevice(uint8_t *, R5900Context *ctx, Runtime *)
        {
            if (trace())
                std::printf("[eyetoy:camera] BindAudioDevice: no microphone\n");
            ctx->r[2].sd[0] = 0;
            ctx->pc = ctx->r[31].uw[0];
        }
    } // namespace

    void installCamera(bozo::port::Registry &r)
    {
        r.registerFunction(0x158260, cameraInit);      // sceCamera::init
        r.registerFunction(0x16c570, bindAudioDevice); // BindAudioDevice
    }
} // namespace eyetoy
