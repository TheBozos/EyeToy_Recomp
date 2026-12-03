// EyeToy: Play's VIF1 stream and VU1 programs, native (the user's choice for this port's renderer: docs/RECOMP_NOTES.md,
// "Drawing"). The VIF codes are read as data: UNPACK fills VU1's data memory as the game laid it out (STCYCL's fill,
// STMASK with STROW / STCOL, STMOD, BASE / OFFSET / TOPS double buffering, after Amplitude_Recomp's amp_vu1.cpp), MPG's
// microcode is kept only to know which program sits at an entry (a hash of the upload holding it). No microcode runs:
// each program the game starts has a native answer here that reads its batch where the microcode would, computes what
// it computes and hands the GIF packet it would kick to the GIF translator. A program not answered yet is counted.
#include "eyetoy_vu1.h"
#include "eyetoy_gs.h"
#include "bozo/state.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <climits>
#include <cstring>
#include <map>
#include <string>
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
        bool g_shownRefused = false;
        uint64_t g_frameCount = 0; // the frames reported (EYETOY_DUMP_BATCH)
        int64_t g_zMin = INT64_MAX, g_zMax = INT64_MIN; // the lit mesh's Z this frame (EYETOY_TRACE_VU1)

        struct Start
        {
            uint64_t count = 0;
            bool answered = false;
        };
        std::map<std::pair<uint64_t, uint32_t>, Start> g_starts; // (image, entry pair)
        std::map<std::pair<uint64_t, uint32_t>, uint64_t> g_tags;  // the lit mesh's GIF tags: (REGS, PRIM) seen

        float *vec(uint32_t qw) { return reinterpret_cast<float *>(g_mem + 16 * (qw & 0x3FF)); }
        uint32_t *word(uint32_t qw) { return reinterpret_cast<uint32_t *>(g_mem + 16 * (qw & 0x3FF)); }

        uint32_t unpackBytes(uint32_t code)
        {
            const uint32_t cmd = (code >> 24) & 0x7F, vn = (cmd >> 2) & 3, vl = cmd & 3;
            uint32_t num = (code >> 16) & 0xFF;
            if (!num)
                num = 256;
            const uint32_t cl = g_vif.cl, wl = std::max(g_vif.wl, 1u); // CL 0: every write a fill (no data read)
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
            const uint32_t cl = f.cl, wl = std::max(f.wl, 1u); // CL 0 (the game's colour fills): every write from ROW / COL by the mask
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
            // The usual case, the vertices: 32-bit V4 or V3, unmasked, no ROW added, written as read (WL = CL). The same
            // words as the loop below writes, without its per-element work.
            if (!masked && f.mode == 0 && wl == cl && vl == 0 && (vn == 3 || vn == 2))
            {
                const uint32_t stride = vn == 3 ? 16 : 12;
                for (uint32_t i = 0; i < num; ++i)
                {
                    uint32_t *mem = word(addr + i);
                    std::memcpy(mem, data + size_t(i) * stride, stride);
                    if (vn == 2)
                        mem[3] = mem[2];
                }
                return;
            }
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
            // v * 2^shift: exact in a double, as ldexp (which is a library call: 5% of the hub's time).
            const double d = static_cast<double>(v) * static_cast<double>(1ull << shift);
            if (d >= 2147483647.0) return 2147483647;
            if (d <= -2147483648.0) return -2147483647 - 1;
            return static_cast<int32_t>(d); // truncation toward zero, as FTOI
        }

        // A lit mesh vertex as the microcode makes it, into `out` (64 bytes: STQ, RGBAQ, the normal's quadword, XYZ2):
        // l = max(N * normal, 0), p = M * (position, 1), q = 1 / p.w, colour = min((lights * l + ambient) * colour, 255)
        // truncated, ST = st * q, XYZ = p * q in 12.4, XYZ's .w the position's own word (its ADC bit: the passes' flags).
        // Returns p.w.
        float litVertex(const float *st, const float *colour, const float *normal, const float *pos, uint8_t *out)
        {
            const float *M = vec(800), *N = vec(804), *L = vec(808), *ambient = vec(812);
            float l[4], p[4], c[4];
            for (int e = 0; e < 4; ++e)
            {
                l[e] = std::max(clampF(N[e] * normal[0] + N[4 + e] * normal[1] + N[8 + e] * normal[2]), 0.0f);
                p[e] = clampF(M[e] * pos[0] + M[4 + e] * pos[1] + M[8 + e] * pos[2] + M[12 + e]);
            }
            for (int e = 0; e < 4; ++e)
                c[e] = clampF(L[e] * l[0] + L[4 + e] * l[1] + L[8 + e] * l[2] + L[12 + e] * l[3] + ambient[e]);
            const float q = p[3] != 0.0f ? 1.0f / p[3] : 0.0f;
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
            g_zMin = std::min<int64_t>(g_zMin, static_cast<uint32_t>(xyz[2]));
            g_zMax = std::max<int64_t>(g_zMax, static_cast<uint32_t>(xyz[2]));
            std::memcpy(&xyz[3], &pos[3], 4);
            std::memcpy(out + 48, xyz, 16);
            return p[3];
        }

        // The clip pass's six CLIP flags for a vector against its w (as CLIPW: +x, -x, +y, -y, +z, -z beyond |w|).
        uint32_t clipFlags(const float *v)
        {
            const float w = std::fabs(v[3]);
            return (v[0] > w ? 1u : 0u) | (v[0] < -w ? 2u : 0u) | (v[1] > w ? 4u : 0u) | (v[1] < -w ? 8u : 0u) |
                   (v[2] > w ? 16u : 0u) | (v[2] < -w ? 32u : 0u);
        }

        // The clip pass (the mini-games' form, 254 pairs, with its clipper; it runs before the lit mesh on the same
        // batch), read from its microcode: per vertex the frustum position f = C (position, 1) (C: 768-771, columns)
        // and the guard band's g = f * 772 + f.w * 773, each CLIPW-tested. A strip triangle (not culled before: its last
        // vertex's position w negative) whose three vertices lie beyond one plane of the frustum gets ADC (779.w on its
        // last vertex's w): not drawn. One with a vertex beyond the guard band goes to the clipper, which kicks the part
        // inside itself, and gets ADC too. The guard band keeps the GS's 12.4 coordinates in range: a vertex past it
        // (one just before the eye, or far to a side) projects beyond what XYZ2's 16 bits hold, and the triangle drawn
        // whole wraps into a shape across the screen (Wishi Washi's window frames as the camera passes them).
        // Here the clipped polygon is cut against the guard band's six planes in homogeneous space (the vertices'
        // inputs interpolated: the position, ST, colour and normal), made into lit mesh vertices (litVertex) and drawn as
        // a fan with the batch's PRIM, before the batch, as the clipper kicks it before the lit mesh does.
        void clipPass(uint32_t batch, uint32_t count, const uint64_t tag[2], std::vector<uint8_t> &packet)
        {
            const float *C = vec(768), *scale = vec(772), *offset = vec(773);
            struct In
            {
                float g[4];   // the guard band's position
                float a[16];  // st, colour, normal, position
            };
            static std::vector<In> in;
            static std::vector<uint32_t> frustum, guard;
            in.resize(count);
            frustum.resize(count);
            guard.resize(count);
            for (uint32_t k = 0; k < count; ++k)
            {
                const uint32_t v = batch + 2 + k * 4;
                const float *pos = vec(v + 3);
                float f[4];
                for (int e = 0; e < 4; ++e)
                    f[e] = clampF(C[e] * pos[0] + C[4 + e] * pos[1] + C[8 + e] * pos[2] + C[12 + e]);
                for (int e = 0; e < 4; ++e)
                    in[k].g[e] = clampF(f[e] * scale[e] + offset[e] * f[3]);
                for (int q = 0; q < 4; ++q)
                    std::memcpy(in[k].a + q * 4, vec(v + q), 16);
                in[k].a[15] = 1.0f; // the position's w is its flags word, not a coordinate
                frustum[k] = clipFlags(f);
                guard[k] = clipFlags(in[k].g);
            }
            const uint32_t prim = (static_cast<uint32_t>(tag[0] >> 47) & 0x7F8u) | 5u; // a fan, the batch's shading
            static std::vector<uint8_t> clipped;
            clipped.clear();
            for (uint32_t k = 2; k < count; ++k)
            {
                uint8_t *last = packet.data() + 16 + size_t(k) * 64 + 48;
                if (last[13] & 0x80) // culled before (the cull pass's 779.w), or a strip's start
                    continue;
                if (frustum[k - 2] & frustum[k - 1] & frustum[k])
                {
                    last[13] |= 0x80;
                    continue;
                }
                if (!(guard[k - 2] | guard[k - 1] | guard[k]))
                    continue;
                last[13] |= 0x80;
                // Sutherland-Hodgman against the six planes w - x >= 0, w + x >= 0, ... in the guard band's space.
                static std::vector<In> poly, next;
                poly.assign({in[k - 2], in[k - 1], in[k]});
                for (int plane = 0; plane < 6 && !poly.empty(); ++plane)
                {
                    const int axis = plane / 2;
                    const float sign = (plane & 1) ? 1.0f : -1.0f;
                    auto dist = [&](const In &x) { return x.g[3] + sign * x.g[axis]; };
                    next.clear();
                    for (size_t i = 0; i < poly.size(); ++i)
                    {
                        const In &a = poly[i], &b = poly[(i + 1) % poly.size()];
                        const float da = dist(a), db = dist(b);
                        if (da >= 0.0f)
                            next.push_back(a);
                        if ((da >= 0.0f) != (db >= 0.0f))
                        {
                            const float t = da / (da - db);
                            In m;
                            for (int e = 0; e < 4; ++e)
                                m.g[e] = a.g[e] + (b.g[e] - a.g[e]) * t;
                            for (int e = 0; e < 16; ++e)
                                m.a[e] = a.a[e] + (b.a[e] - a.a[e]) * t;
                            next.push_back(m);
                        }
                    }
                    poly.swap(next);
                }
                if (poly.size() < 3)
                    continue;
                const uint64_t fanTag[2] = {static_cast<uint64_t>(poly.size()) | (1ull << 15) | (1ull << 46) |
                                                (static_cast<uint64_t>(prim) << 47) | (4ull << 60),
                                            tag[1]};
                const size_t at = clipped.size();
                clipped.resize(at + 16 + poly.size() * 64);
                std::memcpy(clipped.data() + at, fanTag, 16);
                for (size_t i = 0; i < poly.size(); ++i)
                {
                    In &x = poly[i];
                    const uint32_t flags = 0; // drawn: no ADC
                    std::memcpy(x.a + 15, &flags, 4);
                    litVertex(x.a, x.a + 4, x.a + 8, x.a + 12, clipped.data() + at + 16 + i * 64);
                }
            }
            if (!clipped.empty())
                eyetoy::gs::packets(clipped.data(), clipped.size());
        }

        // The lit mesh (the image uploaded at pair 0, 150 pairs; entries 0 / 2 / 4 take the batch at 0 / 256 / 512).
        // Batch: qword 0 .y the vertices' qword count (4 a vertex), qword 1 the GIF tag the game wrote (PACKED, NLOOP the
        // vertices: ST, RGBAQ, a register the normal's quadword is sent to, XYZ2), then per vertex: ST (s, t, 1), the
        // colour (floats), the normal, the position. Constants: 800-803 the matrix to the screen (columns), 804-806 the
        // normals' light matrix (columns), 808-811 the lights' colours (columns), 812 the ambient. Per vertex, as the
        // microcode computes it: l = max(N * normal, 0), p = M * (position, 1), q = 1 / p.w, colour = min((lights * l
        // + ambient) * colour, 255) truncated, ST = st * q, XYZ = p * q in 12.4; the tag and the vertices are kicked.
        bool litMesh(uint32_t batch, bool clip = false)
        {
            const uint32_t qwords = word(batch)[1];
            const uint32_t n = qwords / 4;
            uint64_t tag[2];
            std::memcpy(tag, g_mem + 16 * ((batch + 1) & 0x3FF), 16);
            const uint32_t nloop = tag[0] & 0x7FFF;
            static const bool traced = std::getenv("EYETOY_TRACE_VU1") != nullptr; // the tags are counted for its report
            if (traced)
                ++g_tags[{tag[1], static_cast<uint32_t>((tag[0] >> 47) & 0x7FF) | static_cast<uint32_t>((tag[0] >> 46) & 1) << 12}];
            const uint32_t count = std::min(n, nloop);
            // The game's tag for these batches: PACKED, PRE (a triangle strip), NREG 4, REGS ST RGBAQ NOP XYZ2 (0x5f12).
            // A start whose quadword 1 is not that tag is another layout of batch (counted, not drawn).
            const bool packedTag = ((tag[0] >> 58) & 3) == 0 && ((tag[0] >> 46) & 1) && (tag[0] >> 60) == 4 &&
                                   (tag[1] & 0xFFFF) == 0x5f12;
            if (!packedTag || count == 0 || count > 250)
            {
                // EYETOY_TRACE_VU1=2: the first refused batch of every 300th frame (study)
                static const bool show = [] { const char *v = std::getenv("EYETOY_TRACE_VU1"); return v && v[0] == '2'; }();
                if (show && !g_shownRefused)
                {
                    g_shownRefused = true;
                    const uint32_t *h = word(batch), *t = word(batch + 1), *v0 = word(batch + 2);
                    std::printf("[eyetoy:vu1] refused batch %u: header %x %x %x %x tag %x %x %x %x v0 %x %x %x %x | 776-779 %x %x %x %x / %x %x %x %x%c",
                                batch, h[0], h[1], h[2], h[3], t[0], t[1], t[2], t[3], v0[0], v0[1], v0[2], v0[3],
                                word(776)[3], word(778)[0], word(778)[1], word(778)[2], word(779)[0], word(779)[1],
                                word(779)[2], word(779)[3], 10);
                }
                return false;
            }
            // EYETOY_DUMP_BATCH=<frame>:<file>: VU1's data memory as the first PRIM 0x4c batch of that frame starts
            // (study: the medallions' strips).
            static const char *dumpBatch = std::getenv("EYETOY_DUMP_BATCH");
            if (dumpBatch && g_frameCount == std::strtoull(dumpBatch, nullptr, 0) && ((tag[0] >> 47) & 0x7FF) == 0x4c)
                if (const char *path = std::strchr(dumpBatch, ':'))
                {
                    static bool done = false;
                    if (!done)
                        if (FILE *f = std::fopen(path + 1, "wb"))
                        {
                            std::fwrite(&batch, 4, 1, f);
                            std::fwrite(g_mem, 1, 16384, f);
                            std::fclose(f);
                            done = true;
                        }
                }
            static std::vector<uint8_t> packet; // kept between batches (one allocation, not one a batch)
            packet.resize(16 + size_t(count) * 64);
            float w1 = 1.0f, w2 = 1.0f; // the two vertices before: a strip's triangle is its last three
            std::memcpy(packet.data(), tag, 16);
            for (uint32_t k = 0; k < count; ++k)
            {
                const uint32_t v = batch + 2 + k * 4;
                uint8_t *out = packet.data() + 16 + size_t(k) * 64;
                const float w = litVertex(vec(v), vec(v + 1), vec(v + 2), vec(v + 3), out);
                if (!clip)
                {
                    // Without the clip pass: a triangle with a vertex at w <= 0 (reaching behind the eye) gets ADC
                    // (bit 15 of XYZ2's .w) on its last vertex.
                    if (w <= 0.0f || w1 <= 0.0f || w2 <= 0.0f)
                        out[48 + 13] |= 0x80;
                    w2 = w1;
                    w1 = w;
                }
            }
            if (clip)
                clipPass(batch, count, tag, packet);
            eyetoy::gs::packets(packet.data(), packet.size());
            return true;
        }

        // The back-face cull before the lit mesh (entries 302 / 305 / 308; its end, pair 529, is a one-pair upload "b 6"
        // into the lit mesh's body, which draws the same batch: 776.w). The positions from the batch at 778.z, every
        // 779.z quadwords, as many as quadword 0's .y covers. For a strip's triangle k (k - 2, k - 1, k) the microcode
        // takes n = (v[k] - v[k-1]) x (v[k-1] - v[k-2]) (OPMULA / OPMSUB) and d = n . (eye - v[k]) (the eye at 774, in
        // the object's space); FMAND with 32 takes d's sign (the MAC flag's sign z: 32 when d < 0, else 0). The triangle's
        // winding is the game's, per vertex: the low 16 bits of its last vertex's position w (MTIR: 0x20 or 0; the first
        // two of a strip hold 0xffffffff, ADC). When the two are equal the triangle faces away and its last vertex's w
        // becomes 779.w (its ADC: not drawn); 774.w set culls when they differ instead. (The study disassembler had shown
        // MTIR as a NOP: the winding was first taken for the strip's alternation, which the medallions' strips do not
        // keep, and their back faces showed through as shards.)
        void cull(uint32_t batch)
        {
            const uint32_t first = word(778)[2], stride = std::max(word(779)[2], 1u), qwords = word(batch)[1];
            const float *eye = vec(774);
            const bool reverse = word(774)[3] != 0;
            const uint32_t adc = word(779)[3];
            const uint32_t n = std::min<uint32_t>(qwords / stride, 256);
            for (uint32_t k = 2; k < n; ++k)
            {
                const float *a = vec(batch + first + (k - 2) * stride), *b = vec(batch + first + (k - 1) * stride);
                float *c = vec(batch + first + k * stride);
                const float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {c[0] - b[0], c[1] - b[1], c[2] - b[2]};
                // n = e2 x e1, the microcode's order
                const float nx = e2[1] * e1[2] - e2[2] * e1[1], ny = e2[2] * e1[0] - e2[0] * e1[2], nz = e2[0] * e1[1] - e2[1] * e1[0];
                const float d = clampF(nx * (eye[0] - c[0]) + ny * (eye[1] - c[1]) + nz * (eye[2] - c[2]));
                const uint32_t sign = d < 0.0f ? 32u : 0u;
                uint32_t winding;
                std::memcpy(&winding, c + 3, 4);
                bool culled = (winding & 0xFFFF) == sign;
                if (reverse)
                    culled = !culled;
                if (culled)
                    std::memcpy(c + 3, &adc, 4);
            }
        }

        // The skinning pass (the image uploaded at pair 681, 154 pairs; entries 681 / 683 / 685 take the batch at 0 / 256
        // / 512; Beat Freak's dancer). Its end, pair 832, is "b 6" into the lit mesh, which then draws the same batch
        // (776.w). The batch is the lit mesh's (quadword 0: .x the weights' count, .y the vertices' quadwords), plus one
        // quadword of four weights per vertex at 256 - .x. The bones are 4 x 4 matrices (columns: x, y, z, the
        // translation), uploaded as a palette (960-1023 for the dancer). Which four a vertex blends is in its normal: the
        // microcode takes each of the normal's words' low 16 bits as a matrix's address (MTIR vi9 / vi8 / vi7 / vi6 from
        // its x / y / z / w), as the game packed them into the float's lowest bits. Per vertex, as the microcode computes
        // it: B = w.x M[n.x] + w.y M[n.y] + w.z M[n.z] + w.w M[n.w]; the position becomes B (p, 1) and the normal B (n, 0)
        // made unit length (ERLENG). Only x, y, z are written back: the position's w keeps its flags.
        // Offsets: the normal at 778.x, the position at 778.z, every 779.z quadwords.
        void skin(uint32_t batch)
        {
            const uint32_t normalAt = word(778)[0], positionAt = word(778)[2], stride = std::max(word(779)[2], 1u);
            const uint32_t weights = word(batch)[0] & 0x3FF, qwords = word(batch)[1];
            const uint32_t n = std::min<uint32_t>({qwords / stride, weights, 256});
            const uint32_t weightAt = batch + 256 - weights;
            for (uint32_t k = 0; k < n; ++k)
            {
                float *normal = vec(batch + normalAt + k * stride), *pos = vec(batch + positionAt + k * stride);
                const float *w = vec(weightAt + k);
                const uint32_t *bones = word(batch + normalAt + k * stride);
                float B[16] = {};
                for (int e = 0; e < 4; ++e)
                {
                    if (w[e] == 0.0f) // (the VU's 0 x anything is 0; an unused bone's address may hold anything)
                        continue;
                    const uint32_t at = bones[e] & 0xFFFF;
                    for (int r = 0; r < 4; ++r)
                    {
                        const float *m = vec(at + r);
                        for (int c = 0; c < 4; ++c)
                            B[r * 4 + c] = clampF(B[r * 4 + c] + clampF(w[e] * m[c]));
                    }
                }
                float nn[3], pp[3];
                for (int c = 0; c < 3; ++c)
                {
                    nn[c] = clampF(B[c] * normal[0] + B[4 + c] * normal[1] + B[8 + c] * normal[2]);
                    pp[c] = clampF(B[c] * pos[0] + B[4 + c] * pos[1] + B[8 + c] * pos[2] + B[12 + c]);
                }
                const float length = std::sqrt(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]);
                const float inverse = length > 0.0f ? 1.0f / length : 0.0f;
                for (int c = 0; c < 3; ++c)
                {
                    normal[c] = nn[c] * inverse;
                    pos[c] = pp[c];
                }
            }
        }

        // XGKICK as data: the GIF packet at a quadword of VU1's memory (its tags to the one with EOP, wrapping at 1024
        // quadwords) to the GIF translator.
        void kick(uint32_t at)
        {
            std::vector<uint8_t> packet;
            uint32_t q = at & 0x3FF;
            for (int tags = 0; tags < 64; ++tags)
            {
                uint64_t lo;
                std::memcpy(&lo, g_mem + 16 * q, 8);
                const uint32_t nloop = lo & 0x7FFF, flg = (lo >> 58) & 3, nreg = (lo >> 60) ? static_cast<uint32_t>(lo >> 60) : 16;
                const uint32_t size = flg == 0 ? nloop * nreg : flg == 1 ? (nloop * nreg + 1) / 2 : nloop;
                for (uint32_t k = 0; k <= size && packet.size() < 16384 * 4; ++k)
                    packet.insert(packet.end(), g_mem + 16 * ((q + k) & 0x3FF), g_mem + 16 * ((q + k) & 0x3FF) + 16);
                q = (q + 1 + size) & 0x3FF;
                if ((lo >> 15) & 1) // EOP
                    break;
            }
            eyetoy::gs::packets(packet.data(), packet.size());
        }

        // The programs answered. Each MPG upload is known by a hash of its words and recognised by its own instructions,
        // relative to where it is uploaded: the game uploads the same program at different addresses on different
        // screens (the cull at 149, 302, 681 and 834; the clip pass at 149 and 302), and VU branches are relative to
        // the PC. An entry is the start's offset from that upload's address.
        enum class Kind : uint8_t
        {
            None,
            LitMesh,  // entries +0 / +2 / +4: the batch at 0 / 256 / 512
            FrameEnd, // the end of the frame's program (129 pairs; uploaded after the 3D, BASE 0, OFFSET 384): entry +1
                      // takes the nine quadwords unpacked at TOP and stores the first at 128 and 512 (for the programs
                      // after it) and keeps the sprites' camera; +14 kicks the two quadwords unpacked at TOP + 256 (a GIF
                      // packet) as they are; +18 draws sixteen sprites (sprites(), below)
            Cull,     // entries +0 / +3 / +6; its end patched "b 6" (or into the clip pass) on to the lit mesh
            Clip,     // entries +0 / +2 / +4; its end "b 6" into the lit mesh (the hub's form: flags only)
            ClipFull, // the same entries, the mini-games' form with its clipper (clipPass)
            Skin,     // entries +0 / +2 / +4; its end "b 6" into the lit mesh
            Burst,    // 177 pairs: +1 kicks TOP + 256, +5 keeps the UVs and spread, +12 a burst of sprites (burst())
        };
        std::map<uint64_t, Kind> g_kinds;
        uint16_t g_uploadAt[2048] = {}; // the address of the upload each pair came from

        uint64_t hashWords(const uint32_t *w, uint32_t n)
        {
            uint64_t h = 1469598103934665603ull;
            for (uint32_t i = 0; i < n; ++i)
                h = (h ^ w[i]) * 1099511628211ull;
            return h;
        }

        void recognise(uint32_t at, uint32_t pairs, uint64_t hash)
        {
            const auto lower = [at](uint32_t rel) { return g_micro[((at + rel) & 0x7FF) * 2]; };
            Kind kind = Kind::None;
            // The lit mesh: +0 "b +7" (0x40000006), +1 "iaddiu vi2, vi0, 0" (0x10020000), +6 "ilw.w vi2, 776(vi0)".
            if (pairs >= 150 && lower(0) == 0x40000006u && lower(1) == 0x10020000u && lower(6) == 0x08220308u)
                kind = Kind::LitMesh;
            // The end of the frame's program: +1 "xtop vi1" (0x800106bc), +16 "xgkick vi1" (0x80000efc).
            else if (pairs == 129 && lower(1) == 0x800106bcu && lower(16) == 0x80000efcu)
                kind = Kind::FrameEnd;
            // The back-face cull (230 pairs): +0 "iaddiu vi2, vi0, 0", +1 "b +10".
            else if (pairs >= 230 && lower(0) == 0x10020000u && lower(1) == 0x40000008u)
                kind = Kind::Cull;
            // The skinning pass (154 pairs): +0 "b +7", +1 "iaddiu vi12, vi0, 0", +6 "ilw.w vi12, 776(vi0)", +24
            // "mtir vi9, vf14x" (the first bone's address from the normal).
            else if (pairs >= 152 && lower(0) == 0x40000006u && lower(1) == 0x100c0000u && lower(6) == 0x082c0308u &&
                     lower(24) == 0x800973fcu)
                kind = Kind::Skin;
            // The clip pass: ADC on the triangles outside the frustum and (the 254-pair form) the triangles crossing its
            // edges clipped by a routine that kicks the clipped polygons itself. The PC's GPU clips: what remains, the
            // triangles reaching behind the eye, is the lit mesh's. Two forms: the hub's (154 pairs, the batch's address
            // in vi12: flags only) and the mini-games' (254 pairs, vi13, with the clipper). +0 "b +7", +1 "iaddiu vi12 /
            // vi13, vi0, 0", +6 "ilw.w vi12 / vi13, 776(vi0)".
            else if (pairs >= 150 && lower(0) == 0x40000006u && lower(1) == 0x100c0000u && lower(6) == 0x082c0308u)
                kind = Kind::Clip;
            else if (pairs >= 250 && lower(0) == 0x40000006u && lower(1) == 0x100d0000u && lower(6) == 0x082d0308u)
                kind = Kind::ClipFull;
            // The bursts: +1 "xtop vi1", +3 "xgkick vi1", +19 "rinit R, vf11x".
            else if (pairs == 177 && lower(1) == 0x800106bcu && lower(3) == 0x80000efcu && lower(19) == 0x80005c3eu)
                kind = Kind::Burst;
            if (kind != Kind::None)
                g_kinds[hash] = kind;
        }

        // The sprites (particles: the frame-end program's entry +18, after its +1 has loaded the camera). Entry +1 keeps
        // eight quadwords from TOP in registers: the projection (vf1..vf4, TOP+1..4), the viewport's scale and offset
        // (vf5, vf6) and a size scale (TOP+7, times vf5: vf7). The registers stay between starts; kept here.
        float g_spriteCamera[8][4] = {};

        // Entry +18: sixteen sprites a batch. Sprite i: its centre at TOP+i, its size at TOP+16+i, its two UVs at
        // TOP+32+2i and +33+2i, its colour at TOP+64+i. The centre projected (q = 1/w) to the screen, the size times q;
        // the two corners centre - size and centre + size. Written as the GIF packet's five registers (RGBAQ, UV, XYZ2,
        // UV, XYZ2) at TOP+129+5i, after the tag the game put at TOP+128, which is kicked. A sprite off the frustum
        // (any of CLIPW's six) or more than 128 wide (the MAC sign of 128 - size.x) gets ADC on its second corner.
        void sprites(uint32_t top)
        {
            const float(*r)[4] = g_spriteCamera;
            const float *M[4] = {r[1], r[2], r[3], r[4]}, *scale = r[5], *offset = r[6];
            float sizeScale[4];
            for (int e = 0; e < 4; ++e)
                sizeScale[e] = r[7][e] * scale[e];
            for (uint32_t i = 0; i < 16; ++i)
            {
                const float *pos = vec(top + i), *size = vec(top + 16 + i);
                float c[4];
                for (int e = 0; e < 4; ++e)
                    c[e] = clampF(M[0][e] * pos[0] + M[1][e] * pos[1] + M[2][e] * pos[2] + M[3][e] * pos[3]);
                const float aw = std::fabs(c[3]);
                const bool outside = std::fabs(c[0]) > aw || std::fabs(c[1]) > aw || std::fabs(c[2]) > aw;
                const float q = c[3] != 0.0f ? 1.0f / c[3] : 0.0f;
                float centre[4], half[4];
                for (int e = 0; e < 4; ++e)
                {
                    centre[e] = clampF(c[e] * q * scale[e] + offset[e]);
                    half[e] = clampF(size[e] * sizeScale[e] * q);
                }
                const uint32_t out = top + 129 + 5 * i;
                std::memcpy(vec(out), vec(top + 64 + i), 16);
                int32_t uv1[4], uv2[4], lo[4], hi[4];
                for (int e = 0; e < 4; ++e)
                {
                    uv1[e] = ftoi(vec(top + 32 + 2 * i)[e], 4);
                    uv2[e] = ftoi(vec(top + 33 + 2 * i)[e], 4);
                    lo[e] = ftoi(clampF(centre[e] - half[e]), 4);
                    hi[e] = ftoi(clampF(centre[e] + half[e]), 4);
                }
                const int32_t flags = (outside ? 1 : 0) + (128.0f - half[0] < 0.0f ? 128 : 0);
                hi[3] = static_cast<int16_t>(flags + 32767); // MFIR: sign-extended; bit 15 (ADC) when any flag
                std::memcpy(vec(out + 1), uv1, 16);
                std::memcpy(vec(out + 2), lo, 16);
                std::memcpy(vec(out + 3), uv2, 16);
                std::memcpy(vec(out + 4), hi, 16);
            }
            kick(top + 128);
        }

        // The bursts (Rocket Rumble's fireworks: a 177-pair upload at 0). Entry +1 kicks the GIF packet at TOP + 256, as
        // the frame-end program's +14. Entry +5 keeps two UVs (TOP+0, TOP+1, as FTOI4) and a spread (TOP+2) in
        // registers. Entry +12 draws a burst of N = TOP+10.x sprites with the sprites' camera (above): sprite k's centre
        // is base + (r - 1.5) * spread * scale, r three numbers of VU1's random register (seeded from TOP+9.x; the w
        // carries over from the sprite before), base, colour, size and scale stepping per sprite (TOP+0/+1, +2/+3, +5/+6,
        // +7/+8). Each sprite is the same five registers as sprites(), written from TOP+19 after the tag at TOP+18 (its
        // NLOOP set to N with EOP), which is kicked. ADC: off the frustum, more than 160 wide, or a negative colour.
        struct
        {
            int32_t uv1[4] = {}, uv2[4] = {};
            float spread[4] = {};
        } g_burst;

        uint32_t g_random = 0x3F800000u; // VU1's R: 23 bits of a shift register under the exponent of 1.0
        float randomNext()
        {
            const uint32_t x = (g_random >> 4) & 1, y = (g_random >> 22) & 1;
            g_random = (((g_random << 1) ^ x ^ y) & 0x7FFFFFu) | 0x3F800000u;
            float f;
            std::memcpy(&f, &g_random, 4);
            return f;
        }

        void burst(uint32_t top)
        {
            const float(*r)[4] = g_spriteCamera;
            const float *M[4] = {r[1], r[2], r[3], r[4]}, *scale = r[5], *offset = r[6];
            float sizeScale[4], base[4], colour[4], size[4], scaleK[4];
            for (int e = 0; e < 4; ++e)
            {
                sizeScale[e] = r[7][e] * scale[e];
                base[e] = vec(top)[e];
                colour[e] = vec(top + 2)[e];
                size[e] = vec(top + 5)[e];
                scaleK[e] = vec(top + 7)[e];
            }
            const float *baseStep = vec(top + 1), *colourStep = vec(top + 3), *sizeStep = vec(top + 6),
                        *scaleStep = vec(top + 8);
            const uint32_t count = *word(top + 10) & 0xFFFF;
            uint32_t seed;
            std::memcpy(&seed, vec(top + 9), 4);
            g_random = 0x3F800000u | (seed & 0x7FFFFFu);
            float w;
            std::memcpy(&w, &g_random, 4);
            word(top + 18)[0] = (count & 0x7FFF) | 0x8000;
            for (uint32_t k = 0; k < count; ++k)
            {
                float rnd[4];
                rnd[0] = randomNext();
                rnd[1] = randomNext();
                rnd[2] = randomNext();
                rnd[3] = w;
                int32_t flags = 0, rgba[4];
                for (int e = 0; e < 4; ++e)
                {
                    if (colour[e] < 0.0f || (colour[e] == 0.0f && std::signbit(colour[e])))
                        flags += 128 >> e; // the MAC sign flags: x 128, y 64, z 32, w 16
                    rgba[e] = ftoi(colour[e], 0);
                }
                float pos[4], c[4];
                for (int e = 0; e < 4; ++e)
                {
                    const float offsetBy = clampF(clampF((rnd[e] - 1.5f) * g_burst.spread[e]) * scaleK[e]);
                    if (e == 3)
                        w = offsetBy;
                    pos[e] = clampF(offsetBy + base[e]);
                }
                for (int e = 0; e < 4; ++e)
                    c[e] = clampF(M[0][e] * pos[0] + M[1][e] * pos[1] + M[2][e] * pos[2] + M[3][e] * pos[3]);
                const float aw = std::fabs(c[3]);
                if (std::fabs(c[0]) > aw || std::fabs(c[1]) > aw || std::fabs(c[2]) > aw)
                    flags += 1;
                const float q = c[3] != 0.0f ? 1.0f / c[3] : 0.0f;
                int32_t lo[4], hi[4];
                float half[4];
                for (int e = 0; e < 4; ++e)
                {
                    half[e] = clampF(clampF(size[e] * sizeScale[e]) * q);
                    const float centre = clampF(c[e] * q * scale[e] + offset[e]);
                    lo[e] = ftoi(clampF(centre - half[e]), 4);
                    hi[e] = ftoi(clampF(centre + half[e]), 4);
                }
                if (160.0f - half[0] < 0.0f)
                    flags += 128;
                hi[3] = static_cast<int16_t>(flags + 32767);
                const uint32_t out = top + 19 + 5 * k;
                std::memcpy(vec(out), rgba, 16);
                std::memcpy(vec(out + 1), g_burst.uv1, 16);
                std::memcpy(vec(out + 2), lo, 16);
                std::memcpy(vec(out + 3), g_burst.uv2, 16);
                std::memcpy(vec(out + 4), hi, 16);
                for (int e = 0; e < 4; ++e)
                {
                    base[e] = clampF(base[e] + baseStep[e]);
                    colour[e] = clampF(colour[e] + colourStep[e]);
                    size[e] = clampF(size[e] + sizeStep[e]);
                    scaleK[e] = clampF(scaleK[e] + scaleStep[e]);
                }
            }
            kick(top + 18);
        }

        // Whether a pass's last pair (patched by the game: "b 6" into the lit mesh, or into a clip pass) goes on into the
        // mini-games' clip pass (B: lower opcode 0x20, an 11-bit offset from the next pair).
        bool endsInClip(uint32_t endPair)
        {
            const uint32_t w = g_micro[(endPair & 0x7FF) * 2];
            if ((w >> 25) != 0x20)
                return false;
            const int32_t offset = static_cast<int32_t>(w << 21) >> 21;
            const uint32_t target = (endPair + 1 + offset) & 0x7FF;
            const auto known = g_kinds.find(g_imageOf[target]);
            return g_imageOf[target] && known != g_kinds.end() && known->second == Kind::ClipFull;
        }

        void start(uint32_t pair)
        {
            Vif &f = g_vif;
            f.top = f.tops;
            f.itop = f.itops;
            f.dbf = !f.dbf;
            f.tops = f.base + (f.dbf ? f.offset : 0);
            pair &= 0x7FF;
            const uint64_t image = g_imageOf[pair];
            Start &s = g_starts[{image, pair}];
            ++s.count;
            bool done = false;
            const auto known = g_kinds.find(image);
            const Kind kind = image && known != g_kinds.end() ? known->second : Kind::None;
            const uint32_t rel = (pair - g_uploadAt[pair]) & 0x7FF;
            switch (kind)
            {
            case Kind::LitMesh:
                if (rel == 0 || rel == 2 || rel == 4)
                    done = litMesh(rel / 2 * 256);
                break;
            case Kind::FrameEnd:
                if (rel == 1)
                {
                    std::memcpy(g_mem + 16 * 128, g_mem + 16 * (f.top & 0x3FF), 16);
                    std::memcpy(g_mem + 16 * 512, g_mem + 16 * (f.top & 0x3FF), 16);
                    for (uint32_t k = 0; k < 8; ++k)
                        std::memcpy(g_spriteCamera[k], vec(f.top + k), 16);
                    done = true;
                }
                else if (rel == 18)
                {
                    sprites(f.top);
                    done = true;
                }
                else if (rel == 14)
                {
                    kick(f.top + 256);
                    done = true;
                }
                break;
            case Kind::Cull: // the passes before the lit mesh go on into it, on the same batch
                if (rel == 0 || rel == 3 || rel == 6)
                {
                    cull(rel / 3 * 256);
                    done = litMesh(rel / 3 * 256, endsInClip(g_uploadAt[pair] + 227));
                }
                break;
            case Kind::Skin:
                if (rel == 0 || rel == 2 || rel == 4)
                {
                    skin(rel / 2 * 256);
                    done = litMesh(rel / 2 * 256, endsInClip(g_uploadAt[pair] + 151));
                }
                break;
            case Kind::Clip:
                if (rel == 0 || rel == 2 || rel == 4)
                    done = litMesh(rel / 2 * 256);
                break;
            case Kind::ClipFull:
                if (rel == 0 || rel == 2 || rel == 4)
                    done = litMesh(rel / 2 * 256, true);
                break;
            case Kind::Burst:
                if (rel == 1)
                {
                    kick(f.top + 256);
                    done = true;
                }
                else if (rel == 5)
                {
                    for (int e = 0; e < 4; ++e)
                    {
                        g_burst.uv1[e] = ftoi(vec(f.top)[e], 4);
                        g_burst.uv2[e] = ftoi(vec(f.top + 1)[e], 4);
                        g_burst.spread[e] = vec(f.top + 2)[e];
                    }
                    done = true;
                }
                else if (rel == 12)
                {
                    burst(f.top);
                    done = true;
                }
                break;
            case Kind::None:
                break;
            }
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
                    g_uploadAt[(at + k) & 0x7FF] = static_cast<uint16_t>(at);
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
        g_frameCount = frame + 1; // the frame now starting
        // EYETOY_DUMP_VU1=<frame>:<folder>: VU1's code and data memories at that frame's end, for study.
        static const char *dump = std::getenv("EYETOY_DUMP_VU1");
        if (dump && std::strtoull(dump, nullptr, 0) == frame)
            if (const char *dir = std::strchr(dump, ':'))
            {
                const std::string base = std::string(dir + 1) + "/vu1_" + std::to_string(frame);
                if (FILE *f = std::fopen((base + "_micro.bin").c_str(), "wb")) { std::fwrite(g_micro, 4, 4096, f); std::fclose(f); }
                if (FILE *f = std::fopen((base + "_data.bin").c_str(), "wb")) { std::fwrite(g_mem, 1, 16384, f); std::fclose(f); }
            }
        static const bool on = std::getenv("EYETOY_TRACE_VU1") != nullptr;
        if (!on || frame % 300)
            return;
        std::printf("[eyetoy:vu1] frame %llu: program starts by (image, entry):", static_cast<unsigned long long>(frame));
        for (const auto &[k, s] : g_starts)
            std::printf(" %08llx/%u=%llu%s", static_cast<unsigned long long>(k.first & 0xFFFFFFFF), k.second,
                        static_cast<unsigned long long>(s.count), s.answered ? "" : "?");
        std::printf("\n");
        g_starts.clear();
        std::printf("[eyetoy:vu1] lit mesh Z %lld..%lld; tags (REGS, PRE<<12|PRIM):", static_cast<long long>(g_zMin), static_cast<long long>(g_zMax));
        g_zMin = INT64_MAX;
        g_zMax = INT64_MIN;
        g_shownRefused = false;
        for (const auto &[k, n] : g_tags)
            std::printf(" %llx/%x=%llu", static_cast<unsigned long long>(k.first), k.second, static_cast<unsigned long long>(n));
        std::printf("%c", 10);
        g_tags.clear();
    }

    void serialize(bozo::state::Archive &a)
    {
        using bozo::state::io;
        bozo::state::pod(a, g_vif);
        io(a, g_mem);
        io(a, g_micro);
        io(a, g_imageOf);
        io(a, g_uploadAt);
        io(a, g_kinds);
        io(a, g_tpc);
        io(a, g_frameCount);
        io(a, g_spriteCamera);
        bozo::state::pod(a, g_burst);
        io(a, g_random);
    }
} // namespace eyetoy::vu1
