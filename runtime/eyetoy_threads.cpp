// EyeToy: Play's idle loop. WorldManager's loading thread (LoadingThreadFunc 0x13bbb0) waits for a world to load by
// polling: while the pending world (the byte at gp-0x7d34) is -1 it calls RotateThreadReadyQueue(20) and looks again.
// On the console that loop only fills the EE's idle time. Here each pass is a kernel call, and with nothing else to
// run the scheduler goes round it until the next event: about 100,000 passes a frame in the hub, a third of the run's
// time in the kernel's scheduling (tools/sample_profile.py).
//
// RotateThreadReadyQueue 0x10b0d0 is answered here as the kernel answers it (bozo::port::rotateReadyQueue, then the
// switch the kernel wants, as TMB_Recomp's runtime/tmb_overrides.cpp does). When the loading thread's poll finds
// nothing pending and no other thread is ready, only an event (an interrupt and the handlers it wakes) can end its
// wait: the EE clock goes to the next event at once, as the dispatcher idles when every thread waits.
// EYETOY_IDLE_LOOP=1: the loop as it is (comparison).
#include "eyetoy_port.h"
#include "bozo/ee/dispatcher.h"
#include "bozo/ee/kernel.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace eyetoy
{
    namespace
    {
        constexpr uint32_t kLoaderPoll = 0x13bbc8u; // LoadingThreadFunc's return from RotateThreadReadyQueue: the poll

        struct
        {
            uint64_t passes = 0, skips = 0, cycles = 0;
        } g_idle;

        bool otherThreadReady(Runtime *rt)
        {
            auto &k = bozo::port::kernel(rt);
            for (const auto &[id, t] : k.threads())
                if (id != k.running() && t && t->state == bozo::ee::ThreadState::Ready)
                    return true;
            return false;
        }

        // RotateThreadReadyQueue(priority) 0x10b0d0.
        void rotateThreadReadyQueue(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t ra = ctx->r[31].uw[0];
            ctx->pc = ra;
            ctx->r[2].sd[0] = static_cast<int32_t>(bozo::port::rotateReadyQueue(rt, ctx->r[4].uw[0]));
            if (bozo::port::transfer(rt, ctx) || ra != kLoaderPoll)
                return;
            static const bool skip = std::getenv("EYETOY_IDLE_LOOP") == nullptr;
            const uint32_t gp = ctx->r[28].uw[0];
            ++g_idle.passes;
            if (!skip || static_cast<int8_t>(rdram[(gp - 0x7d34u) & 0x1FFFFFFu]) != -1 || otherThreadReady(rt))
                return;
            const uint64_t now = bozo::port::now(rt), next = bozo::port::kernel(rt).nextEvent();
            if (next > now && next != ~0ull)
            {
                bozo::port::accountCycles(rt, ctx, next - now);
                ++g_idle.skips;
                g_idle.cycles += next - now;
            }
        }
    } // namespace

    // EYETOY_TRACE_IDLE=1: every 300 frames, the loading thread's polls and the clock moved to the next event.
    void traceIdle(uint64_t frame)
    {
        static const bool on = std::getenv("EYETOY_TRACE_IDLE") != nullptr;
        if (!on || frame % 300 != 0)
            return;
        std::printf("[eyetoy:idle] frame %llu: %llu polls, %llu to the next event (%llu cycles)\n",
                    static_cast<unsigned long long>(frame), static_cast<unsigned long long>(g_idle.passes),
                    static_cast<unsigned long long>(g_idle.skips), static_cast<unsigned long long>(g_idle.cycles));
        g_idle = {};
    }

    void installThreads(bozo::port::Registry &r)
    {
        r.registerFunction(0x10b0d0, rotateThreadReadyQueue); // RotateThreadReadyQueue
    }
} // namespace eyetoy
