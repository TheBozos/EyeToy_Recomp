// ov519_check [WIDTH HEIGHT FPS [SECONDS]]: opens the EyeToy through WinUSB (runtime/eyetoy_ov519.cpp) and prints what
// came: frames, their sizes, the packets' header and flags byte, and whether runtime/eyetoy_ipum.cpp decodes them (the
// picture's mean brightness). It never writes a picture: only numbers leave the camera.
//   g++ -std=c++17 -O2 -Iruntime tools/ov519_check.cpp runtime/eyetoy_ov519.cpp runtime/eyetoy_winusb_setup.cpp
//       runtime/eyetoy_ipum.cpp -lwinusb -lsetupapi -lnewdev -lshell32 -o ov519_check.exe
#include "eyetoy_ipum.h"
#include "eyetoy_ov519.h"
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char **argv)
{
    const int w = argc > 3 ? std::atoi(argv[1]) : 320, h = argc > 3 ? std::atoi(argv[2]) : 240;
    const int fps = argc > 3 ? std::atoi(argv[3]) : 60, seconds = argc > 4 ? std::atoi(argv[4]) : 3;
    std::string error;
    if (!eyetoy::ov519::open(w, h, fps, error))
    {
        std::printf("open failed: %s\n", error.c_str());
        return 1;
    }
    std::printf("open: %dx%d at %d fps\n", w, h, fps);
    std::vector<uint8_t> packet;
    eyetoy::ipum::Picture pic;
    pic.resize(w, h);
    int shown = 0, decoded = 0, failed = 0;
    size_t smallest = ~size_t(0), largest = 0;
    const DWORD end = GetTickCount() + seconds * 1000;
    while (GetTickCount() < end)
    {
        uint32_t seq = 0;
        if (!eyetoy::ov519::latestPacket(packet, nullptr, &seq))
        {
            Sleep(2);
            continue;
        }
        smallest = std::min(smallest, packet.size());
        largest = std::max(largest, packet.size());
        const bool ipum = packet.size() > 16 && std::memcmp(packet.data(), "ipum", 4) == 0;
        uint32_t len = 0;
        std::memcpy(&len, packet.data() + 4, 4);
        const bool ok = ipum && eyetoy::ipum::decode(packet.data() + 16, packet.size() - 16, pic);
        decoded += ok;
        failed += !ok;
        if (shown < 4 || (!ok && shown < 8))
        {
            ++shown;
            long sum = 0;
            for (uint8_t y : pic.y)
                sum += y;
            std::printf("frame %u: %zu bytes, magic %.4s, length field %u, +8 %02x%02x%02x%02x +c %02x%02x%02x%02x, "
                        "flags %02x, decoded %s, mean Y %ld\n",
                        seq, packet.size(), ipum ? "ipum" : "----", len, packet[8], packet[9], packet[10], packet[11],
                        packet[12], packet[13], packet[14], packet[15], packet.size() > 16 ? packet[16] : 0,
                        ok ? "yes" : "NO", ok ? sum / long(pic.y.size()) : -1);
            if (!ok)
            {
                const std::string why = eyetoy::ipum::lastFailure();
                std::printf("  %s\n", why.c_str());
                // The stream's bytes around the failure (a few bytes of compressed bits, no picture).
                const size_t at = why.find("bit ");
                const size_t bit = at == std::string::npos ? 0 : std::strtoull(why.c_str() + at + 4, nullptr, 10);
                const size_t byte = 16 + bit / 8;
                std::printf("  bytes from %zu (bit %zu of byte %zu is the failure):", byte - 12, bit % 8, byte);
                for (size_t i = byte - 12; i < byte + 12 && i < packet.size(); ++i)
                    std::printf("%s%02x", i == byte ? " [" : " ", packet[i]);
                std::printf("\n");
            }
        }
    }
    const auto s = eyetoy::ov519::stats();
    eyetoy::ov519::close();
    std::printf("packets %llu: empty %llu, not a multiple of 16 %llu, longest %llu; padding chunks %llu\n",
                (unsigned long long)s.packets, (unsigned long long)s.emptyPackets,
                (unsigned long long)s.unevenPackets, (unsigned long long)s.longestPacket,
                (unsigned long long)s.paddingChunks);
    std::printf("%llu frames whole (%.1f a second), %llu dropped, %llu bad packets; sizes %zu-%zu; decoded %d, failed %d\n",
                (unsigned long long)s.frames, s.frames / double(seconds), (unsigned long long)s.dropped,
                (unsigned long long)s.badPackets, smallest == ~size_t(0) ? 0 : smallest, largest, decoded, failed);
    return 0;
}
