// EyeToy: Play's drawing, native. The game's renderer (Renderer, DisplayList, DmaSync: all named in the executable)
// builds DMA chains for VIF1/VU1 and the GIF; the port answers them at the game's own functions, with no GS, VU1, VIF or
// GIF modelled (docs/RECOMP_NOTES.md, "Drawing"). Work in progress: the first answers the boot needs.
//
// DmaSync (0x1253c0 KickDMA, 0x125080 DmaInterruptHandler, 0x125380 Sync, 0x125540 Continue, 0x1254d0 Terminate):
// a frame is two source chains started together, VIF1's (a0) and the GIF's (a1). Each chain is cut into steps by end
// tags: each step's end tag is a sync packet, the quadword after it holding "Carry On" or "Finished" (written by
// Continue / Terminate). On the PS2 the interrupt handler waits for both channels to stop, reads TADR + 0x10, then
// restarts both at TADR + 0x20 on "Carry On", or marks the frame done on "Finished"
// (0x3c3f9d = 1, 0x3c3f9c = 0), which Sync spins on. The two paths so draw in lockstep, step by step.
//
// Natively, KickDMA reads both chains (Chain below) into their steps and the frame is done when it returns: nothing is
// written to a DMA register and no interrupt is raised. The steps are what the native renderer draws from (next).
#include "eyetoy_port.h"
#include "bozo/ee/dispatcher.h"
#include "bozo/runtime.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace eyetoy
{
    namespace
    {
        uint8_t *g_ram = nullptr, *g_spr = nullptr;
        uint64_t g_frames = 0;

        bool trace() { static const bool on = std::getenv("EYETOY_TRACE_DMA") != nullptr; return on; }

        // A guest address as DMA reads it: RAM, or the scratchpad (bit 31 of a tag's address, or 0x70000000).
        const uint8_t *at(uint32_t a)
        {
            if ((a & 0x80000000u) || (a & 0xF0000000u) == 0x70000000u)
                return g_spr + (a & 0x3FF0u);
            return g_ram + (a & 0x1FFFFF0u);
        }

        constexpr uint64_t kCarryOn = 0x6e4f207972726143ull; // "Carry On"
        constexpr uint64_t kFinished = 0x64656873696e6946ull; // "Finished"

        // A step of a chain: its payloads (address, quadwords) in transfer order.
        struct Piece
        {
            uint32_t address, quadwords;
        };
        using Step = std::vector<Piece>;

        struct Chain
        {
            std::vector<Step> steps;
            bool finished = false; // ended on a "Finished" sync packet
            const char *error = nullptr;
        };

        // Reads a source chain from `tadr` (the DMAC's chain mode: refe cnt next ref refs call ret end, a two-deep call
        // stack) up to its "Finished" sync packet.
        Chain readChain(uint32_t tadr, bool dump = false)
        {
            Chain c;
            c.steps.emplace_back();
            uint32_t stack[2] = {}, depth = 0;
            for (int guard = 0; guard < 1 << 20; ++guard)
            {
                uint64_t lo, hi;
                std::memcpy(&lo, at(tadr), 8);
                std::memcpy(&hi, at(tadr) + 8, 8);
                const uint32_t qwc = static_cast<uint32_t>(lo & 0xFFFFu), id = static_cast<uint32_t>(lo >> 28) & 7u;
                const bool irq = (lo >> 31) & 1u;
                const uint32_t addr = static_cast<uint32_t>(lo >> 32);
                (void)hi;
                if (dump)
                    std::printf("[eyetoy:dma]   %08x: id %u qwc %u irq %d addr %08x | %08x %08x | next qw %016llx\n", tadr, id, qwc,
                                irq, addr, static_cast<uint32_t>(hi), static_cast<uint32_t>(hi >> 32),
                                static_cast<unsigned long long>([&] { uint64_t w; std::memcpy(&w, at(tadr + 16), 8); return w; }()));
                const uint32_t after = tadr + 16 + qwc * 16;
                uint32_t data = tadr + 16, next = after;
                bool end = false;
                switch (id)
                {
                case 0: data = addr; end = true; break;           // refe
                case 1: break;                                    // cnt
                case 2: next = addr; break;                       // next
                case 3: case 4: data = addr; next = tadr + 16; break; // ref, refs
                case 5:                                           // call
                    if (depth == 2) { c.error = "call stack overflow"; return c; }
                    stack[depth++] = after;
                    next = addr;
                    break;
                case 6:                                           // ret
                    if (depth) next = stack[--depth]; else end = true;
                    break;
                case 7: end = true; break;                        // end
                }
                if (qwc)
                    c.steps.back().push_back(Piece{data, qwc});
                if (end || irq)
                {
                    // The channel stops here; the sync packet Continue / Terminate wrote is the tag that stopped it and
                    // the quadword after it (the handler reads TADR + 0x10 and restarts at TADR + 0x20).
                    uint64_t word;
                    std::memcpy(&word, at(tadr + 16), 8);
                    if (word == kFinished)
                    {
                        c.finished = true;
                        return c;
                    }
                    if (word != kCarryOn)
                    {
                        c.error = "a step ends without a sync packet";
                        return c;
                    }
                    c.steps.emplace_back();
                    tadr += 0x20;
                    depth = 0;
                    continue;
                }
                tadr = next;
            }
            c.error = "the chain does not end";
            return c;
        }

        uint32_t quadwords(const Chain &c)
        {
            uint32_t n = 0;
            for (const Step &s : c.steps)
                for (const Piece &p : s)
                    n += p.quadwords;
            return n;
        }

        // DmaSync::KickDMA(vif1Chain, gifChain) 0x1253c0.
        void kickDma(uint8_t *, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t vif = ctx->r[4].uw[0], gif = ctx->r[5].uw[0];
            // EYETOY_DUMP_DMA_FRAME=n: that frame's tags (with EYETOY_TRACE_DMA, the first frame's too).
            static const uint64_t dumpFrame = [] { const char *v = std::getenv("EYETOY_DUMP_DMA_FRAME"); return v ? std::strtoull(v, nullptr, 0) : 0ull; }();
            const bool dump = (trace() && g_frames == 0) || (dumpFrame && g_frames + 1 == dumpFrame);
            if (dump)
                std::printf("[eyetoy:dma] frame %llu's VIF1 chain:\n", static_cast<unsigned long long>(g_frames + 1));
            const Chain v = readChain(vif, dump);
            if (dump)
                std::printf("[eyetoy:dma] frame %llu's GIF chain:\n", static_cast<unsigned long long>(g_frames + 1));
            const Chain g = readChain(gif, dump);
            ++g_frames;
            if (v.error || g.error || v.steps.size() != g.steps.size())
                std::fprintf(stderr, "[eyetoy:dma] frame %llu: VIF1 %08x (%s), GIF %08x (%s), %zu / %zu steps\n",
                             static_cast<unsigned long long>(g_frames), vif, v.error ? v.error : "ok", gif,
                             g.error ? g.error : "ok", v.steps.size(), g.steps.size());
            else if (trace() && (g_frames <= 4 || g_frames % 60 == 0))
                std::printf("[eyetoy:dma] frame %llu: %zu steps, VIF1 %u quadwords, GIF %u quadwords\n",
                            static_cast<unsigned long long>(g_frames), v.steps.size(), quadwords(v), quadwords(g));
            // The frame is done (what the handler does on "Finished"): Sync returns at once.
            g_ram[0x3c3f9c] = 0; // DmaSync::g_DMAData: a transfer is running
            g_ram[0x3c3f9d] = 1; // the transfer is done
            ctx->pc = ctx->r[31].uw[0];
            // A frame of the game's is drawn: the host's frame (pacing, the watchdog, the run's frame count).
            traceThreads(rt, g_frames);
            bozo::port::frameEnd(rt, ctx);
        }

        // DmaSync::Sync_Vu1_Gif_GS() 0x124fc0: spins until VU1 is idle (VPU-STAT bit 8, cfc2 $29), the GIF's paths are
        // idle (GIF_STAT & 0x1f000fc0) and the GS's FIFO is empty (CSR bits 14-15), counting the spins at 0x3c3f70..78.
        // No VU1, GIF or GS is modelled: a transfer the game starts is complete for the native renderer as it is
        // started, so there is nothing to wait for.
        void syncVu1GifGs(uint8_t *, R5900Context *ctx, Runtime *)
        {
            ctx->pc = ctx->r[31].uw[0];
        }
    } // namespace

    void installRender(Runtime &rt, bozo::port::Registry &r)
    {
        g_ram = rt.memory.ram();
        g_spr = rt.memory.scratchpad();
        r.registerFunction(0x124fc0, syncVu1GifGs); // DmaSync::Sync_Vu1_Gif_GS
        r.registerFunction(0x1253c0, kickDma);      // DmaSync::KickDMA
    }
} // namespace eyetoy
