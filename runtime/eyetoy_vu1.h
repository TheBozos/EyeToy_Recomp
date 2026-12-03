// EyeToy: Play's VIF1 stream read as data and its VU1 programs answered natively (runtime/eyetoy_vu1.cpp).
#pragma once
#include <cstddef>
#include <cstdint>

namespace bozo::state { class Archive; }

namespace eyetoy::vu1
{
    // A step's VIF1 codes (the chain's tags' upper halves and payloads, as the channel sends them with TTE): DIRECT
    // payloads go to the GIF translator (runtime/eyetoy_gs.cpp), UNPACK fills VU1's data memory, MSCAL / MSCALF /
    // MSCNT start a program, answered natively.
    void stream(const uint8_t *data, size_t bytes);
    // EYETOY_TRACE_VU1=1: the program starts by image and entry, answered or not, every 300 frames.
    void report(uint64_t frame);
    // A save state's part: VIF1's registers, VU1's memories, the uploads and their kinds, the registers the programs
    // keep between starts.
    void serialize(bozo::state::Archive &a);
}
