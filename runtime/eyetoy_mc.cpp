// sceMcMkdir 0x11bdb0, answered by the port: libmc answers -4 when the directory already exists, and EyeToy's memory
// card screen counts on it. HubMemoryCardScreen::Update's MCS_CREATE_DIR step goes on to MCS_CREATE_FILE when the result
// is 0 or -4; anything else is MCS_CREATE_FAILED_REQ, "Save failed. Do you wish to retry?". BozoEngine 0.7.5's
// sceMcMkdir answers -8 for an existing entry, so every save over an existing progress file failed (the first save
// makes the directory; the next one finds it). The rest is the engine's answer as it is (runtime/libs/mc.cpp): the
// path resolved against the port's current directory, the parent required, the result handed over by sceMcSync.
#include "eyetoy_port.h"
#include "bozo/libs/libraries.h"
#include <algorithm>
#include <string>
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
    } // namespace

    void installMemoryCards(bozo::port::Registry &r)
    {
        r.registerFunction(0x11bdb0, mcMkdir); // sceMcMkdir
    }
} // namespace eyetoy
