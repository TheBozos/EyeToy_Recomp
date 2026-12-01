// EyeToy: Play's movies (the intro, the hub's), at the game's movie API: Sony's sample movie player linked into the game
// (MovieStart 0x31dba0, MoviePlay 0x31dcf0, MovieQuit 0x31ded0, MovieEnd 0x31dde0; its decoder videoDecMain, readMpeg,
// the IPU's _peepBit...). StartWorld::PlayMovie 0x30e510 and HubWorld::PlayMovie 0x2ed810 both run:
//   MovieStart(name, ...); while (MoviePlay() == 1) { ReadPads(); if (Start or Cross) MovieQuit(); } MovieEnd();
//
// For now each movie ends at once (MoviePlay answers 0: done), with nothing decoded and no IPU or DMA touched, so the
// game goes on to its menus. Decoding the PSS movies natively (FFmpeg, as Amplitude's runtime/amp_ipu.cpp does for
// its IPU streams) and showing them is the movie stage (docs/RECOMP_NOTES.md, "Movies").
#include "eyetoy_port.h"
#include "bozo/ee/dispatcher.h"
#include "bozo/runtime.h"
#include <cstdio>
#include <string>

namespace eyetoy
{
    namespace
    {
        uint8_t *g_ram = nullptr;

        std::string guestString(uint32_t address)
        {
            std::string s;
            for (uint32_t a = address & 0x1FFFFFFu; a < 0x2000000u && s.size() < 256 && g_ram[a]; ++a)
                s += static_cast<char>(g_ram[a]);
            return s;
        }

        // MovieStart(name, ...) 0x31dba0: the stream opened and the decoder's threads started. Nothing to start.
        void movieStart(uint8_t *, R5900Context *ctx, Runtime *)
        {
            std::printf("[eyetoy:movie] %s: not decoded yet, ends at once\n", guestString(ctx->r[4].uw[0]).c_str());
            std::fflush(stdout);
            ctx->r[2].sd[0] = 1;
            ctx->pc = ctx->r[31].uw[0];
        }

        // MoviePlay() 0x31dcf0: 1 while the movie plays, else done.
        void moviePlay(uint8_t *, R5900Context *ctx, Runtime *)
        {
            ctx->r[2].sd[0] = 0;
            ctx->pc = ctx->r[31].uw[0];
        }

        // MovieQuit() 0x31ded0 (the player skipped it) and MovieEnd() 0x31dde0 (the decoder flushed and stopped).
        void movieStop(uint8_t *, R5900Context *ctx, Runtime *)
        {
            ctx->r[2].sd[0] = 0;
            ctx->pc = ctx->r[31].uw[0];
        }
    } // namespace

    void installMovie(Runtime &rt, bozo::port::Registry &r)
    {
        g_ram = rt.memory.ram();
        r.registerFunction(0x31dba0, movieStart); // MovieStart
        r.registerFunction(0x31dcf0, moviePlay);  // MoviePlay
        r.registerFunction(0x31ded0, movieStop);  // MovieQuit
        r.registerFunction(0x31dde0, movieStop);  // MovieEnd
    }
} // namespace eyetoy
