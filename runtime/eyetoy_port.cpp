// EyeToy: Play's native port boundary. No hardware execution or interpreter fallback.
//
// Overrides: each registerFunction(0x...) below is listed for bozo-externals by tools/eyetoy_overrides_list.py, so a
// direct call in the generated code reaches the port's function. Native instruction sites: each
// `case 0x...u: // native site` line is listed as a "native 0xADDR" external. docs/RECOMP_NOTES.md says why each one is
// there. The overrides live with what they answer (runtime/eyetoy_camera.cpp: the camera;
// runtime/eyetoy_render.cpp: the drawing).
#include "eyetoy_port.h"
#include "bozo/ee/dispatcher.h"

namespace eyetoy
{
    namespace
    {
        bozo::libs::Libraries *g_libraries = nullptr;
    } // namespace

    void setLibraries(bozo::libs::Libraries *libraries) { g_libraries = libraries; }
    bozo::libs::Libraries *libraries() { return g_libraries; }

    void install(Runtime &rt, bozo::port::Registry &registry)
    {
        installCamera(rt, registry);
        installRender(rt, registry);
        installTrace(registry);
        installMovie(rt, registry);
        installThreads(registry);
        installMemoryCards(registry);
    }
} // namespace eyetoy
