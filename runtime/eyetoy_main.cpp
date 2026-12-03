// EyeToy: Play on BozoEngine: the headless runner (eyetoy-headless) and the window build (eyetoy).
// It prints what is not native yet: the end reason, unknown device accesses by site, library calls by name
// (EYETOY_CALL_STATS=1). Each stop is the next thing to name or answer. No camera is opened by this runner, ever (the
// camera sources: runtime/eyetoy_camera.cpp). The window build plays no sound yet.
//
// eyetoy --hidden: no window is shown; the game renders offscreen and EYETOY_CAPTURE_FRAMES=<n>[,<first>:<last>:<step>]
// writes the picture at those game frames as frame_<n>.png into EYETOY_CAPTURE_DIR (play tests, README screenshots).
#include "bozo/audio/wav.h"
#include "bozo/ee/dispatcher.h"
#include "bozo/host/free_host.h"
#include "bozo/port.h"
#include "eyetoy_functions.h"
#include "eyetoy_port.h"
#include "eyetoy_winusb_setup.h"
#ifdef EYETOY_WITH_WINDOW
#include "bozo/app/app.h"
#include "bozo/app/audio_device.h"
#include "bozo/app/device_pad.h"
#include "bozo/app/frame_pacer.h"
#include "bozo/app/window.h"
#include "bozo/render/renderer.h"
#endif
#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>
#include <vector>

int main(int argc, char **argv)
{
#if defined(_WIN32) && defined(EYETOY_WITH_WINDOW)
    // The elevated run the game starts to give the EyeToy its driver (runtime/eyetoy_winusb_setup.h): that only.
    if (argc == 2 && std::strcmp(argv[1], "--setup-eyetoy-camera") == 0)
        return eyetoy::winusb::setupCommand();
#endif
#ifdef EYETOY_WITH_WINDOW
    // The port as a PC game: its user folder (%APPDATA%\EyeToy_Recomp: the memory cards, input.ini, video.ini).
    bozo::app::setIdentity({"EyeToy: Play", "EyeToy_Recomp", "", "SCUS_973.19"});
#endif
    bozo::host::FreeOptions options;
    options.framePeriodCycles = 294912000 / 60; // NTSC (VMODE = NTSC in SYSTEM.CNF)
    options.elf = EYETOY_DEFAULT_ELF;           // the prepared ELF (tools/eyetoy_prepare.py): its own symbols
    options.iso = EYETOY_DEFAULT_ISO;
    options.frames = 600;
    options.printGameOutput = true;
    options.advanceLibrariesWhileStalled = true;
    options.gameTag = "SCUS-97319"; // a save state loads only into EyeToy: Play
    std::string wav, dumpRam;
    bool mute = false, framesGiven = false; // --mute: no sound through the speakers (a hidden window is always muted)
#ifdef EYETOY_WITH_WINDOW
    bozo::app::WindowOptions windowOptions;
    windowOptions.title = "EyeToy: Play - BozoEngine";
    windowOptions.width = 960;
    windowOptions.height = 720;
    if (const char *e = std::getenv("EYETOY_CAPTURE_FRAMES"))
        for (const char *p = e; p && *p;)
        {
            unsigned long long first, last, step;
            if (std::sscanf(p, "%llu:%llu:%llu", &first, &last, &step) == 3 && step > 0)
                for (unsigned long long f = first; f <= last; f += step)
                    windowOptions.captureFrames.push_back(f);
            else if (std::sscanf(p, "%llu", &first) == 1)
                windowOptions.captureFrames.push_back(first);
            p = std::strchr(p, ',');
            if (p)
                ++p;
        }
    if (const char *e = std::getenv("EYETOY_CAPTURE_DIR"))
        windowOptions.captureDir = e;
#endif
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if (a == "--frames" && i + 1 < argc)
        {
            options.frames = std::stoul(argv[++i]);
            framesGiven = true;
        }
        else if (a == "--mute")
            mute = true;
        else if (a == "--pad-script" && i + 1 < argc)
            options.padScript = argv[++i];
        else if (a == "--card-dir" && i + 1 < argc)
            options.cardDir = argv[++i];
        else if (a == "--out" && i + 1 < argc)
            options.out = argv[++i];
        else if (a == "--elf" && i + 1 < argc)
            options.elf = argv[++i];
        else if (a == "--iso" && i + 1 < argc)
            options.iso = argv[++i];
        else if (a == "--wav" && i + 1 < argc)
            wav = argv[++i];
        else if (a == "--profile-io")
            options.profileIo = true;
        else if (a == "--quiet")
            options.printGameOutput = false;
        else if (a == "--dump-ram" && i + 1 < argc)
            dumpRam = argv[++i];
        else if (a == "--load-state" && i + 1 < argc)
            options.loadState = argv[++i];
        else if (a == "--save-state" && i + 1 < argc)
            options.saveState = argv[++i];
        else if (a == "--save-state-at" && i + 1 < argc)
            options.saveStateFrame = std::stoul(argv[++i]);
#ifdef EYETOY_WITH_WINDOW
        else if (a == "--hidden") // no visible window: the game renders offscreen (captures still work)
        {
            windowOptions.hidden = true;
            windowOptions.captureScene = true;
        }
#endif
        else
        {
            std::fprintf(stderr, "Usage: eyetoy-headless [--frames N] [--elf FILE] [--iso FILE] [--card-dir DIR]\n"
                                 "                       [--pad-script FILE] [--wav FILE] [--out FILE] [--profile-io] [--quiet]\n"
                                 "                       [--dump-ram FILE] [--load-state FILE] [--save-state FILE --save-state-at N]\n"
                                 "eyetoy (the window): also [--hidden] [--mute]; it plays in real time with sound and controllers\n");
            return a == "--help" ? 0 : 2;
        }
    }
#ifdef EYETOY_WITH_WINDOW
    // The window plays: in real time (held to the game's rate), with sound and the PC's controllers, until it is
    // closed. A hidden window (captures, tests) runs as fast as it goes and makes no sound.
    const bool playing = !windowOptions.hidden;
    if (windowOptions.hidden)
        mute = true;
    if (!framesGiven && playing)
        options.frames = 0;
#else
    const bool playing = false;
#endif
    options.realTime = playing;
    // The PC's webcam (EYETOY_CAMERA=webcam) only in a shown window: a hidden or headless run never opens a camera.
    // A scripted run (--pad-script) never opens one either, even in a shown window.
    eyetoy::allowWebcam(playing && options.padScript.empty());
#ifdef EYETOY_WITH_WINDOW
    // The memory cards of a played game live in the user folder, so the profiles and the progress outlive the session.
    // Scripted and hidden runs keep fresh cards in memory unless given --card-dir, so a test never touches the player's
    // saves; EYETOY_MEMORY_CARDS=1 keeps them in memory for a played game too.
    if (playing && options.padScript.empty() && options.cardDir.empty() && !std::getenv("EYETOY_MEMORY_CARDS") &&
        !bozo::app::userDirectory().empty())
    {
        options.cardDir = bozo::app::userDirectory().string();
        std::printf("[eyetoy] memory cards in %s%c", options.cardDir.c_str(), 10);
    }
#endif
    bozo::host::FreeHost host(options);
    bozo::ee::Dispatcher d(host);
    eyetoy::setLibraries(&host.libraries());
    eyetoy::installAudio(host.libraries());
    if (auto *sections = host.stateSections())
        eyetoy::installState(*sections);
    d.setFunctions(eyetoy_function_table, eyetoy_function_count, eyetoy_resume_table, eyetoy_resume_count);
    bozo::port::Registry registry;
    eyetoy::install(d.runtime(), registry);
    std::string error;
    if (!host.setUp(d, eyetoy_external_table, eyetoy_external_count, &registry, error))
    {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }
#ifdef EYETOY_WITH_WINDOW
    // A hidden run (captures, tests) is reproducible: in lockstep (BozoEngine's WindowOptions::lockstep), the game
    // holds after each frame until the window has presented it, and at each capture frame until it is captured. The
    // previous frame a draw samples (Beat Freak's fade-in rings: docs/RECOMP_NOTES.md, "Render-to-texture") is then
    // the game's previous frame, not whichever the window last presented, and a capture is that very frame's picture.
    // EYETOY_NO_LOCKSTEP=1: as fast as the window comes round instead.
    std::atomic<uint64_t> presented{0}, captured{0};
    std::vector<uint64_t> holdAt;
    const bool lockstep = windowOptions.hidden && !std::getenv("EYETOY_NO_LOCKSTEP");
    if (lockstep)
    {
        holdAt = windowOptions.captureFrames;
        std::sort(holdAt.begin(), holdAt.end());
        windowOptions.lockstep = true;
        windowOptions.vsync = false;
        windowOptions.onPresented = [&presented](uint64_t publishes) { presented.store(publishes, std::memory_order_release); };
        windowOptions.onCaptured = [&captured](uint64_t frames) { captured.store(frames, std::memory_order_release); };
    }
    const auto hold = [](const std::atomic<uint64_t> &counter, uint64_t until)
    {
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (counter.load(std::memory_order_acquire) < until && std::chrono::steady_clock::now() < limit)
            std::this_thread::yield();
    };
    bozo::app::FramePacer pacer;
    pacer.setPaced(playing && !std::getenv("EYETOY_UNPACED"));
    bozo::app::DevicePad devices;
    bozo::app::AudioDevice audio;
    if (playing && options.padScript.empty())
        host.libraries().pad.input = &devices; // keyboard and gamepads (the engine's input.ini)
#endif
    host.onFrame = [&](uint64_t f, const R5900Context *ctx)
    {
#ifdef EYETOY_WITH_WINDOW
        if (playing)
            pacer.frameEnd();
        if (lockstep)
        {
            hold(presented, bozo::render::Renderer::instance().publishes());
            if (std::binary_search(holdAt.begin(), holdAt.end(), f + 1)) // f + 1: the frames ended
                hold(captured, f + 1);
        }
#endif
        eyetoy::traceRpc(f);
        // EYETOY_TRACE_FRAMES=1: the host's time for each 60 frames and the slowest of them (where a screen is slow).
        static const bool traceFrames = std::getenv("EYETOY_TRACE_FRAMES") != nullptr;
        if (traceFrames)
        {
            using Clock = std::chrono::steady_clock;
            static Clock::time_point last = Clock::now(), batch = last;
            static double worst = 0.0;
            const Clock::time_point now = Clock::now();
            worst = std::max(worst, std::chrono::duration<double, std::milli>(now - last).count());
            last = now;
            if ((f + 1) % 60 == 0)
            {
                std::printf("[eyetoy:time] frames %llu-%llu: %.1f ms, the slowest %.2f ms\n", (unsigned long long)(f - 59),
                            (unsigned long long)f, std::chrono::duration<double, std::milli>(now - batch).count(), worst);
                std::fflush(stdout);
                batch = now;
                worst = 0.0;
            }
        }
        if (f % 60 == 0)
            std::printf("[eyetoy] frame=%llu pc=%x cycles=%llu\n", (unsigned long long)f, ctx->pc,
                        (unsigned long long)d.now());
    };
    bozo::audio::WavWriter recording;
    if (!wav.empty() && !recording.open(wav))
    {
        std::fprintf(stderr, "cannot open WAV %s\n", wav.c_str());
        return 2;
    }
    std::vector<int16_t> mixed;
    host.onAudio = [&](uint64_t, const int16_t *samples, size_t count)
    {
        mixed.assign(samples, samples + count * 2);
        eyetoy::mixMovieSound(mixed.data(), count); // a movie's sound, while one plays
        const int16_t *pcm = mixed.data();
        if (recording.isOpen())
            recording.write(pcm, count);
#ifdef EYETOY_WITH_WINDOW
        if (playing && !mute)
            audio.push(pcm, count);
#endif
    };
    uint64_t frames = 0;
    auto run = [&]() -> int
    {
#ifdef EYETOY_WITH_WINDOW
        if (playing && !mute)
            audio.open();
#endif
        try
        {
            frames = host.run();
        }
        catch (const std::exception &e)
        {
            std::fprintf(stderr, "[eyetoy] native failure: %s\n", e.what());
            return 1;
        }
        return 0;
    };
#ifdef EYETOY_WITH_WINDOW
    windowOptions.quitAfterFrames = options.frames;
    bozo::app::Game game;
    game.run = run;
    game.stop = [&] { host.requestStop(); };
    game.framesEnded = [&] { return host.framesEnded(); };
    const int result = bozo::app::runWindow(windowOptions, game, &devices);
#else
    const int result = run();
#endif
    eyetoy::closeCamera(); // the webcam's thread, when one was opened
    if (result != 0)
        return result;
    if (!dumpRam.empty())
        if (FILE *f = std::fopen(dumpRam.c_str(), "wb"))
        {
            std::fwrite(d.runtime().memory.ram(), 1, 0x2000000u, f);
            std::fclose(f);
        }
    std::printf("[eyetoy] frames=%llu end=%s\n", (unsigned long long)frames, host.endReason().c_str());
    const auto &stats = host.stats();
    std::printf("[eyetoy] compatibility: %llu register accesses, %llu unknown; %llu native VU0 calls\n",
                (unsigned long long)stats.ioAccesses, (unsigned long long)stats.ioUnknown,
                (unsigned long long)stats.vu0Calls);
    std::printf("[eyetoy] calls: %llu kernel, %llu library, %llu port overrides\n", (unsigned long long)stats.kernelCalls,
                (unsigned long long)stats.libraryCalls, (unsigned long long)stats.overrideCalls);
    for (const auto &[name, count] : stats.unanswered)
        std::printf("[eyetoy:unanswered] %10llu %s\n", (unsigned long long)count, name.c_str());
    if (std::getenv("EYETOY_CALL_STATS"))
    {
        std::vector<std::pair<uint64_t, std::string>> byName;
        for (const auto &[name, count] : stats.libraryByName)
            byName.emplace_back(count, name);
        std::sort(byName.rbegin(), byName.rend());
        for (const auto &[count, name] : byName)
            std::printf("[eyetoy:lib] %10llu %s\n", (unsigned long long)count, name.c_str());
    }
    for (const auto &[site, counts] : stats.ioSites)
        std::printf("[eyetoy:io] pc=%08x address=%08x reads=%llu writes=%llu %s\n", site.first, site.second,
                    (unsigned long long)counts[0], (unsigned long long)counts[1], host.functionAt(site.first).c_str());
    recording.close();
    return host.endReason().rfind("FAULT:", 0) == 0 ? 1 : 0;
}
