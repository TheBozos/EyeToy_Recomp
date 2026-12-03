<img src="docs/branding/eyetoy_banner.png" alt="EyeToy: Play, native PC port by The Bozos" width="100%">

<div align="center">

# EyeToy_Recomp

**A native PC port of *EyeToy: Play* (NTSC-U, `SCUS-97319`), made by statically recompiling the game's PlayStation 2 code to C++. Windows first; Linux builds and runs, its camera not tried yet.**<br>
Built on [BozoEngine](https://github.com/TheBozos/BozoEngine), The Bozos' own toolchain: the game's EE code recompiled to C++, every library and kernel call it makes answered by native code. No PS2 hardware model at any level: no GS, VU, VIF/GIF, DMA, IOP or SPU2.

![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Linux%20(early)-1b8cff)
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

**Playable from boot to every mini-game, tested with a simulated camera.** The game boots through its IOP set-up,
sound driver and file system, plays its intro movies (decoded natively, picture and sound), reaches the **main menu**
and runs all twelve mini-games with their music and the Playroom's fourteen camera effects. Its 2D (menus, text,
icons, the camera's picture) and its 3D (the logo, the mascot, the mini-games' models, skinned characters, particles) are drawn natively from the game's own display
lists, VU1's programs answered in C++. The window build plays at full speed with sound and the PC's keyboard or
gamepad. The menus and games are made for the camera: they are tested with a moving test camera and a recorded clip,
and **the original EyeToy works**, read natively over USB (Windows needs no extra driver download: the game binds
Microsoft's own WinUSB to the camera on its first run, after one Windows prompt). Beat Freak and Wishi Washi have been
played by hand with it.

### Screenshots

Captured by `eyetoy --hidden` with the simulated camera (a plain grey picture) or a generated clip (FFmpeg's test
pattern): no real camera is ever opened.

| | |
|:---:|:---:|
| ![The main menu: the EyeToy Play logo and its mascot in 3D](docs/screenshots/hub_start.png) | ![Choosing a character](docs/screenshots/character_select.png) |
| The main menu: the logo and its mascot in 3D | Choosing a character |
| ![Choosing a difficulty](docs/screenshots/difficulty_select.png) | ![Beat Freak's countdown, its speakers in 3D](docs/screenshots/beatfreak_countdown.png) |
| Choosing a difficulty | Beat Freak's countdown, its speakers in 3D |
| ![The intro movie, decoded natively](docs/screenshots/intro_movie.png) | ![Beat Freak: the dancers, skinned natively](docs/screenshots/beatfreak_dancers.png) |
| The intro movie, decoded natively | Beat Freak: the dancers, skinned natively |
| ![Kung Foo: round 1, the pagodas and the ninjas](docs/screenshots/kungfoo_round1.png) | ![Wishi Washi: the test camera's picture wiped clean](docs/screenshots/wishiwashi_wipe.png) |
| Kung Foo: round 1 | Wishi Washi: wiping with the simulated camera |
| ![Soccer Craze: the ball between the buildings](docs/screenshots/soccercraze_ball.png) | ![Boxing Chump: round 1, the robot and the crowd](docs/screenshots/boxingchump_round1.png) |
| Soccer Craze: the ball in play | Boxing Chump: round 1 |
| ![Slap Stream: the clouds, drawn as sprites](docs/screenshots/slapstream_clouds.png) | ![Disco Stars: the dancer under the lights](docs/screenshots/discostars_dance.png) |
| Slap Stream: the clouds are VU1 sprites | Disco Stars |
| ![Rocket Rumble: the countdown in a firework burst](docs/screenshots/rocketrumble_countdown.png) | ![The hub with a recorded clip as the camera: FFmpeg's test pattern](docs/screenshots/hub_clip.png) |
| Rocket Rumble: a firework burst (VU1's random register) | A recorded clip as the camera (FFmpeg's test pattern, mirrored) |
| ![The Playroom's menu over the clip camera](docs/screenshots/playroom_menu.png) | ![The Playroom's Underwater effect: the clip waving, fish and bubbles](docs/screenshots/playroom_underwater.png) |
| The Playroom's menu | The Playroom: Underwater |
| ![A video message played back: the clip camera's frames, compressed and decoded natively](docs/screenshots/video_message_playback.png) | |
| A video message played back (its frames compressed and decoded natively) | |

| Milestone | |
|---|:---:|
| Disc layout, executable sections, IOP modules and `DATA.WAD`'s index mapped | ✅ |
| Whole program recompiled by bozo-recomp: 7,767 functions, no untranslated instruction (the executable keeps its symbols) | ✅ |
| Headless runner (`eyetoy-headless`) linked against BozoEngine 0.7.5 | ✅ |
| The game's files read natively from `DATA.WAD` on your disc (WADLINK's protocol answered) | ✅ |
| Sound driver (Sony's LIBSD, SDRDRV, MultiStream `MSTR61D`) compiled to C++ from the disc: sound effects play | ✅ |
| Boots to the main menu (the hub) and into a mini-game, headless, with a simulated camera | ✅ |
| All twelve mini-games reached and drawn: Beat Freak, Kung Foo, Wishi Washi, Soccer Craze, Boxing Chump, UFO Juggler, Slap Stream, Plate Spinner, Disco Stars, Ghost Catcher, Mirror Time, Rocket Rumble (scripted walks in `tools/pads`; played with the pad and a simulated camera, not by hand) | ✅ |
| The frame's display lists (VIF1 and GIF chains) read natively | ✅ |
| Drawing: the 2D (menus, text, icons, the camera picture) from the game's display lists | ✅ |
| Drawing: the 3D (VU1's programs answered natively): models, the logo, the mascot | ✅ |
| Drawing: render-to-texture (Beat Freak's fade-in shockwave over the previous frame), reproducible hidden-window captures | ✅ |
| Drawing: skinned models (Beat Freak's dancers: VU1's skinning answered natively) | ✅ |
| Drawing: particles (VU1's sprite and burst programs answered natively) | ✅ |
| Sound: streamed music and dialogue (`.MIB`), read from `DATA.WAD` by sector (recorded in the hub and all twelve mini-games) | ✅ |
| Movies (the intro, the hub's): decoded natively from the disc's PSS files, picture and sound | ✅ |
| Window build (`eyetoy`): the picture, sound, keyboard / gamepad (BozoEngine's input.ini), hidden-window captures | ✅ |
| Memory cards kept on disk (the user folder, `%APPDATA%\EyeToy_Recomp`): the progress file and profiles survive a restart, and a save over the progress file succeeds | ✅ |
| Video messages: recorded from the camera (its compressed "ipum" frames encoded natively), played back (decoded natively, no IPU), saved to the memory card and loaded back after a restart ("Message Received") | ✅ |
| **The camera**: a simulated camera (a plain grey picture: enough for the menus' "camera attached" checks) | ✅ |
| The camera: a moving test picture (a synthetic hand waving where asked) drives the game's motion buttons, headless | ✅ |
| The camera: a recorded clip (`EYETOY_CAMERA=clip:FILE`: a `.y4m`, or any video Windows plays) drives the menus and the games | ✅ |
| **The EyeToy itself** (USB, Windows): read natively as the game's own IOP driver does (OV519 set-up, its compressed frames decoded on the PC); WinUSB bound on the first run after one Windows prompt; used automatically when plugged in | ✅ |
| The camera: a PC webcam (`EYETOY_CAMERA=webcam`, window build only): written, not tried yet | 🔧 |
| Mini-games playable: all eleven walks score from a moving video as the camera (FFmpeg's test pattern); Beat Freak and Wishi Washi played by hand with the EyeToy | 🔧 |
| The Playroom: all fourteen camera effects reached from the main menu and drawn over a clip camera; covering the lens goes back to the hub | ✅ |
| Save states (`--save-state` / `--load-state`: the sound driver, VU1 and the GS saved with the game) | ✅ |
| Full speed: the hub and the mini-games above 60 frames/s with the renderer (measured in hidden-window runs on one PC) | ✅ |
| Player release (Windows): `EyeToy Launcher.exe` prepares the game from your disc with the bundled build kit, then starts it; a test zip built from the release tooling, prepared offline from the disc; its pictures match the development build's byte for byte; the launcher clicked through by hand (Prepare in 5 min 19 s, Play with the EyeToy). Not published yet | 🔧 |
| Linux build: compiles and runs (Ubuntu under WSL); its pictures match Windows'. The EyeToy and webcams through Video4Linux2 (the kernel's gspca_ov519 for the EyeToy): written, not tried on a real Linux PC yet | 🔧 |

✅ works · 🔧 in progress · ⏳ not reached yet

## Playing (Windows)

No release is published yet. When one is: download `EyeToy_Recomp-<version>-bozo.zip` from the
[releases](https://github.com/TheBozos/EyeToy_Recomp/releases), unzip it anywhere outside "Program Files", run
`EyeToy Launcher.exe`, pick your disc image of the USA release (SCUS-97319), **Prepare the game** (a few minutes, once,
on your PC: the zip holds the code, a compiler and the tools, nothing of the game), then **Play** with your EyeToy
plugged in. The zip's `README.txt` says the rest.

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

On Linux the same steps build it (tried on Ubuntu under WSL so far), with GCC, CMake, Ninja, pkg-config, Python 3,
`bsdtar` (libarchive-tools), SDL3's usual X11 / Wayland development packages, and FFmpeg's `libavcodec-dev` (the movies,
and the EyeToy's pictures: the kernel's gspca_ov519 driver serves them as JPEG). The camera there is untested.

See [docs/RECOMP_NOTES.md](docs/RECOMP_NOTES.md) for how the port is made and what each stage found.

## Credits

Made by The Bozos (boubou666, Arzaroth) on [BozoEngine](https://github.com/TheBozos/BozoEngine). *EyeToy: Play* belongs to its
publisher and developer; this project contains none of their files.

## License

MIT, for the files in this repository (see [LICENSE](LICENSE)). The game is not included.
