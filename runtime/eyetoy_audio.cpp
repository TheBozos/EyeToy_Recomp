// EyeToy: Play's IOP modules: Sony's LIBSD and SDRDRV and MSTR61D.IRX ("multi_streamer", the game's sound and streaming
// driver), statically compiled from the player's disc (tools/eyetoy_bozo_audio.py) and run by BozoEngine's native IRX
// host. The game reaches them through SIF RPC (SDRDRV's 0x80000701, MSTR61D's 0x12345, bound by SOUND_InitIOP 0x175530)
// as on the console's IOP; nothing is interpreted and no IOP, SPU2 or USB is modelled. The other modules are answered
// at their EE APIs (pads, memory cards: the engine; WADLINK: runtime/eyetoy_wad.cpp). From Amplitude_Recomp's
// runtime/amp_audio.cpp.
#include "eyetoy_audio_modules.h"
#include "eyetoy_port.h"
#include "eyetoy_gs.h"
#include "eyetoy_vu1.h"
#include "bozo/state.h"
#include "bozo/audio/mixer.h"
#include "bozo/libs/cd.h"
#include "bozo/libs/guest.h"
#include "bozo/libs/libraries.h"
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace eyetoy
{
    namespace
    {
        std::unique_ptr<bozo::native::irx::CompiledLibraries> sound;
        bozo::libs::Libraries *g_libraries = nullptr;
        // EYETOY_TRACE_RPC=1: the RPC calls by service and command, every 250 frames (each server wrapped once, when the
        // trace first sees it: the modules register theirs as the game loads them).
        std::map<std::pair<uint32_t, uint32_t>, uint64_t> g_rpcCalls;
        std::set<uint32_t> g_wrapped;
        void wrapServers()
        {
            for (auto &[service, handler] : g_libraries->sif.servers)
                if (g_wrapped.insert(service).second)
                    handler = [service, inner = handler](bozo::libs::Libraries &l, bozo::libs::Guest &g,
                                                         const bozo::libs::NativeRpcRequest &r) {
                        ++g_rpcCalls[{service, r.command}];
                        inner(l, g, r);
                    };
        }
    } // namespace

    void traceRpc(uint64_t frame)
    {
        static const bool rpc = std::getenv("EYETOY_TRACE_RPC") != nullptr;
        if (!rpc || !g_libraries)
            return;
        wrapServers();
        if (frame % 250 == 0 && !g_rpcCalls.empty())
        {
            std::printf("[eyetoy:rpc] frame %llu:", (unsigned long long)frame);
            for (const auto &[key, count] : g_rpcCalls)
                std::printf(" %x/%x=%llu", key.first, key.second, (unsigned long long)count);
            std::printf("\n");
            g_rpcCalls.clear();
        }
    }

    void installAudio(bozo::libs::Libraries &libraries)
    {
        sound = std::make_unique<bozo::native::irx::CompiledLibraries>(libraries, kEyetoyAudioHeapStart);
        g_libraries = &libraries;
        addEyetoyAudioImages(*sound);
        // MSTR61D reads its streams from the disc through cdvdman: the engine's synchronous native disc backend.
        sound->useNativeDiscFiles();
        // SOUND_GetFileInfo(id, name) 0x584d4, MSTR61D's: a stream's file as 0x628cc its first sector, 0x628d0 its
        // size, 0x628d4 1 when read from the disc by sector (cdvdman's sceCdRead) or 0 through ioman, 0x628d8 the id
        // (16 bits); returns 0 when found, else -1. The game names its sounds "wadlink0:..\data\...": files inside
        // DATA.WAD, which WADLINK.IRX served through ioman on the console. Here they are DATA.WAD's sectors on the disc,
        // read by sector; "cdrom0:" names are the disc's own files (the routine's own sceCdSearchFile path).
        sound->bindNative(0x584d4, [](bozo::native::irx::Env &e) {
            e.w32(0x628d8u, e.cpu.gpr[4] & 0xffffu);
            e.w32(0x628d0u, 0);
            std::string name;
            for (uint32_t a = e.cpu.gpr[5]; name.size() < 256; ++a)
            {
                const char c = static_cast<char>(e.r8(a));
                if (!c)
                    break;
                name += c;
            }
            uint32_t lbn = 0, bytes = 0;
            bool found = false;
            auto lower = name;
            for (char &c : lower)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (lower.rfind("wadlink0:", 0) == 0)
                found = locateWadFile(*g_libraries, name, lbn, bytes);
            else if (lower.rfind("cdrom0:", 0) == 0)
            {
                std::string path = name.substr(7);
                if (path.find(';') == std::string::npos)
                    path += ";1";
                std::string err;
                auto &disc = g_libraries->cd.disc;
                found = (disc.isOpen() || disc.open(g_libraries->cd.imagePath, err)) && disc.findFile(path, lbn, bytes);
            }
            if (found)
            {
                e.w32(0x628ccu, lbn);
                e.w32(0x628d0u, bytes);
                e.w32(0x628d4u, 1);
                // Read by sector, MSTR61D learns that a read is done from cdvdman's callback: its CD set-up (0x593f8,
                // a command the game sends only for discs it streams from directly) registers 0x4ef20, the notifier
                // its ioman reads call themselves, with sceCdCallback. The game's files came through WADLINK's ioman
                // device and never needed it, so it is registered here, as that set-up does (its import stub 0x4d268).
                const uint32_t ra = e.cpu.gpr[31], a0 = e.cpu.gpr[4];
                e.cpu.gpr[4] = 0x4ef20u;
                e.cpu.gpr[31] = 0x584d4u;
                e.call(0x4d268u, 0x584d4u);
                e.cpu.gpr[31] = ra;
                e.cpu.gpr[4] = a0;
            }
            else
                std::fprintf(stderr, "[eyetoy:sound] SOUND_GetFileInfo: no file %s\n", name.c_str());
            if (std::getenv("EYETOY_TRACE_SOUND_FILES"))
                std::printf("[eyetoy:sound] %s: sector %u, %u bytes\n", name.c_str(), lbn, bytes);
            e.cpu.gpr[2] = found ? 0u : 0xffffffffu;
            e.cpu.pc = e.cpu.gpr[31];
        });
        // SOUND_StoreHOST0FileName(id, name) 0x58674, MSTR61D's: the name of a file registered by SOUND_SetFileInfo
        // (0x58830; the table of 0xa4-byte entries at *(0x6b5a4), *(0x628bc) of them: +0 the id, +0x14 the first
        // sector, +0x18 1 when read by sector, +0x1c the name). The streamed music (Sound::Stream::Allocate 0x142d90)
        // is registered with no sector, to be read through ioman by its name, "wadlink0:..\data\hub\sounds/Hub_Music.MIB":
        // WADLINK.IRX's device on the console. As in SOUND_GetFileInfo above, a wadlink0: name is DATA.WAD's sectors on
        // the disc: the entry is set to read them by sector. Otherwise the routine's own work: the name is kept.
        sound->bindNative(0x58674, [](bozo::native::irx::Env &e) {
            const uint32_t id = e.cpu.gpr[4], table = e.r32(0x6b5a4u), count = e.r32(0x628bcu);
            std::string name;
            for (uint32_t a = e.cpu.gpr[5]; name.size() < 256; ++a)
            {
                const char c = static_cast<char>(e.r8(a));
                if (!c)
                    break;
                name += c;
            }
            uint32_t entry = 0;
            for (uint32_t i = 0; i < count && !entry; ++i)
                if (e.r32(table + i * 0xa4u) == id)
                    entry = table + i * 0xa4u;
            if (!entry)
                std::fprintf(stderr, "[eyetoy:sound] SOUND_StoreHOST0FileName: no file id %x (%s)\n", id, name.c_str());
            else if (e.r8(entry + 0x1c) != 0 || name.size() >= 0x80)
                std::fprintf(stderr, "[eyetoy:sound] SOUND_StoreHOST0FileName: id %x refused (%s)\n", id, name.c_str());
            else
            {
                for (uint32_t k = 0; k <= name.size(); ++k)
                    e.w8(entry + 0x1c + k, k < name.size() ? static_cast<uint8_t>(name[k]) : 0);
                auto lower = name;
                for (char &c : lower)
                    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                uint32_t lbn = 0, bytes = 0;
                if (lower.rfind("wadlink0:", 0) == 0 && locateWadFile(*g_libraries, name, lbn, bytes))
                {
                    e.w32(entry + 0x14, lbn);
                    e.w32(entry + 0x18, 1);
                    e.w32(0x62930u, 1); // as SOUND_SetFileInfo does for a file read by sector
                }
                if (std::getenv("EYETOY_TRACE_SOUND_FILES"))
                    std::printf("[eyetoy:sound] stream file %x %s: sector %u, %u bytes\n", id, name.c_str(), lbn, bytes);
            }
            e.cpu.pc = e.cpu.gpr[31];
        });
        libraries.audioProvider = [](uint64_t cycle) { return sound->advanceTo(cycle); };
        libraries.sif.transfer = [](uint32_t address, const uint8_t *bytes, uint32_t count)
        { sound->writeBuffer(address, bytes, count); };
        libraries.sif.allocateBuffer = [](uint32_t bytes) { return sound->allocateBuffer(bytes); };
        libraries.sif.freeBuffer = [](uint32_t address) { return sound->freeBuffer(address); };
        libraries.sif.resetProvider = [] { sound->reset(); };
        libraries.sif.moduleLoaderWithArguments = [](const std::string &path, const std::vector<std::string> &arguments)
        {
            auto name = path.substr(path.find_last_of("/\\:") + 1);
            if (const auto version = name.find(';'); version != std::string::npos)
                name.resize(version);
            for (char &c : name)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            static const bool trace = std::getenv("EYETOY_TRACE_MODULES") != nullptr;
            if (trace)
                std::printf("[eyetoy:iop] load %s\n", path.c_str());
            // Answered at their EE APIs: the engine's pad and memory-card libraries; WADLINK by the port's server.
            if (name == "SIO2MAN.IRX" || name == "PADMAN.IRX" || name == "MCMAN.IRX" || name == "MCSERV.IRX")
                return 1;
            // WADLINK's server appears as the module loads, as on the console (an IOP reboot clears the servers).
            if (name == "WADLINK.IRX")
            {
                installWad(*g_libraries);
                return 1;
            }
            // The camera (USBD, the OV519 driver): to be answered natively at the game's video library (no USB is
            // modelled; docs/RECOMP_NOTES.md, "The camera"). Until then nothing runs for them.
            if (name == "USBD.IRX" || name == "OV519.IRX" || name == "OV511.IRX")
                return 1;
            if (name == "LIBSD.IRX" || name == "SDRDRV.IRX" || name == "MSTR61D.IRX")
                return sound->startImage(name + ";1", arguments);
            std::printf("[eyetoy:iop] module load not answered: %s\n", path.c_str());
            return -1;
        };
    }

    // Save states (after Amplitude_Recomp's amp_audio.cpp): the compiled sound modules (their memory, threads and the
    // mixer), then the port's own state, nested. Without them a state loaded mid-game left MSTR61D where boot left it:
    // a load at frame 3,200 stalled at 3,431 in SOUND_EndCommand. A state written without the port's part is refused.
    void installState(bozo::state::Sections &sections)
    {
        sections.add({"eyetoy",
                      [](bozo::state::Archive &a)
                      {
                          sound->serialize(a);
                          if (a.loading() && a.sectionLeft() == 0)
                              throw bozo::state::Error("save state: written by an older build, without the port's "
                                                       "state; it cannot run on (save it again with this build)");
                          a.begin("port");
                          vu1::serialize(a);
                          gs::serialize(a);
                          serializeWad(a);
                          serializeRender(a);
                          a.end();
                      },
                      [] { return sound ? sound->unsaveable() : std::string(); }});
    }
} // namespace eyetoy
