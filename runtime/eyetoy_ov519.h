// The EyeToy read natively on Windows, through WinUSB (runtime/eyetoy_winusb_setup.h binds it). The camera is set up
// as the game's own IOP driver does it (OV519.IRX on the disc, read for its register writes: camera_init,
// set_frame_rate, camera_set_mode, set_auto_compression), and its frames are put together from the isochronous stream
// as that driver's usb_data_ready does: they are the "ipum" packets the game decodes (runtime/eyetoy_ipum.h), straight
// from the camera's own compression engine. The camera's LED is lit while it is open.
#pragma once
#include "eyetoy_ipum.h"
#include <cstdint>
#include <string>
#include <vector>

namespace eyetoy::ov519
{
    // Opens the EyeToy and starts it at width x height (320 x 240 or 160 x 112) and `fps` frames a second.
    bool open(int width, int height, int fps, std::string &error);
    void close();
    bool isOpen();

    // The newest whole packet since the last call ("ipum" at +0, its length at +4, the stream from +0x10); false when
    // none came. `picture` gets the newest picture decoded from the stream (decoded on the reader's own thread, so the
    // game's thread does no decoding); left alone until one decodes. `sequence` counts the camera's frames.
    bool latestPacket(std::vector<uint8_t> &packet, ipum::Picture *picture = nullptr, uint32_t *sequence = nullptr);

    // Counters for a trace: frames whole, frames dropped (a marker missing), isochronous packets in error.
    struct Stats
    {
        uint64_t frames = 0, dropped = 0, badPackets = 0, bytes = 0;
        uint64_t packets = 0, emptyPackets = 0, unevenPackets = 0, paddingChunks = 0, longestPacket = 0;
        uint64_t undecoded = 0; // whole packets the decoder refused (the picture kept the previous one)
    };
    Stats stats();
} // namespace eyetoy::ov519
