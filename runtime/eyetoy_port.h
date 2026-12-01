// EyeToy: Play's native port boundary.
#pragma once
#include "bozo/libs/libraries.h"
#include "bozo/port.h"
#include <cstdint>

namespace eyetoy
{
    // The port's overrides (registerFunction by address) and native instruction sites (runtime/eyetoy_port.cpp).
    void install(Runtime &rt, bozo::port::Registry &registry);
    // The engine's libraries, for the port's handlers (set by the runner before install).
    void setLibraries(bozo::libs::Libraries *libraries);
    bozo::libs::Libraries *libraries();
    // WADLINK.IRX's RPC server: DATA.WAD's files from the disc (runtime/eyetoy_wad.cpp).
    void installWad(bozo::libs::Libraries &libraries);
} // namespace eyetoy
