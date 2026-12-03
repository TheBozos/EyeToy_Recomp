// The EyeToy's compressed camera frames ("ipum" packets), encoded and decoded natively (runtime/eyetoy_ipum.cpp).
//
// The camera hands the game its pictures as "ipum" packets; the game decodes them on the IPU (ipu_decompressYCrCb
// 0x15de80) and keeps them whole in its video messages. A packet: "ipum" (0x6d757069) at +0, its size in bytes
// (header included) at +4, +8 and +0xc unused, the stream from +0x10. The stream: one flags byte (the IPU_CTRL bits
// 16-23 the game sets: bits 0-1 intra DC precision, 2 alternate scan (the game clears it), 3 intra VLC format, 4
// q scale type, 7 MPEG-1), then the picture's macroblocks in raster order as one MPEG intra slice body: the first
// macroblock's type (01: intra with quantiser) and 5-bit quantiser scale, then for each later one its address increment
// and type (1: intra); each with its six blocks (four Y, Cb, Cr: 4:2:0), DC predictors running across the picture.
// The quantiser matrix is MPEG's default intra matrix (sceIpuInit loads it).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace eyetoy::ipum
{
    // A picture in 4:2:0: Y width x height, Cb and Cr (width/2) x (height/2); width and height multiples of 16.
    struct Picture
    {
        int width = 0, height = 0;
        std::vector<uint8_t> y, cb, cr;
        void resize(int w, int h);
    };

    // The stream after the packet header (flags byte first). `targetBytes`: the encoder raises the quantiser scale
    // until the stream fits (or the scale reaches 31). Encoded as MPEG-1 (flags 0x80).
    std::vector<uint8_t> encode(const Picture &p, size_t targetBytes, int *usedScale = nullptr);

    // Decodes a stream into `p` (sized by the caller: its width and height say how many macroblocks). False when the
    // stream ends early or holds a code the decoder does not know (the rest of the picture is left as it was).
    bool decode(const uint8_t *stream, size_t bytes, Picture &p);
    // Where and why the last decode on this thread stopped (empty after a whole one).
    std::string lastFailure();

    // The MPEG-1 elementary stream of one picture (a sequence header, a GOP, an I picture, one slice): the same
    // macroblocks, for checking the codec against another decoder (tools/ipum_check.cpp).
    std::vector<uint8_t> toMpeg1(const std::vector<uint8_t> &stream, int width, int height);
} // namespace eyetoy::ipum
