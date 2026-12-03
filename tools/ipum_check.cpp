// ipum_check FRAMES.y4m OUTDIR: checks runtime/eyetoy_ipum.cpp. For each picture of a 4:2:0 YUV4MPEG2 file (sizes
// multiples of 16) and several stream sizes: encodes it, decodes it here, and writes the same macroblocks as an MPEG-1
// elementary stream (OUTDIR/N_S.m1v) with the decoded picture beside it (OUTDIR/N_S.yuv), for tools/ipum_check.py to
// decode with FFmpeg and compare. Prints each stream's size, scale and PSNR against the source.
//   g++ -std=c++17 -O2 -Iruntime tools/ipum_check.cpp runtime/eyetoy_ipum.cpp -o ipum_check
#include "eyetoy_ipum.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

int main(int argc, char **argv)
{
    if (argc != 3)
    {
        std::fprintf(stderr, "usage: ipum_check FRAMES.y4m OUTDIR\n");
        return 2;
    }
    FILE *f = std::fopen(argv[1], "rb");
    if (!f)
        return 1;
    char header[256] = {};
    if (!std::fgets(header, sizeof header, f))
        return 1;
    int w = 0, h = 0;
    for (char *t = std::strtok(header, " \n"); t; t = std::strtok(nullptr, " \n"))
    {
        if (t[0] == 'W')
            w = std::atoi(t + 1);
        if (t[0] == 'H')
            h = std::atoi(t + 1);
    }
    if (w % 16 || h % 16 || !w || !h)
        return 1;
    const size_t ySize = size_t(w) * h, cSize = ySize / 4;
    std::vector<uint8_t> frame(ySize + 2 * cSize);
    char line[64];
    int n = 0, bad = 0;
    while (std::fgets(line, sizeof line, f) && std::fread(frame.data(), 1, frame.size(), f) == frame.size())
    {
        eyetoy::ipum::Picture src;
        src.resize(w, h);
        std::memcpy(src.y.data(), frame.data(), ySize);
        std::memcpy(src.cb.data(), frame.data() + ySize, cSize);
        std::memcpy(src.cr.data(), frame.data() + ySize + cSize, cSize);
        for (size_t target : {size_t(100000), size_t(8000), size_t(2600), size_t(1200), size_t(1)})
        {
            int scale = 0;
            const std::vector<uint8_t> stream = eyetoy::ipum::encode(src, target, &scale);
            eyetoy::ipum::Picture out;
            out.resize(w, h);
            const bool ok = eyetoy::ipum::decode(stream.data(), stream.size(), out);
            double se = 0;
            for (size_t i = 0; i < ySize; ++i)
                se += double(int(out.y[i]) - int(src.y[i])) * (int(out.y[i]) - int(src.y[i]));
            const double psnr = 10 * std::log10(255.0 * 255.0 / std::max(se / double(ySize), 1e-9));
            std::printf("picture %d target %zu: %zu bytes, scale %d, decoded %s, Y PSNR %.1f dB\n", n, target,
                        stream.size(), scale, ok ? "yes" : "NO", psnr);
            bad += !ok;
            const std::string base = std::string(argv[2]) + "/" + std::to_string(n) + "_" + std::to_string(scale);
            const std::vector<uint8_t> es = eyetoy::ipum::toMpeg1(stream, w, h);
            FILE *o = std::fopen((base + ".m1v").c_str(), "wb");
            std::fwrite(es.data(), 1, es.size(), o);
            std::fclose(o);
            o = std::fopen((base + ".yuv").c_str(), "wb");
            std::fwrite(out.y.data(), 1, ySize, o);
            std::fwrite(out.cb.data(), 1, cSize, o);
            std::fwrite(out.cr.data(), 1, cSize, o);
            std::fclose(o);
        }
        ++n;
    }
    std::fclose(f);
    return bad ? 1 : 0;
}
