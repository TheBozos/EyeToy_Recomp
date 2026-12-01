// EyeToy: Play's IOP modules: Sony's LIBSD and SDRDRV and MSTR61D.IRX ("multi_streamer", the game's sound and streaming
// driver), statically compiled from the player's disc (tools/eyetoy_bozo_audio.py) and run by BozoEngine's native IRX
// host. The game reaches them through SIF RPC (SDRDRV's 0x80000701, MSTR61D's 0x12345, bound by SOUND_InitIOP 0x175530)
// as on the console's IOP; nothing is interpreted and no IOP, SPU2 or USB is modelled. The other modules are answered
// at their EE APIs (pads, memory cards: the engine; WADLINK: runtime/eyetoy_wad.cpp). From Amplitude_Recomp's
// runtime/amp_audio.cpp.
#include "eyetoy_audio_modules.h"
#include "eyetoy_port.h"
#include "bozo/audio/mixer.h"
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
} // namespace eyetoy
