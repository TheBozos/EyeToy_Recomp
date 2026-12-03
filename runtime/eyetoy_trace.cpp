// Where the game is, for headless runs: the World it runs (WorldManager) and the hub's screens, printed as they change.
// Observation only: each override prints, then runs the game's own function (its generated body), unchanged.
//
// The worlds' ids (each World's GetID()): 1 HubWorld (the main menu), 2 VideoMsgWorld, 3 LoadingWorld, 4 StartWorld
// (the logos and the intro), 8 KungFoo, 9 PlateSpinner, 10 MirrorTime, 12 KeepUps, 13 BeatFreak, 15 Boxing, 16 boogy,
// 17 GhostCatcher, 18 UFO, 19 RocketRumble, 20-35 the Playroom's effects, 36 Credits.
#include "eyetoy_functions.h"
#include "eyetoy_port.h"
#include "bozo/ee/dispatcher.h"
#include "bozo/ee/kernel.h"
#include <cstdio>
#include <cstdlib>

namespace eyetoy
{
    namespace
    {
        const char *worldName(uint32_t id)
        {
            switch (id)
            {
            case 1: return "HubWorld";
            case 2: return "VideoMsgWorld";
            case 3: return "LoadingWorld";
            case 4: return "StartWorld";
            case 8: return "KungFooWorld";
            case 9: return "PlateSpinner";
            case 10: return "MirrorTime";
            case 12: return "KeepUpsWorld";
            case 13: return "BeatFreak";
            case 15: return "BoxingWorld";
            case 16: return "boogy";
            case 17: return "GhostCatcher";
            case 18: return "UFO";
            case 19: return "RocketRumbleWorld";
            // The Playroom's effects (the hub's screen 9 lists all but 30 and 33).
            case 20: return "MaterialiseEffect";
            case 21: return "NervousEffect";
            case 22: return "CopyCatEffect";
            case 23: return "SpiderEffect";
            case 24: return "MirrorEffect";
            case 25: return "BalloonEffect";
            case 26: return "BeeEffect";
            case 27: return "SparkleEffect";
            case 28: return "LeafEffect";
            case 29: return "SnowEffect";
            case 30: return "CrystalBallEffect";
            case 31: return "UnderWaterEffect";
            case 32: return "BubbleEffect";
            case 34: return "VirusFXWorld";
            case 35: return "LiveVideoEffect";
            case 36: return "CreditsWorld";
            default: return id >= 20 && id <= 35 ? "a Playroom effect" : "?";
            }
        }

        // WorldManager::SwapWorld(WorldID) 0x13b470 (static, as WorldManager's functions are): the world that runs next.
        void swapWorld(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t id = ctx->r[4].uw[0];
            std::printf("[eyetoy:world] SwapWorld %u (%s)\n", id, worldName(id));
            std::fflush(stdout);
            SwapWorld__12WorldManagerF7WorldID_0x13b470(rdram, ctx, rt);
        }

        // WorldManager::LoadWorldAsynchronously(WorldID) 0x13bb90 (static): a world loaded by WorldManager's loading
        // thread (LoadingThreadFunc 0x13bbb0) while another runs.
        void loadWorldAsynchronously(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t id = ctx->r[4].uw[0];
            std::printf("[eyetoy:world] LoadWorldAsynchronously %u (%s)\n", id, worldName(id));
            std::fflush(stdout);
            LoadWorldAsynchronously__12WorldManagerF7WorldID_0x13bb90(rdram, ctx, rt);
        }

        // HubWorld::FadeToScreen(this, screen, change) 0x2ed1f0: the hub's menus.
        void fadeToScreen(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            std::printf("[eyetoy:world] HubWorld::FadeToScreen %d (change %d)\n", static_cast<int32_t>(ctx->r[5].uw[0]),
                        static_cast<int32_t>(ctx->r[6].uw[0]));
            std::fflush(stdout);
            FadeToScreen__8HubWorldFiQ29HubScreen12ScreenChange_0x2ed1f0(rdram, ctx, rt);
        }

        // StartWorld::PlayMovie(this, Movie) 0x30e510 and HubWorld::PlayMovie 0x2ed810.
        void startPlayMovie(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            std::printf("[eyetoy:world] StartWorld::PlayMovie %u\n", ctx->r[5].uw[0]);
            std::fflush(stdout);
            PlayMovie__10StartWorldFQ210StartWorld5Movie_0x30e510(rdram, ctx, rt);
        }
        void hubPlayMovie(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            std::printf("[eyetoy:world] HubWorld::PlayMovie %u\n", ctx->r[5].uw[0]);
            std::fflush(stdout);
            PlayMovie__8HubWorldFQ28HubWorld5Movie_0x2ed810(rdram, ctx, rt);
        }
        // Vision::image_count_rect16(image, x, y, w, h) 0x13c160: the motion pixels in a button's rectangle
        // (EYETOY_TRACE_MOTION=1: each non-zero count, with its rectangle; observation only).
        void countRect(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            static const bool on = std::getenv("EYETOY_TRACE_MOTION") != nullptr;
            const int x = static_cast<int>(ctx->r[5].uw[0]), y = static_cast<int>(ctx->r[6].uw[0]),
                      w = static_cast<int>(ctx->r[7].uw[0]), h = static_cast<int>(ctx->r[8].uw[0]);
            image_count_rect16__6VisionFR10sceImage16iiii_0x13c160(rdram, ctx, rt);
            static uint64_t calls = 0;
            if (on && (ctx->r[2].sw[0] != 0 || (++calls % 600) == 0))
                std::printf("[eyetoy:motion] frame %llu rect (%d, %d, %d x %d): %d%c", static_cast<unsigned long long>(gameFrames()),
                            x, y, w, h, ctx->r[2].sw[0], 10);
        }
    } // namespace

    // EYETOY_TRACE_THREADS=n: every n frames, each thread: its state, its wait and where it is.
    void traceThreads(Runtime *rt, uint64_t frame)
    {
        static const uint64_t every = [] { const char *v = std::getenv("EYETOY_TRACE_THREADS"); return v ? std::strtoull(v, nullptr, 0) : 0ull; }();
        if (!every || frame % every)
            return;
        for (const auto &[id, t] : bozo::port::kernel(rt).threads())
        {
            if (t->frames.empty())
                continue;
            const R5900Context &c = t->frames.front()->ctx;
            std::printf("[eyetoy:threads] frame %llu: thread %d state %d prio %u entry %x wait %u/%x pc %x ra %x (depth %u)\n",
                        static_cast<unsigned long long>(frame), id, static_cast<int>(t->state), t->priority, t->entry,
                        t->waitReason, t->waitObject, c.pc, c.r[31].uw[0], t->depth());
        }
    }

    void installTrace(bozo::port::Registry &r)
    {
        r.registerFunction(0x13b470, swapWorld);               // WorldManager::SwapWorld
        r.registerFunction(0x13bb90, loadWorldAsynchronously); // WorldManager::LoadWorldAsynchronously
        r.registerFunction(0x2ed1f0, fadeToScreen);            // HubWorld::FadeToScreen
        r.registerFunction(0x30e510, startPlayMovie);          // StartWorld::PlayMovie
        r.registerFunction(0x2ed810, hubPlayMovie);            // HubWorld::PlayMovie
        r.registerFunction(0x13c160, countRect);               // Vision::image_count_rect16
    }
} // namespace eyetoy
