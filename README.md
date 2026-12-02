<img src="docs/branding/eyetoy_banner.png" alt="EyeToy: Play, native PC port by The Bozos" width="100%">

<div align="center">

# EyeToy_Recomp

**A native PC port of *EyeToy: Play* (NTSC-U, `SCUS-97319`), made by statically recompiling the game's PlayStation 2 code to C++. Windows first; Linux later.**<br>
Built on [BozoEngine](https://github.com/TheBozos/BozoEngine), The Bozos' own toolchain: the game's EE code recompiled to C++, every library and kernel call it makes answered by native code. No PS2 hardware model at any level: no GS, VU, VIF/GIF, DMA, IOP or SPU2.

![Platform](https://img.shields.io/badge/platform-Windows%20(Linux%20later)-1b8cff)
![Compiler](https://img.shields.io/badge/compiler-GCC%20%7C%20Clang-1b8cff)
![Based on](https://img.shields.io/badge/based%20on-BozoEngine-17a35b)
![Status](https://img.shields.io/badge/status-early%20bring--up-e0a100)

</div>

> [!IMPORTANT]
> No game files are included: no ELF, IRX modules, archives, audio streams, or code generated from them.
> You need **your own copy** of the North American release, PS2 ID **`SCUS-97319`**. The port is built against that
> disc's executable:
>
> | File | SHA-1 |
> |---|---|
> | `SCUS_973.19` | `aeba6ae74e01512616f09358543472887563c6e9` |

## Status

**Early bring-up: nothing is drawn yet.** The headless runner plays the game's logic with no picture: it boots
through the IOP set-up, sound driver and file system, plays past the intro movies (not decoded yet: each ends at
once), reaches the **main menu** (the hub) with a simulated camera, and a scripted controller walks the hub's menus
into a mini-game. Every frame's drawing is already read natively from the game's display lists; turning it into
pictures is the next stage. There is no window build yet.

| Milestone | |
|---|:---:|
| Disc layout, executable sections, IOP modules and `DATA.WAD`'s index mapped | ✅ |
| Whole program recompiled by bozo-recomp: 7,767 functions, no untranslated instruction (the executable keeps its symbols) | ✅ |
| Headless runner (`eyetoy-headless`) linked against BozoEngine 0.7.5 | ✅ |
| The game's files read natively from `DATA.WAD` on your disc (WADLINK's protocol answered) | ✅ |
| Sound driver (Sony's LIBSD, SDRDRV, MultiStream `MSTR61D`) compiled to C++ from the disc; sound banks load, untested for sound | 🔧 |
| Boots to the main menu (the hub) and into a mini-game, headless, with a simulated camera | ✅ |
| The frame's display lists (VIF1 and GIF chains) read natively | ✅ |
| Drawing: the loading screen, logos, menus (native renderer) | 🔧 |
| Movies (the intro, the hub's): decoded natively | ⏳ |
| Window build (`eyetoy`), controller input, memory cards | ⏳ |
| **The camera**: a simulated camera (a plain grey picture for now: enough for the menus' "camera attached" checks) | 🔧 |
| The camera: moving test pictures, a recorded clip, then a PC webcam (opened only when the game asks, shown on screen) | ⏳ |
| Mini-games playable | ⏳ |
| Save states, player release | ⏳ |
| Linux build | ⏳ |

✅ works · 🔧 in progress · ⏳ not reached yet

## Building

You need your own disc image. On Windows, from an MSYS2 UCRT64 shell with GCC, CMake and Ninja:

```bash
git clone https://github.com/TheBozos/EyeToy_Recomp.git
cd EyeToy_Recomp
cmake -P cmake/bozo_engine_fetch.cmake             # the pinned BozoEngine release into BozoEngine/
scripts/extract_iso.sh "/path/to/your/disc.iso"   # the disc's files into game/ (checks the executable's SHA-1)
scripts/build_runtime.sh                           # builds eyetoy-headless (pass -DEYETOY_ISO=<your iso>)
scripts/run.sh --frames 3600                       # the headless runner (EYETOY_CAMERA=none|synthetic)
```

See [docs/RECOMP_NOTES.md](docs/RECOMP_NOTES.md) for how the port is made and what each stage found.

## Credits

Made by The Bozos (boubou666, Arzaroth) on [BozoEngine](https://github.com/TheBozos/BozoEngine). *EyeToy: Play* belongs to its
publisher and developer; this project contains none of their files.

## License

MIT, for the files in this repository (see [LICENSE](LICENSE)). The game is not included.
