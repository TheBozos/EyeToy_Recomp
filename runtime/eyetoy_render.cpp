// EyeToy: Play's drawing, native. The game's renderer (Renderer, DisplayList, DmaSync: all named in the executable)
// builds DMA chains for VIF1/VU1 and the GIF; the port answers them at the game's own functions, with no GS, VU1, VIF or
// GIF modelled (docs/RECOMP_NOTES.md, "Drawing"). Work in progress: the first answers the boot needs.
#include "eyetoy_port.h"
#include "bozo/ee/dispatcher.h"

namespace eyetoy
{
    namespace
    {
        // DmaSync::Sync_Vu1_Gif_GS() 0x124fc0: spins until VU1 is idle (VPU-STAT bit 8, cfc2 $29), the GIF's paths are
        // idle (GIF_STAT & 0x1f000fc0) and the GS's FIFO is empty (CSR bits 14-15), counting the spins at 0x3c3f70..78.
        // No VU1, GIF or GS is modelled: a transfer the game starts is complete for the native renderer as it is
        // started, so there is nothing to wait for.
        void syncVu1GifGs(uint8_t *, R5900Context *ctx, Runtime *)
        {
            ctx->pc = ctx->r[31].uw[0];
        }
    } // namespace

    void installRender(bozo::port::Registry &r)
    {
        r.registerFunction(0x124fc0, syncVu1GifGs); // DmaSync::Sync_Vu1_Gif_GS
    }
} // namespace eyetoy
