// EyeToy: Play's native port boundary.
#pragma once
#include "bozo/libs/libraries.h"
#include "bozo/port.h"
#include <cstdint>
#include <string>
#include <vector>

namespace eyetoy
{
    // The port's overrides (registerFunction by address) and native instruction sites (runtime/eyetoy_port.cpp).
    void install(Runtime &rt, bozo::port::Registry &registry);
    // The engine's libraries, for the port's handlers (set by the runner before install).
    void setLibraries(bozo::libs::Libraries *libraries);
    bozo::libs::Libraries *libraries();
    // WADLINK.IRX's RPC server: DATA.WAD's files from the disc (runtime/eyetoy_wad.cpp), installed as the game loads it.
    void installWad(bozo::libs::Libraries &libraries);
    // A file of DATA.WAD ("wadlink0:..\data\...") as the disc's sectors: its first sector and its size.
    // A whole file of DATA.WAD (a name as the game gives it), read from the disc.
    bool readWadFile(bozo::libs::Libraries &libraries, const std::string &path, std::vector<uint8_t> &out);
    bool locateWadFile(bozo::libs::Libraries &libraries, const std::string &path, uint32_t &lbn, uint32_t &bytes);
    // The IOP modules: LIBSD, SDRDRV and MSTR61D compiled from the disc, module loads (runtime/eyetoy_audio.cpp).
    void installAudio(bozo::libs::Libraries &libraries);
    // The camera at the game's video library (runtime/eyetoy_camera.cpp).
    void installCamera(Runtime &rt, bozo::port::Registry &registry);
    // EYETOY_CAMERA=webcam is honoured only when allowed (a shown window; set before the game runs). closeCamera ends
    // the webcam's thread and Media Foundation, at the run's end.
    void allowWebcam(bool allowed);
    void closeCamera();
    // The game's renderer, native (runtime/eyetoy_render.cpp).
    void installRender(Runtime &rt, bozo::port::Registry &registry);
    // The game frames drawn so far (DmaSync::KickDMA's).
    uint64_t gameFrames();
    // Where the game is: the worlds and the hub screens as they change (runtime/eyetoy_trace.cpp).
    void installTrace(bozo::port::Registry &registry);
    // The movies, at the game's movie API (runtime/eyetoy_movie.cpp).
    void installMovie(Runtime &rt, bozo::port::Registry &registry);
    // The playing movie's sound added into a field's stereo samples (the runner's audio callback).
    void mixMovieSound(int16_t *pcm, size_t frames);
    // EYETOY_TRACE_THREADS=n: the threads every n frames (called at each frame's end).
    void traceThreads(Runtime *rt, uint64_t frame);
    // The loading thread's idle loop: RotateThreadReadyQueue answered, the clock taken to the next event while the
    // thread only polls (runtime/eyetoy_threads.cpp). EYETOY_TRACE_IDLE=1: its count every 300 frames.
    void installThreads(bozo::port::Registry &registry);
    void installMemoryCards(bozo::port::Registry &registry); // runtime/eyetoy_mc.cpp: sceMcMkdir
    void traceIdle(uint64_t frame);
    // EYETOY_TRACE_RPC=1: RPC calls by service and command, every 250 frames.
    void traceRpc(uint64_t frame);
    // Save states: the port's own part (the compiled sound modules, VU1, the GS, WADLINK's open files, the frame count),
    // a section of the engine's state (runtime/eyetoy_audio.cpp). Each file's piece:
    void installState(bozo::state::Sections &sections);
    void serializeWad(bozo::state::Archive &a);
    void serializeRender(bozo::state::Archive &a);
} // namespace eyetoy
