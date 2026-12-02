// EyeToy: Play's VIF1 stream and VU1 programs, native (the user's choice for this port's renderer: docs/RECOMP_NOTES.md,
// "Drawing"). The VIF codes are read as data: UNPACK fills VU1's data memory as the game laid it out (STCYCL's fill,
// STMASK with STROW / STCOL, STMOD, BASE / OFFSET / TOPS double buffering, after Amplitude_Recomp's amp_vu1.cpp), MPG's
// microcode is kept only to know which program sits at an entry (a hash of the upload holding it). No microcode runs:
// each program the game starts has a native answer here that reads its batch where the microcode would, computes what
// it computes and hands the GIF packet it would kick to the GIF translator. A program not answered yet is counted.
#include "eyetoy_vu1.h"
#include "eyetoy_gs.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <utility>
#include <vector>

namespace eyetoy::vu1
{
    namespace
    {
        // ---- VIF1 and VU1's memories ---------------------------------------------------------------------------------
        struct Vif
        {
            uint32_t cl = 1, wl = 1, mode = 0, mask = 0, row[4] = {}, col[4] = {};
            uint32_t base = 0, offset = 0, tops = 0, top = 0, itops = 0, itop = 0;
            bool dbf = false;
        } g_vif;
        alignas(16) uint8_t g_mem[16384];
        uint32_t g_micro[4096];        // 2048 pairs: lower at even, upper at odd
        uint64_t g_imageOf[2048] = {}; // the upload each pair came from (a hash of its words)
        uint32_t g_tpc = 0;            // where an MSCNT goes on (the program's end, as answered)

        struct Start
        {
            uint64_t count = 0;
            bool answered = false;
        };
        std::map<std::pair<uint64_t, uint32_t>, Start> g_starts; // (image, entry pair)

        float *vec(uint32_t qw) { return reinterpret_cast<float *>(g_mem + 16 * (qw & 0x3FF)); }
        uint32_t *word(uint32_t qw) { return reinterpret_cast<uint32_t *>(g_mem + 16 * (qw & 0x3FF)); }

        uint32_t unpackBytes(uint32_t code)
        {
            const uint32_t cmd = (code >> 24) & 0x7F, vn = (cmd >> 2) & 3, vl = cmd & 3;
            uint32_t num = (code >> 16) & 0xFF;
            if (!num)
                num = 256;
            const uint32_t cl = std::max(g_vif.cl, 1u), wl = std::max(g_vif.wl, 1u);
            uint32_t reads = num;
            if (wl > cl)
                reads = (num / wl) * cl + std::min(num % wl, cl);
            const uint32_t bits = vl == 3 ? 16 : (32u >> vl) * (vn + 1);
            return ((reads * bits + 31) / 32) * 4;
        }

        void unpack(uint32_t code, const uint8_t *data)
        {
            Vif &f = g_vif;
            const uint32_t cmd = (code >> 24) & 0x7F, vn = (cmd >> 2) & 3, vl = cmd & 3, masked = (cmd >> 4) & 1;
            const bool usn = (code >> 14) & 1, flg = (code >> 15) & 1;
            uint32_t num = (code >> 16) & 0xFF;
            if (!num)
                num = 256;
            uint32_t addr = code & 0x3FF;
            if (flg)
                addr += f.tops;
            const uint32_t cl = std::max(f.cl, 1u), wl = std::max(f.wl, 1u);
            uint32_t bitPos = 0;
            auto take = [&](uint32_t bits) -> uint32_t {
                uint32_t v = 0;
                std::memcpy(&v, data + bitPos / 8, bits / 8 ? bits / 8 : 1);
                bitPos += bits;
                if (bits < 32)
                    v &= (1u << bits) - 1;
                return v;
            };
            const uint32_t elemBits = vl == 3 ? 16 : 32u >> vl;
            for (uint32_t i = 0; i < num; ++i)
            {
                const uint32_t cycle = i % wl;
                const uint32_t dest = wl <= cl ? addr + (i / wl) * cl + cycle : addr + i;
                const bool fromData = wl <= cl || cycle < cl;
                uint32_t in[4] = {0, 0, 0, 0};
                if (fromData)
                {
                    if (vl == 3)
                    {
                        const uint32_t c = take(16);
                        in[0] = (c & 31) << 3; in[1] = ((c >> 5) & 31) << 3; in[2] = ((c >> 10) & 31) << 3; in[3] = ((c >> 15) & 1) << 7;
                    }
                    else
                    {
                        for (uint32_t e = 0; e <= vn; ++e)
                        {
                            uint32_t x = take(elemBits);
                            if (elemBits < 32 && !usn)
                                x = static_cast<uint32_t>(static_cast<int32_t>(x << (32 - elemBits)) >> (32 - elemBits));
                            in[e] = x;
                        }
                        if (vn == 0) in[1] = in[2] = in[3] = in[0];
                        else if (vn == 1) { in[2] = in[0]; in[3] = in[1]; }
                        else if (vn == 2) in[3] = in[2];
                    }
                }
                uint32_t *mem = word(dest);
                for (int e = 0; e < 4; ++e)
                {
                    uint32_t m = 0;
                    if (masked)
                        m = (f.mask >> (std::min(cycle, 3u) * 8 + e * 2)) & 3;
                    else if (!fromData)
                        m = 1;
                    uint32_t value = in[e];
                    switch (m)
                    {
                    case 0:
                        if (f.mode == 1) value += f.row[e];
                        else if (f.mode == 2) { value += f.row[e]; f.row[e] = value; }
                        mem[e] = value;
                        break;
                    case 1: mem[e] = f.row[e]; break;
                    case 2: mem[e] = f.col[std::min(cycle, 3u)]; break;
                    default: break;
                    }
                }
            }
        }

        // ---- The programs ----------------------------------------------------------------------------------------------
        // VU float arithmetic as the PC's (no PS2 overflow rules beyond clamping to the largest finite value).
        inline float clampF(float v) { return std::isfinite(v) ? v : (v > 0 ? 3.4028235e38f : -3.4028235e38f); }
        inline int32_t ftoi(float v, int shift)
        {
            const double d = std::ldexp(static_cast<double>(v), shift);
            if (d >= 2147483647.0) return 2147483647;
            if (d <= -2147483648.0) return -2147483647 - 1;
            return static_cast<int32_t>(d); // truncation toward zero, as FTOI
        }

        // The lit mesh (the image uploaded at pair 0, 150 pairs; entries 0 / 2 / 4 take the batch at 0 / 256 / 512).
        // Batch: qword 0 .y the vertices' qword count (4 a vertex), qword 1 the GIF tag the game wrote (PACKED, NLOOP the
        // vertices: ST, RGBAQ, a register the normal's quadword is sent to, XYZ2), then per vertex: ST (s, t, 1), the
        // colour (floats), the normal, the position. Constants: 800-803 the matrix to the screen (columns), 804-806 the
        // normals' light matrix (columns), 808-811 the lights' colours (columns), 812 the ambient. Per vertex, as the
        // microcode computes it: l = max(N * normal, 0), p = M * (position, 1), q = 1 / p.w, colour = min((lights * l
        // + ambient) * colour, 255) truncated, ST = st * q, XYZ = p * q in 12.4; the tag and the vertices are kicked.
        bool litMesh(uint32_t batch)
        {
            const uint32_t qwords = word(batch)[1];
            const uint32_t n = qwords / 4;
            uint64_t tag[2];
            std::memcpy(tag, g_mem + 16 * ((batch + 1) & 0x3FF), 16);
            const uint32_t nloop = tag[0] & 0x7FFF;
            const uint32_t count = std::min(n, nloop);
            if (count == 0 || count > 250)
                return false;
            const float *M = vec(800), *N = vec(804), *L = vec(808), *ambient = vec(812);
            std::vector<uint8_t> packet(16 + size_t(count) * 64);
            std::memcpy(packet.data(), tag, 16);
            for (uint32_t k = 0; k < count; ++k)
            {
                const uint32_t v = batch + 2 + k * 4;
                const float *st = vec(v), *colour = vec(v + 1), *normal = vec(v + 2), *pos = vec(v + 3);
                float l[4], p[4], c[4];
                for (int e = 0; e < 4; ++e)
                {
                    l[e] = std::max(clampF(N[e] * normal[0] + N[4 + e] * normal[1] + N[8 + e] * normal[2]), 0.0f);
                    p[e] = clampF(M[e] * pos[0] + M[4 + e] * pos[1] + M[8 + e] * pos[2] + M[12 + e]);
                }
                for (int e = 0; e < 4; ++e)
                    c[e] = clampF(L[e] * l[0] + L[4 + e] * l[1] + L[8 + e] * l[2] + L[12 + e] * l[3] + ambient[e]);
                const float q = p[3] != 0.0f ? 1.0f / p[3] : 0.0f;
                uint8_t *out = packet.data() + 16 + size_t(k) * 64;
                float stq[4];
                for (int e = 0; e < 4; ++e)
                    stq[e] = clampF(st[e] * q);
                std::memcpy(out, stq, 16);
                int32_t rgba[4];
                for (int e = 0; e < 4; ++e)
                    rgba[e] = ftoi(std::min(clampF(c[e] * colour[e]), 255.0f), 0);
                std::memcpy(out + 16, rgba, 16);
                std::memcpy(out + 32, normal, 16);
                int32_t xyz[4];
                for (int e = 0; e < 3; ++e)
                    xyz[e] = ftoi(clampF(p[e] * q), 4);
                std::memcpy(&xyz[3], &pos[3], 4); // .w is not written: the position's own (ADC clear for a float 1.0)
                std::memcpy(out + 48, xyz, 16);
            }
            eyetoy::gs::packets(packet.data(), packet.size());
            return true;
        }

        // The images answered so far: a hash of the upload and the program's entry.
        uint64_t g_litMeshImage = 0;

        uint64_t hashWords(const uint32_t *w, uint32_t n)
        {
            uint64_t h = 1469598103934665603ull;
            for (uint32_t i = 0; i < n; ++i)
                h = (h ^ w[i]) * 1099511628211ull;
            return h;
        }

        // An upload recognised by what its first pairs are: the lit mesh begins with its three entries (b 7 and
        // iaddiu vi2 0 / 256 / 512) then ilw.w vi2, 776 and iaddiu vi6, 0.
        void recognise(uint32_t at, uint32_t pairs, uint64_t hash)
        {
            // lower words: pair 0 "b 7" (0x40000006), pair 1 "iaddiu vi2, vi0, 0" (0x10020000), pair 6
            // "ilw.w vi2, 776(vi0)" (0x08220308)
            if (at == 0 && pairs >= 150 && g_micro[0] == 0x40000006u && g_micro[2] == 0x10020000u &&
                g_micro[12] == 0x08220308u)
                g_litMeshImage = hash;
        }

        void start(uint32_t pair)
        {
            Vif &f = g_vif;
            f.top = f.tops;
            f.itop = f.itops;
            f.dbf = !f.dbf;
            f.tops = f.base + (f.dbf ? f.offset : 0);
            const uint64_t image = g_imageOf[pair & 0x7FF];
            Start &s = g_starts[{image, pair & 0x7FF}];
            ++s.count;
            bool done = false;
            // The lit mesh: entries 0, 2, 4 (batches at 0, 256, 512): its first pairs say which upload it is.
            if (image && image == g_litMeshImage && (pair == 0 || pair == 2 || pair == 4))
                done = litMesh(pair * 128);
            s.answered = s.answered || done;
        }
    } // namespace

    void stream(const uint8_t *data, size_t bytes)
    {
        const size_t words = bytes / 4;
        auto w32 = [&](size_t i) { uint32_t v; std::memcpy(&v, data + i * 4, 4); return v; };
        size_t i = 0;
        while (i < words)
        {
            const uint32_t code = w32(i++);
            const uint32_t cmd = (code >> 24) & 0x7F, imm = code & 0xFFFF, num = (code >> 16) & 0xFF;
            if (cmd >= 0x60)
            {
                const uint32_t size = unpackBytes(code);
                if ((i * 4 + size) <= bytes)
                    unpack(code, data + i * 4);
                i += size / 4;
                continue;
            }
            switch (cmd)
            {
            case 0x01: g_vif.cl = imm & 0xFF; g_vif.wl = (imm >> 8) & 0xFF; break;
            case 0x02: g_vif.offset = imm & 0x3FF; g_vif.dbf = false; g_vif.tops = g_vif.base; break;
            case 0x03: g_vif.base = imm & 0x3FF; break;
            case 0x04: g_vif.itops = imm & 0x3FF; break;
            case 0x05: g_vif.mode = imm & 3; break;
            case 0x14: case 0x15: start(imm & 0x7FF); break;
            case 0x17: start(g_tpc); break;
            case 0x20: if (i < words) g_vif.mask = w32(i); i += 1; break;
            case 0x30: for (int e = 0; e < 4 && i + e < words; ++e) g_vif.row[e] = w32(i + e); i += 4; break;
            case 0x31: for (int e = 0; e < 4 && i + e < words; ++e) g_vif.col[e] = w32(i + e); i += 4; break;
            case 0x4A:
            {
                const uint32_t n = num ? num : 256;
                const uint32_t at = imm & 0x7FF;
                const uint64_t h = hashWords(reinterpret_cast<const uint32_t *>(data + i * 4), std::min<size_t>(n * 2, words - i));
                for (uint32_t k = 0; k < n && i + k * 2 + 1 < words; ++k)
                {
                    g_micro[((at + k) & 0x7FF) * 2] = w32(i + k * 2);
                    g_micro[((at + k) & 0x7FF) * 2 + 1] = w32(i + k * 2 + 1);
                    g_imageOf[(at + k) & 0x7FF] = h;
                }
                recognise(at, n, h);
                i += size_t(n) * 2;
                break;
            }
            case 0x50: case 0x51:
            {
                i = (i + 3) / 4 * 4;
                const size_t qwords = imm ? imm : 65536;
                const size_t avail = bytes > i * 4 ? bytes - i * 4 : 0;
                eyetoy::gs::packets(data + i * 4, std::min(qwords * 16, avail));
                i += qwords * 4;
                break;
            }
            default: break;
            }
        }
    }

    void report(uint64_t frame)
    {
        static const bool on = std::getenv("EYETOY_TRACE_VU1") != nullptr;
        if (!on || frame % 300)
            return;
        std::printf("[eyetoy:vu1] frame %llu: program starts by (image, entry):", static_cast<unsigned long long>(frame));
        for (const auto &[k, s] : g_starts)
            std::printf(" %08llx/%u=%llu%s", static_cast<unsigned long long>(k.first & 0xFFFFFFFF), k.second,
                        static_cast<unsigned long long>(s.count), s.answered ? "" : "?");
        std::printf("\n");
        g_starts.clear();
    }
} // namespace eyetoy::vu1
