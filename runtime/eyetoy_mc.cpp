// sceMcMkdir 0x11bdb0, answered by the port: libmc answers -4 when the directory already exists, and EyeToy's memory
// card screen counts on it. HubMemoryCardScreen::Update's MCS_CREATE_DIR step goes on to MCS_CREATE_FILE when the result
// is 0 or -4; anything else is MCS_CREATE_FAILED_REQ, "Save failed. Do you wish to retry?". BozoEngine 0.7.5's
// sceMcMkdir answers -8 for an existing entry, so every save over an existing progress file failed (the first save
// makes the directory; the next one finds it). The rest is the engine's answer as it is (runtime/libs/mc.cpp): the
// path resolved against the port's current directory, the parent required, the result handed over by sceMcSync.
#include "eyetoy_port.h"
#include "bozo/libs/guest.h"
#include "bozo/libs/libraries.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace eyetoy
{
    namespace
    {
        constexpr int32_t kFnMkdir = 0xB;          // libmc's function number, as sceMcSync reports it
        constexpr uint16_t kAttrDirectory = 0x80a3; // the engine's attributes for a directory

        std::string guestString(const uint8_t *rdram, uint32_t address)
        {
            std::string s;
            for (uint32_t a = address & 0x1FFFFFFu; rdram[a] != 0 && s.size() < 1024; a = (a + 1) & 0x1FFFFFFu)
                s.push_back(static_cast<char>(rdram[a]));
            return s;
        }

        // The card path of `path` for `port`, as the engine resolves it: relative to the current directory unless it
        // starts with '/', "." and ".." folded, no leading or trailing slash.
        std::string resolve(const bozo::libs::McState &state, int port, std::string input)
        {
            std::replace(input.begin(), input.end(), '\\', '/');
            const bool absolute = !input.empty() && input.front() == '/';
            if (!absolute && port >= 0 && port < 2 && !state.currentDirectory[port].empty())
                input = state.currentDirectory[port] + "/" + input;
            std::vector<std::string> parts;
            for (size_t at = 0; at < input.size();)
            {
                const size_t end = input.find('/', at);
                const std::string part = input.substr(at, end == std::string::npos ? end : end - at);
                if (part == "..")
                {
                    if (!parts.empty())
                        parts.pop_back();
                }
                else if (!part.empty() && part != ".")
                    parts.push_back(part);
                if (end == std::string::npos)
                    break;
                at = end + 1;
            }
            std::string out;
            for (const auto &part : parts)
                out += (out.empty() ? "" : "/") + part;
            return out;
        }

        // sceMcMkdir(port, slot, name) 0x11bdb0: 0, -4 when the parent is missing or the entry exists.
        void mcMkdir(uint8_t *rdram, R5900Context *ctx, Runtime *)
        {
            ctx->pc = ctx->r[31].uw[0];
            ctx->r[2].sd[0] = 0;
            bozo::libs::Libraries *l = libraries();
            if (!l)
                return;
            bozo::libs::McState &mc = l->mc;
            const int port = static_cast<int>(ctx->r[4].sw[0]);
            const uint32_t slot = ctx->r[5].uw[0];
            int32_t r = -4;
            if (port >= 0 && port <= 1 && slot < 32 && (mc.slotMask & (1u << slot)))
            {
                if (!mc.formatted)
                {
                    for (int p = 0; p < 2; ++p)
                        mc.cards[static_cast<size_t>(p)].format(
                            mc.hostDirectory.empty() ? std::string() : mc.hostDirectory + "/mc" + std::to_string(p),
                            mc.date);
                    mc.formatted = true;
                }
                bozo::libs::McCard &card = mc.card(port);
                const std::string name = resolve(mc, port, guestString(rdram, ctx->r[6].uw[0]));
                const size_t slash = name.rfind('/');
                const std::string parent = slash == std::string::npos ? std::string() : name.substr(0, slash);
                if (!name.empty() && !card.exists(name) && (parent.empty() || card.exists(parent)))
                {
                    bozo::libs::McCard::Entry &e = card.create(name, true, mc.date);
                    e.attributes = kAttrDirectory;
                    card.changed(name);
                    r = 0;
                }
            }
            mc.pending = true;
            mc.function = kFnMkdir;
            mc.result = r;
        }

        // EYETOY_TRACE_MC=1: the card calls the game makes, logged with their arguments and results (the engine's
        // answers, called as they are). Its address, its name, which argument is a path (-1: none).
        struct Traced
        {
            uint32_t address;
            const char *name;
            int path;
        };
        constexpr Traced kTraced[] = {
            {0x11bc88, "sceMcOpen", 2},   {0x11bde8, "sceMcClose", -1}, {0x11c120, "sceMcWrite", -1},
            {0x11c008, "sceMcRead", -1},  {0x11c800, "sceMcChdir", 2},  {0x11cbe0, "sceMcSetFileInfo", 2},
            {0x11ca10, "sceMcDelete", 2}, {0x11c630, "sceMcGetDir", 2}, {0x11cda8, "sceMcRename", 2},
        };
        bozo::libs::Handler g_traced[std::size(kTraced)] = {};

        template <size_t I> void traced(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t a[4] = {ctx->r[4].uw[0], ctx->r[5].uw[0], ctx->r[6].uw[0], ctx->r[7].uw[0]};
            const std::string path = kTraced[I].path >= 0 ? guestString(rdram, a[kTraced[I].path]) : std::string();
            const uint32_t ra = ctx->r[31].uw[0];
            ctx->pc = ra;
            bozo::libs::Libraries *l = libraries();
            if (!l || !g_traced[I] || !rt)
                return;
            bozo::libs::Guest g(*rt, ctx);
            g_traced[I](*l, g);
            std::printf("[eyetoy:mc] %s(%x, %x, %x, %x)%s%s%s -> %d, result %d (ra %x)\n", kTraced[I].name, a[0], a[1],
                        a[2], a[3], path.empty() ? "" : " \"", path.c_str(), path.empty() ? "" : "\"",
                        ctx->r[2].sw[0], l->mc.result, ra);
        }

        template <size_t... I> void registerTraced(bozo::port::Registry &r, std::index_sequence<I...>)
        {
            (r.registerFunction(kTraced[I].address, traced<I>), ...);
        }
    } // namespace

    void installMemoryCards(bozo::port::Registry &r)
    {
        r.registerFunction(0x11bdb0, mcMkdir); // sceMcMkdir
        if (!std::getenv("EYETOY_TRACE_MC"))
            return;
        std::vector<bozo::libs::Function> engine;
        bozo::libs::addMc(engine);
        for (size_t i = 0; i < std::size(kTraced); ++i)
            for (const auto &f : engine)
                if (std::strcmp(f.name, kTraced[i].name) == 0)
                    g_traced[i] = f.handler;
        registerTraced(r, std::make_index_sequence<std::size(kTraced)>{});
    }
} // namespace eyetoy
