// EyeToy: Play's native port boundary.
#pragma once
#include "bozo/libs/libraries.h"
#include "bozo/port.h"
#include <cstdint>

namespace eyetoy
{
    // The port's overrides (registerFunction by address) and native instruction sites (runtime/eyetoy_port.cpp).
    void install(Runtime &rt, bozo::port::Registry &registry);
    // The engine's libraries, for the port's handlers (set by the runner before install).
    void setLibraries(bozo::libs::Libraries *libraries);
    bozo::libs::Libraries *libraries();
    // WADLINK.IRX's RPC server: DATA.WAD's files from the disc (runtime/eyetoy_wad.cpp), installed as the game loads it.
    void installWad(bozo::libs::Libraries &libraries);
    // The IOP modules: LIBSD, SDRDRV and MSTR61D compiled from the disc, module loads (runtime/eyetoy_audio.cpp).
    void installAudio(bozo::libs::Libraries &libraries);
    // The camera at the game's video library (runtime/eyetoy_camera.cpp).
    void installCamera(bozo::port::Registry &registry);
    // The game's renderer, native (runtime/eyetoy_render.cpp).
    void installRender(bozo::port::Registry &registry);
    // EYETOY_TRACE_RPC=1: RPC calls by service and command, every 250 frames.
    void traceRpc(uint64_t frame);
} // namespace eyetoy
