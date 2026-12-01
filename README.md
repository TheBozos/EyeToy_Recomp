<img src="docs/branding/eyetoy_banner.png" alt="EyeToy: Play, native PC port by The Bozos" width="100%">

<div align="center">

# EyeToy_Recomp

**A native PC port of *EyeToy: Play* (NTSC-U, `SCUS-97319`), made by statically recompiling the game's PlayStation 2 code to C++. Windows first; Linux later.**<br>
Built on [BozoEngine](https://github.com/TheBozos/BozoEngine), The Bozos' own toolchain: the game's EE code recompiled to C++, every library and kernel call it makes answered by native code. No PS2 hardware model at any level: no GS, VU, VIF/GIF, DMA, IOP or SPU2.

![Platform](https://img.shields.io/badge/platform-Windows%20(Linux%20later)-1b8cff)
![Compiler](https://img.shields.io/badge/compiler-GCC%20%7C%20Clang-1b8cff)
![Based on](https://img.shields.io/badge/based%20on-BozoEngine-17a35b)
![Status](https://img.shields.io/badge/status-starting-e0a100)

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

| Milestone | |
|---|:---:|
| Disc layout, executable sections and IOP modules mapped | ⏳ |
| Whole program recompiled by bozo-recomp | ⏳ |
| Library symbol map for the executable | ⏳ |
| Port build (`eyetoy-headless`, `eyetoy`) linked against BozoEngine | ⏳ |
| Boot, memory-card check, logos | ⏳ |
| Title screen and menus | ⏳ |
| Gameplay | ⏳ |
| Save states, memory-card saves | ⏳ |
| Linux build | ⏳ |

## Building

You need your own disc image. On Windows, from an MSYS2 UCRT64 shell with GCC, CMake and Ninja:

```bash
git clone --recurse-submodules https://github.com/TheBozos/EyeToy_Recomp.git
cd EyeToy_Recomp
scripts/extract_iso.sh "/path/to/your/disc.iso"   # the disc's files into game/ (checks the executable's SHA-1)
scripts/build_runtime.sh                           # builds eyetoy-headless and eyetoy
scripts/run.sh --frames 600                        # the headless runner
```

See [docs/RECOMP_NOTES.md](docs/RECOMP_NOTES.md) for how the port is made and what each stage found.

## Credits

Made by The Bozos (boubou666, Arzaroth) on [BozoEngine](https://github.com/TheBozos/BozoEngine). *EyeToy: Play* belongs to its
publisher and developer; this project contains none of their files.

## License

MIT, for the files in this repository (see [LICENSE](LICENSE)). The game is not included.
