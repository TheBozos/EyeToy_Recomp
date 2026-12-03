// The EyeToy's "ipum" camera frames, natively: an MPEG intra encoder and decoder for the stream the game sends to the
// IPU (runtime/eyetoy_ipum.h says the format). Tables: ISO/IEC 11172-2 (MPEG-1) and 13818-2 (MPEG-2) B.1, B.2,
// B.12, B.13, B.14; the default intra quantiser matrix in zigzag order as sceIpuInit loads it (0x32d910).
// tools/ipum_check.cpp checks encode -> decode here against FFmpeg's MPEG-1 decoder.
#include "eyetoy_ipum.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace eyetoy::ipum
{
    namespace
    {
        constexpr uint8_t kZigzag[64] = {0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
                                         12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
                                         35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
                                         58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
        // The default intra matrix, by scan position (zigzag order).
        constexpr uint8_t kIntraMatrix[64] = {8,  16, 16, 19, 16, 19, 22, 22, 22, 22, 22, 22, 26, 24, 26, 27,
                                              27, 27, 26, 26, 26, 26, 27, 27, 27, 29, 29, 29, 34, 34, 34, 29,
                                              29, 29, 27, 27, 29, 29, 32, 32, 34, 34, 37, 38, 37, 35, 35, 34,
                                              35, 38, 38, 40, 40, 40, 48, 48, 46, 46, 56, 56, 58, 69, 69, 83};
        constexpr uint8_t kNonLinearScale[32] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  10, 12, 14, 16, 18,  20,  22,
                                                 24, 28, 32, 36, 40, 44, 48, 52, 56, 64, 72, 80, 88, 96, 104, 112};

        struct Code
        {
            uint16_t bits;
            uint8_t length;
        };
        // DC size, luma (B.12) and chroma (B.13), by size 0-11.
        constexpr Code kDcLuma[12] = {{0b100, 3},     {0b00, 2},       {0b01, 2},         {0b101, 3},
                                      {0b110, 3},     {0b1110, 4},     {0b11110, 5},      {0b111110, 6},
                                      {0b1111110, 7}, {0b11111110, 8}, {0b111111110, 9}, {0b111111111, 9}};
        constexpr Code kDcChroma[12] = {{0b00, 2},        {0b01, 2},         {0b10, 2},          {0b110, 3},
                                        {0b1110, 4},      {0b11110, 5},      {0b111110, 6},      {0b1111110, 7},
                                        {0b11111110, 8},  {0b111111110, 9},  {0b1111111110, 10}, {0b1111111111, 10}};

        // B.14 (DCT coefficients, table zero), without the sign bit; (0, 1) as an intra block's AC codes it ("11").
        struct Ac
        {
            uint8_t run, level;
            const char *code;
        };
        constexpr Ac kAc[] = {
            {0, 1, "11"},
            {1, 1, "011"},
            {0, 2, "0100"},
            {2, 1, "0101"},
            {0, 3, "00101"},
            {3, 1, "00111"},
            {4, 1, "00110"},
            {1, 2, "000110"},
            {5, 1, "000111"},
            {6, 1, "000101"},
            {7, 1, "000100"},
            {0, 4, "0000110"},
            {2, 2, "0000100"},
            {8, 1, "0000111"},
            {9, 1, "0000101"},
            {0, 5, "00100110"},
            {0, 6, "00100001"},
            {1, 3, "00100101"},
            {3, 2, "00100100"},
            {10, 1, "00100111"},
            {11, 1, "00100011"},
            {12, 1, "00100010"},
            {13, 1, "00100000"},
            {0, 7, "0000001010"},
            {1, 4, "0000001100"},
            {2, 3, "0000001011"},
            {4, 2, "0000001111"},
            {5, 2, "0000001001"},
            {14, 1, "0000001110"},
            {15, 1, "0000001101"},
            {16, 1, "0000001000"},
            {0, 8, "000000011101"},
            {0, 9, "000000011000"},
            {0, 10, "000000010011"},
            {0, 11, "000000010000"},
            {1, 5, "000000011011"},
            {2, 4, "000000010100"},
            {3, 3, "000000011100"},
            {4, 3, "000000010010"},
            {6, 2, "000000011110"},
            {7, 2, "000000010101"},
            {8, 2, "000000010001"},
            {17, 1, "000000011111"},
            {18, 1, "000000011010"},
            {19, 1, "000000011001"},
            {20, 1, "000000010111"},
            {21, 1, "000000010110"},
            {0, 12, "0000000011010"},
            {0, 13, "0000000011001"},
            {0, 14, "0000000011000"},
            {0, 15, "0000000010111"},
            {1, 6, "0000000010110"},
            {1, 7, "0000000010101"},
            {2, 5, "0000000010100"},
            {3, 4, "0000000010011"},
            {5, 3, "0000000010010"},
            {9, 2, "0000000010001"},
            {10, 2, "0000000010000"},
            {22, 1, "0000000011111"},
            {23, 1, "0000000011110"},
            {24, 1, "0000000011101"},
            {25, 1, "0000000011100"},
            {26, 1, "0000000011011"},
            {0, 16, "00000000011111"},
            {0, 17, "00000000011110"},
            {0, 18, "00000000011101"},
            {0, 19, "00000000011100"},
            {0, 20, "00000000011011"},
            {0, 21, "00000000011010"},
            {0, 22, "00000000011001"},
            {0, 23, "00000000011000"},
            {0, 24, "00000000010111"},
            {0, 25, "00000000010110"},
            {0, 26, "00000000010101"},
            {0, 27, "00000000010100"},
            {0, 28, "00000000010011"},
            {0, 29, "00000000010010"},
            {0, 30, "00000000010001"},
            {0, 31, "00000000010000"},
            {0, 32, "000000000011000"},
            {0, 33, "000000000010111"},
            {0, 34, "000000000010110"},
            {0, 35, "000000000010101"},
            {0, 36, "000000000010100"},
            {0, 37, "000000000010011"},
            {0, 38, "000000000010010"},
            {0, 39, "000000000010001"},
            {0, 40, "000000000010000"},
            {1, 8, "000000000011111"},
            {1, 9, "000000000011110"},
            {1, 10, "000000000011101"},
            {1, 11, "000000000011100"},
            {1, 12, "000000000011011"},
            {1, 13, "000000000011010"},
            {1, 14, "000000000011001"},
            {1, 15, "0000000000010011"},
            {1, 16, "0000000000010010"},
            {1, 17, "0000000000010001"},
            {1, 18, "0000000000010000"},
            {6, 3, "0000000000010100"},
            {11, 2, "0000000000011010"},
            {12, 2, "0000000000011001"},
            {13, 2, "0000000000011000"},
            {14, 2, "0000000000010111"},
            {15, 2, "0000000000010110"},
            {16, 2, "0000000000010101"},
            {27, 1, "0000000000011111"},
            {28, 1, "0000000000011110"},
            {29, 1, "0000000000011101"},
            {30, 1, "0000000000011100"},
            {31, 1, "0000000000011011"},
        };
        constexpr int kAcCount = int(sizeof(kAc) / sizeof(kAc[0]));

        // The AC table as codes: for encoding by (run, level) and decoding by a 16-bit peek.
        struct AcTables
        {
            Code byRunLevel[32][41] = {}; // length 0: no code (escape)
            struct Entry
            {
                uint8_t run = 0, level = 0, length = 0;
            };
            std::vector<Entry> byPrefix; // 65536 entries: the code at the top of a 16-bit peek
            AcTables()
            {
                byPrefix.resize(65536);
                for (int i = 0; i < kAcCount; ++i)
                {
                    const Ac &a = kAc[i];
                    const int n = int(std::strlen(a.code));
                    uint16_t bits = 0;
                    for (int k = 0; k < n; ++k)
                        bits = uint16_t((bits << 1) | (a.code[k] == '1'));
                    byRunLevel[a.run][a.level] = {bits, uint8_t(n)};
                    const uint32_t first = uint32_t(bits) << (16 - n), count = 1u << (16 - n);
                    for (uint32_t v = 0; v < count; ++v)
                        byPrefix[first + v] = {a.run, a.level, uint8_t(n)};
                }
            }
        };
        const AcTables &acTables()
        {
            static const AcTables t;
            return t;
        }

        class BitWriter
        {
        public:
            void put(uint32_t bits, int n)
            {
                for (int i = n - 1; i >= 0; --i)
                {
                    acc_ = uint8_t((acc_ << 1) | ((bits >> i) & 1));
                    if (++count_ == 8)
                    {
                        out_.push_back(acc_);
                        acc_ = 0;
                        count_ = 0;
                    }
                }
            }
            void align()
            {
                if (count_)
                    put(0, 8 - count_);
            }
            std::vector<uint8_t> &bytes() { return out_; }

        private:
            std::vector<uint8_t> out_;
            uint8_t acc_ = 0;
            int count_ = 0;
        };

        class BitReader
        {
        public:
            BitReader(const uint8_t *data, size_t bytes) : data_(data), bits_(bytes * 8) {}
            uint32_t peek(int n) const
            {
                uint32_t v = 0;
                for (int i = 0; i < n; ++i)
                {
                    const size_t at = pos_ + size_t(i);
                    v = (v << 1) | (at < bits_ ? (data_[at >> 3] >> (7 - (at & 7))) & 1u : 0u);
                }
                return v;
            }
            uint32_t get(int n)
            {
                const uint32_t v = peek(n);
                pos_ += size_t(n);
                return v;
            }
            void skip(int n) { pos_ += size_t(n); }
            bool over() const { return pos_ > bits_; }
            size_t position() const { return pos_; }
            size_t size() const { return bits_; }

        private:
            const uint8_t *data_;
            size_t bits_, pos_ = 0;
        };

        constexpr double kPi = 3.14159265358979323846;

        // The 8x8 DCT basis (orthonormal): c[u][x] = a(u) cos((2x+1)u pi / 16).
        struct Basis
        {
            float c[8][8];
            Basis()
            {
                for (int u = 0; u < 8; ++u)
                    for (int x = 0; x < 8; ++x)
                        c[u][x] = float((u ? std::sqrt(0.25) : std::sqrt(0.125)) * std::cos((2 * x + 1) * u * kPi / 16));
            }
        };
        const Basis &basis()
        {
            static const Basis b;
            return b;
        }

        void forwardDct(const int16_t in[64], float out[64])
        {
            const Basis &b = basis();
            float t[64];
            for (int y = 0; y < 8; ++y)
                for (int u = 0; u < 8; ++u)
                {
                    float s = 0;
                    for (int x = 0; x < 8; ++x)
                        s += b.c[u][x] * float(in[y * 8 + x]);
                    t[y * 8 + u] = s;
                }
            for (int u = 0; u < 8; ++u)
                for (int v = 0; v < 8; ++v)
                {
                    float s = 0;
                    for (int y = 0; y < 8; ++y)
                        s += b.c[v][y] * t[y * 8 + u];
                    out[v * 8 + u] = s;
                }
        }

        void inverseDct(const int32_t in[64], int out[64])
        {
            const Basis &b = basis();
            float t[64];
            for (int v = 0; v < 8; ++v)
                for (int x = 0; x < 8; ++x)
                {
                    float s = 0;
                    for (int u = 0; u < 8; ++u)
                        s += b.c[u][x] * float(in[v * 8 + u]);
                    t[v * 8 + x] = s;
                }
            for (int x = 0; x < 8; ++x)
                for (int y = 0; y < 8; ++y)
                {
                    float s = 0;
                    for (int v = 0; v < 8; ++v)
                        s += b.c[v][y] * t[v * 8 + x];
                    out[y * 8 + x] = int(std::lround(s));
                }
        }

        int sizeOf(int v)
        {
            int n = 0;
            for (v = v < 0 ? -v : v; v; v >>= 1)
                ++n;
            return n;
        }

        // One block, MPEG-1 intra: DC as a difference from the predictor, AC as (run, level) codes of B.14.
        void encodeBlock(BitWriter &w, const float f[64], bool luma, int scale, int &predictor)
        {
            // DC: F(0,0) / 8 (8-bit precision), as a difference.
            const int dc = std::clamp(int(std::lround(f[0] / 8.0f)), 0, 255);
            const int diff = dc - predictor;
            predictor = dc;
            const int size = sizeOf(diff);
            const Code &c = luma ? kDcLuma[size] : kDcChroma[size];
            w.put(c.bits, c.length);
            if (size)
                w.put(uint32_t(diff > 0 ? diff : diff + (1 << size) - 1), size);
            // AC: level = 8 F / (scale W), rounded towards zero after a third (MPEG-1's intra quantiser).
            const AcTables &t = acTables();
            int run = 0;
            for (int k = 1; k < 64; ++k)
            {
                const float q = 8.0f * f[kZigzag[k]] / float(scale * kIntraMatrix[k]);
                int level = int(q + (q >= 0 ? 0.5f : -0.5f));
                level = std::clamp(level, -255, 255);
                if (!level)
                {
                    ++run;
                    continue;
                }
                const int a = level < 0 ? -level : level;
                const Code code = run < 32 && a <= 40 ? t.byRunLevel[run][a] : Code{}; // the rest: escape
                if (code.length)
                {
                    w.put(code.bits, code.length);
                    w.put(level < 0 ? 1u : 0u, 1);
                }
                else
                {
                    // MPEG-1 escape: 000001, 6-bit run, 8-bit level (16 bits past +-127).
                    w.put(0b000001, 6);
                    w.put(uint32_t(run), 6);
                    if (level >= -127 && level <= 127)
                        w.put(uint32_t(level) & 0xFFu, 8);
                    else if (level > 0)
                        w.put(uint32_t(level), 16);
                    else
                        w.put(0x8000u | (uint32_t(level + 256) & 0xFFu), 16);
                }
                run = 0;
            }
            w.put(0b10, 2); // end of block
        }

        // The picture's blocks as DCT coefficients, macroblock by macroblock (four Y, Cb, Cr), computed once.
        std::vector<float> transform(const Picture &p)
        {
            const int mbw = p.width / 16, mbh = p.height / 16, cw = p.width / 2;
            std::vector<float> out(size_t(mbw) * mbh * 6 * 64);
            int16_t block[64];
            float *o = out.data();
            for (int my = 0; my < mbh; ++my)
                for (int mx = 0; mx < mbw; ++mx)
                {
                    for (int b = 0; b < 6; ++b, o += 64)
                    {
                        if (b < 4)
                        {
                            const int x0 = mx * 16 + (b & 1) * 8, y0 = my * 16 + (b >> 1) * 8;
                            for (int y = 0; y < 8; ++y)
                                for (int x = 0; x < 8; ++x)
                                    block[y * 8 + x] = int16_t(p.y[size_t(y0 + y) * p.width + x0 + x]);
                        }
                        else
                        {
                            const std::vector<uint8_t> &plane = b == 5 ? p.cr : p.cb;
                            for (int y = 0; y < 8; ++y)
                                for (int x = 0; x < 8; ++x)
                                    block[y * 8 + x] = int16_t(plane[size_t(my * 8 + y) * cw + mx * 8 + x]);
                        }
                        forwardDct(block, o);
                    }
                }
            return out;
        }

        // The stream's body (after the flags byte), at a quantiser scale, MSB first.
        void encodeBody(BitWriter &w, const Picture &p, const std::vector<float> &coefficients, int scale)
        {
            const float *f = coefficients.data();
            int pred[3] = {128, 128, 128};
            const int mbw = p.width / 16, mbh = p.height / 16;
            for (int my = 0; my < mbh; ++my)
                for (int mx = 0; mx < mbw; ++mx)
                {
                    if (mx == 0 && my == 0)
                    {
                        w.put(0b01, 2); // intra with quantiser
                        w.put(uint32_t(scale), 5);
                    }
                    else
                    {
                        w.put(0b1, 1); // address increment 1
                        w.put(0b1, 1); // intra
                    }
                    for (int b = 0; b < 6; ++b, f += 64)
                        encodeBlock(w, f, b < 4, scale, pred[b < 4 ? 0 : b - 3]);
                }
        }

        // Macroblock address increment (B.1): the increment, 0 for stuffing, -1 for escape (+33), -2 for no code.
        int readAddressIncrement(BitReader &r)
        {
            if (r.peek(1))
            {
                r.skip(1);
                return 1;
            }
            static const struct
            {
                const char *code;
                int value;
            } table[] = {{"011", 2},          {"010", 3},          {"0011", 4},         {"0010", 5},
                         {"00011", 6},        {"00010", 7},        {"0000111", 8},      {"0000110", 9},
                         {"00001011", 10},    {"00001010", 11},    {"00001001", 12},    {"00001000", 13},
                         {"00000111", 14},    {"00000110", 15},    {"0000010111", 16},  {"0000010110", 17},
                         {"0000010101", 18},  {"0000010100", 19},  {"0000010011", 20},  {"0000010010", 21},
                         {"00000100011", 22}, {"00000100010", 23}, {"00000100001", 24}, {"00000100000", 25},
                         {"00000011111", 26}, {"00000011110", 27}, {"00000011101", 28}, {"00000011100", 29},
                         {"00000011011", 30}, {"00000011010", 31}, {"00000011001", 32}, {"00000011000", 33},
                         {"00000001111", 0},  {"00000001000", -1}};
            for (const auto &e : table)
            {
                const int n = int(std::strlen(e.code));
                uint32_t bits = 0;
                for (int k = 0; k < n; ++k)
                    bits = (bits << 1) | uint32_t(e.code[k] == '1');
                if (r.peek(n) == bits)
                {
                    r.skip(n);
                    return e.value;
                }
            }
            return -2;
        }

        struct Flags
        {
            int dcPrecision = 0;
            bool nonLinear = false, mpeg1 = true, intraVlc = false;
        };

        // Why the last decode stopped (lastFailure()).
        thread_local std::string g_failure;
        thread_local const char *g_why = "";

        bool decodeBlock(BitReader &r, const Flags &f, bool luma, int scale, int &predictor, int out[64])
        {
            // DC size.
            int size = -1;
            const Code *table = luma ? kDcLuma : kDcChroma;
            for (int s = 0; s < 12; ++s)
                if (r.peek(table[s].length) == table[s].bits)
                {
                    r.skip(table[s].length);
                    size = s;
                    break;
                }
            if (size < 0)
            {
                g_why = "no DC size code";
                return false;
            }
            int diff = 0;
            if (size)
            {
                const int v = int(r.get(size));
                diff = v < (1 << (size - 1)) ? v - (1 << size) + 1 : v;
            }
            predictor += diff;
            int32_t coef[64] = {};
            coef[0] = predictor << (3 - f.dcPrecision);
            const AcTables &t = acTables();
            const int qs = f.nonLinear ? kNonLinearScale[scale & 31] : scale * 2;
            int sum = coef[0];
            for (int k = 1;;)
            {
                if (r.peek(2) == 0b10)
                {
                    r.skip(2);
                    break;
                }
                int run = 0, level = 0;
                if (r.peek(6) == 0b000001)
                {
                    r.skip(6);
                    run = int(r.get(6));
                    if (f.mpeg1)
                    {
                        level = int(int8_t(r.get(8)));
                        if (level == -128)
                            level = int(r.get(8)) - 256;
                        else if (level == 0)
                            level = int(r.get(8));
                    }
                    else
                    {
                        level = int(r.get(12));
                        if (level & 0x800)
                            level -= 0x1000;
                    }
                }
                else
                {
                    const auto &e = t.byPrefix[r.peek(16)];
                    if (!e.length)
                    {
                        g_why = "no AC code";
                        return false;
                    }
                    r.skip(e.length);
                    run = e.run;
                    level = r.get(1) ? -int(e.level) : int(e.level);
                }
                k += run;
                if (k > 63 || r.over())
                {
                    g_why = r.over() ? "the stream ended" : "past coefficient 63";
                    return false;
                }
                // Dequantisation: MPEG-1 (scale * W * level / 8, made odd) or MPEG-2 (qs * W * level / 32).
                const int a = level < 0 ? -level : level;
                int v;
                if (f.mpeg1)
                {
                    v = (a * scale * kIntraMatrix[k]) >> 3;
                    if (v)
                        v = (v - 1) | 1;
                }
                else
                    v = (a * qs * kIntraMatrix[k]) >> 4;
                v = std::min(v, 2047);
                coef[kZigzag[k]] = level < 0 ? -v : v;
                sum += coef[kZigzag[k]];
                ++k;
            }
            if (!f.mpeg1 && !(sum & 1))
                coef[63] ^= 1; // MPEG-2's mismatch control
            inverseDct(coef, out);
            g_why = "the stream ended";
            return !r.over();
        }

        void put8x8(std::vector<uint8_t> &plane, int stride, int x0, int y0, const int v[64])
        {
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; ++x)
                    plane[size_t(y0 + y) * stride + x0 + x] = uint8_t(std::clamp(v[y * 8 + x], 0, 255));
        }
    } // namespace

    void Picture::resize(int w, int h)
    {
        width = w;
        height = h;
        y.assign(size_t(w) * h, 128);
        cb.assign(size_t(w / 2) * (h / 2), 128);
        cr.assign(size_t(w / 2) * (h / 2), 128);
    }

    std::vector<uint8_t> encode(const Picture &p, size_t targetBytes, int *usedScale)
    {
        const std::vector<float> coefficients = transform(p);
        for (int scale = 2;; scale += scale < 8 ? 1 : 2)
        {
            scale = std::min(scale, 31);
            BitWriter w;
            w.put(0x80, 8); // flags: MPEG-1, 8-bit DC, zigzag, table zero, linear scale
            encodeBody(w, p, coefficients, scale);
            w.align();
            if (w.bytes().size() <= targetBytes || scale == 31)
            {
                if (usedScale)
                    *usedScale = scale;
                return std::move(w.bytes());
            }
        }
    }

    bool decode(const uint8_t *stream, size_t bytes, Picture &p)
    {
        if (!bytes || p.width < 16 || p.height < 16)
            return false;
        BitReader r(stream, bytes);
        const uint32_t flags = r.get(8);
        Flags f;
        f.dcPrecision = int(flags & 3);
        f.intraVlc = (flags >> 3) & 1;
        f.nonLinear = (flags >> 4) & 1;
        f.mpeg1 = (flags >> 7) & 1;
        if (f.intraVlc)
        {
            static bool told = false;
            if (!told)
                std::fprintf(stderr, "[eyetoy:ipum] a stream with the intra VLC format (table one): not decoded\n");
            told = true;
            return false;
        }
        const int mbw = p.width / 16, mbh = p.height / 16, cw = p.width / 2;
        int scale = 1;
        const int reset = 1 << (7 + f.dcPrecision);
        g_failure.clear();
        int failX = 0, failY = 0, failBlock = -1;
        auto fail = [&](const char *why) {
            char text[160];
            std::snprintf(text, sizeof text, "macroblock (%d, %d) of %dx%d, block %d, bit %zu of %zu: %s", failX, failY,
                          mbw, mbh, failBlock, r.position(), r.size(), why);
            g_failure = text;
            return false;
        };
        int pred[3] = {reset, reset, reset};
        int block[64];
        // The camera's own streams skip macroblocks (an address increment past 1): those keep what the picture held,
        // and the DC predictors start again after them, as in MPEG.
        for (int index = 0; index < mbw * mbh; ++index)
            {
                if (index)
                {
                    int inc = 0, step;
                    while ((step = readAddressIncrement(r)) == 0 || step == -1) // stuffing; escape: 33 more
                        if (step == -1)
                            inc += 33;
                    if (step < 0)
                    {
                        failX = index % mbw;
                        failY = index / mbw;
                        failBlock = -1;
                        return fail("no address increment code");
                    }
                    inc += step;
                    if (inc > 1)
                    {
                        pred[0] = pred[1] = pred[2] = reset;
                        index += inc - 1;
                        if (index >= mbw * mbh)
                            return fail("an address increment past the picture");
                    }
                }
                const int mx = index % mbw, my = index / mbw;
                failX = mx;
                failY = my;
                failBlock = -1;
                // Macroblock type (B.2, I pictures): 1 intra, 01 intra with quantiser (the first: always read).
                bool quant;
                if (r.peek(1))
                {
                    r.skip(1);
                    quant = false;
                }
                else if (r.peek(2) == 0b01)
                {
                    r.skip(2);
                    quant = true;
                }
                else
                    return fail("no macroblock type code");
                if (mx == 0 && my == 0)
                    scale = int(r.get(5));
                else if (quant)
                    scale = int(r.get(5)); // not in the camera's streams: the game would not read it either
                for (int b = 0; b < 4; ++b)
                {
                    failBlock = b;
                    if (!decodeBlock(r, f, true, scale, pred[0], block))
                        return fail(g_why);
                    put8x8(p.y, p.width, mx * 16 + (b & 1) * 8, my * 16 + (b >> 1) * 8, block);
                }
                failBlock = 4;
                if (!decodeBlock(r, f, false, scale, pred[1], block))
                    return fail(g_why);
                put8x8(p.cb, cw, mx * 8, my * 8, block);
                failBlock = 5;
                if (!decodeBlock(r, f, false, scale, pred[2], block))
                    return fail(g_why);
                put8x8(p.cr, cw, mx * 8, my * 8, block);
            }
        return true;
    }

    std::string lastFailure() { return g_failure; }

    std::vector<uint8_t> toMpeg1(const std::vector<uint8_t> &stream, int width, int height)
    {
        BitWriter w;
        // Sequence header: size, 1:1, 30 frames/s, variable rate, no matrices.
        w.put(0x000001B3, 32);
        w.put(uint32_t(width), 12);
        w.put(uint32_t(height), 12);
        w.put(1, 4);
        w.put(5, 4);
        w.put(0x3FFFF, 18);
        w.put(1, 1);
        w.put(20, 10);
        w.put(0, 1);
        w.put(0, 1);
        w.put(0, 1);
        // GOP: time 0, closed.
        w.put(0x000001B8, 32);
        w.put(0, 1);
        w.put(0, 5);
        w.put(0, 6);
        w.put(1, 1);
        w.put(0, 6);
        w.put(0, 6);
        w.put(1, 1);
        w.put(0, 1);
        w.align();
        // Picture: I, no extra.
        w.put(0x00000100, 32);
        w.put(0, 10);
        w.put(1, 3);
        w.put(0xFFFF, 16);
        w.put(0, 1);
        w.align();
        // One slice from row 1: the stream's quantiser (its first macroblock sets it again), address increment 1,
        // then the stream's macroblocks as they are.
        BitReader r(stream.data(), stream.size());
        r.skip(8);
        BitReader peek = r;
        peek.skip(2);
        w.put(0x00000101, 32);
        w.put(peek.get(5), 5);
        w.put(0, 1);
        w.put(1, 1);
        for (size_t i = 8; i < stream.size() * 8; ++i)
            w.put(r.get(1), 1);
        w.align();
        w.put(0x000001B7, 32);
        return std::move(w.bytes());
    }
} // namespace eyetoy::ipum
