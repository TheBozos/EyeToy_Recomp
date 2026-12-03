// EyeToy: Play's GIF packets drawn natively (runtime/eyetoy_gs.cpp): the game's display lists read as data, their
// primitives drawn by BozoEngine's renderer (docs/RECOMP_NOTES.md, "Drawing").
#pragma once
#include <cstdint>
#include <cstddef>

namespace bozo::state { class Archive; }

namespace eyetoy::gs
{
    // A frame's drawing: begin, the packets in the order the GS takes them, end (publishes the frame).
    void beginFrame();
    // GIF packets (PATH3: the GIF channel's chain; PATH2: VIF1's DIRECT payloads): tags and their data.
    void packets(const uint8_t *data, size_t bytes);
    void endFrame();
    // EYETOY_TRACE_GS=1: a line per frame (primitives, batches, textures decoded, uploads).
    void report(uint64_t frame);
    // A save state's part: the GS's memory and registers, the screens learnt. The texture cache is rebuilt on load.
    void serialize(bozo::state::Archive &a);
}
