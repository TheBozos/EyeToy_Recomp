# EyeToy_Recomp: notes

How the port of *EyeToy: Play* (NTSC-U, `SCUS-97319`) is made, stage by stage, and what each stage found. Written as the
work goes, so the next session can pick up cold.

## The disc

- `SYSTEM.CNF`: `BOOT2 = cdrom0:\SCUS_973.19;1`, `VER = 1.00`, `VMODE = NTSC`.
- Serial `SCUS-97319`, executable `SCUS_973.19` (4,810,020 bytes), SHA-1 `aeba6ae74e01512616f09358543472887563c6e9`
  (`scripts/extract_iso.sh` refuses any other).
- Root: `SCUS_973.19`, `DATA.WAD` (603,600,896 bytes, the game's data), `MOVIES/` (`HOWNTSC1/2.PSS`, the "how to"
  movies; `SPNTSC1/2.PSS`), `MODULES/`: `IOPRP253.IMG`, `LIBSD`, `MCMAN`, `MCSERV`, `MSTR61D` ("multi_streamer"),
  `OV519` (the EyeToy camera and its microphone), `PADMAN`, `SDRDRV`, `SIO2MAN`, `USBD`, `WADLINK` (the `wadlink0:`
  device over `DATA.WAD`). The ELF also names `MODULES/OV511.IRX` (the older camera; not on this disc) and `mem2mb.irx`.

## The executable

- **Not stripped**: a full `.symtab` (22,978 symbols, 7,754 functions, C++ names mangled the Metrowerks way, e.g.
  `Update__6VisionFv`) and the relocations (`.relmain`). A **Metrowerks CodeWarrior** build (`.mwcats` section). No
  symbol map from other games is needed.
- One PROGBITS section `main`, `0x100000`..`0x3ba180`, holding code *and* data; `heap` at `0x472780` (NOBITS). Code
  symbols run to `0x3b56c0`, the static constructors (`__sinit_*.cpp`) sit at `0x37d300`.. after the data.
- First trial (bozo-recomp of engine 0.7.4, run on the ELF as it is): 11,495 functions, 619,537 instructions, 835
  untranslated (833 unknown words, `pdivuw`, `tlbr`) and 444 warnings. The data inside `main` is taken as code (576
  "functions" from `0x365000` up, at odd addresses: the data's own labels).
- **The fix, `tools/eyetoy_prepare.py`**: the linker's section symbols (`STT_SECTION` `.text`, `.vutext`, `.data`,
  `.rodata`; their sizes are 0, their addresses are not) give the real layout, and `main` is replaced by five sections
  over the same bytes: `.text` `0x100000-0x326880` (the last piece, `setalpha_asm`, ends at `0x326848`), `.vutext`
  `0x326880-0x32d650`, `.data` (with `.vudata`, `.rodata`) `0x32d650-0x37d300`, `.text` `0x37d300-0x3b57d0` (the
  static constructors `__sinit_*.cpp`, up to the `__static_init` table) and `.data` `0x3b57d0-0x3ba180`. The program
  header is unchanged.
- Recompiled from that (bozo-recomp of 0.7.4/0.7.5, the same tool): **7,767 functions** (7,754 from symbols, 13
  carved: `_start`, `image32to16_asm`, `scaleimage_asm`, ...), 81 extra entries, 167 jump tables, 610,513 instructions,
  **0 unknown words, 0 untranslated instructions, 0 warnings**, in half a second. 24 `jr` through a register the
  analysis cannot follow (function pointers, answered at run time through the table).

## The camera (the hard part)

Found 2026-12-01 from the symbols, before any code ran. Nothing of this is built yet.

**IOP side, `OV519.IRX`** (27,824 bytes; keeps its symbols): the USB driver of the EyeToy (OmniVision OV519 bridge).
`camera_init`, `camera_set_mode`, `set_frame_rate`, `set_auto_compression`/`compression_level`, `frame_size`,
`width`/`height`, `flash_led_on/off` (the camera's LED), `usb_isoc_*` (isochronous transfers through `USBD.IRX`:
`sceUsbdRegisterLdd`, `sceUsbdOpenPipe`, `sceUsbdMultiIsochronousTransfer`), `send_frame_to_ee`,
`ee_bitstream_bufnum`, `dma2ee_thread` (frames pushed to the EE with `sceSifSetDma` + `sceSifSendCmd`, not as RPC
replies), `cam_dispatch` (its RPC server, `sceSifRegisterRpc`). The microphone: `ov519Mic*`, `ov519MicSifRpcThread`,
`mic_data_ready` (its own RPC server).

**EE side, Sony's `sceVideo` library** (linked into the game): `sceVideo` (source, format, size, attributes),
`sceVideoStream` with `ov519VideoStream`, `ov511VideoStream` (`init`, `stop`, `compressed_get`) and
**`fileVideoStream`** (a stream read from a file: the shape a recorded test clip can take). The EE receives the
camera's compressed bitstream (`sceSifAddCmdHandler`, `_sceSifCmdIntrHdlr`) and decodes it on the **IPU**:
`ipu_decompressYCrCb`, `ipu_decompressY`, `ipu_decompressCrCb`, `ipu_decompressRGB`, `unpackIpuRGB32`, `_ipuVdec`,
`sceIpuInit`/`sceIpuSync`.

**The game's own `Vision` class** (all named): `Initialise(MemPool&, int)`, `LoadIOPModules`, `Start`/`Stop`,
`Update`, `IsCameraAttached`, `ChangeCameraSettings(SceVideoSource, SceVideoFormat, SceVideoSize, int)`,
`GetVideoFrameRate`/`Size`/`Format`/`Source`, `GetLiveVideoRGBA`, `GetVideoTexture`, `ScaleVideoTexture`, the motion
detection (`GetMotionBuffer`, `SetMotionThreshold`, `IsCovered`, `SetLowLight`, `image_count_rect16`, `subRect`,
`add8To16Rect`, `MotionButton::Update/Triggered/GetMotion`), and the video messages recorded with sound
(`avcInitialise`, `avcRecord`, `avcPlay`, `avcGetAudioLevel`, ...; `AudioVideoCapture.cpp`). "Camera unplugged" has
its own screens (`mg_camera_unplugged.cpp`, `CameraUnpluggedScreen.cpp`, `HideAllGraphicsForCameraUnpluggedCallback`).

**What BozoEngine 0.7.5 has**: native SIF RPC servers (`sif.servers`), a per-module loader hook
(`sif.moduleLoader`), IRX modules compiled to C++ on a strict subset of IOP imports (`docs/native-irx.md`), FFmpeg,
an IPU stream decoder (`bozo/libs/ipu_stream.h`), memory cards, pads, the mixer. **Missing**: USB (`usbd`), any
webcam capture, an IOP-to-EE SIF command path for a compiled module, and the EE-side `sceSifRegisterRpc` family.

**The plan**: no USB, no `OV519.IRX`, no IPU emulation. The port replaces the camera at the game's own library level
(`ov519VideoStream` and the `ipu_decompress*` calls, all named) and hands the game decoded frames in the layout it
expects, from a `CameraSource` interface:

- `none`: no camera; the game takes its own "camera unplugged" path (boot and menus must work this way).
- `synthetic` / `clip`: a generated pattern or a recorded clip, for the headless bot and the regression records.
  **Every public screenshot comes from these.** Live-camera pictures are never published (the user's rule).
- `webcam`: Media Foundation on Windows (Linux later). Opened only when the game starts the stream, closed when it
  stops; the window shows when it is on; mirrored image, camera choice and resolution in the settings. Never opened
  by a headless or automated run.
- Later, possibly: the original EyeToy read directly over USB by a PC driver (Windows has none for it; the user owns
  one). Its bitstream would be decoded on the PC, natively, into the same frames: never fed to the game's IPU path.

**No emulation** (the team's rule): no USB stack, no `OV519.IRX` or `USBD.IRX` run, no IPU model. Every camera call
the game makes is answered natively at its own library's level.

The microphone (video messages) follows the same pattern later.

## DATA.WAD

Worked out 2026-12-01 from the file; `tools/eyetoy_wad.py` lists or extracts it (never commit the output). All
little-endian:

| Where | What |
|---|---|
| `0x0` | `u32 names_size`; then `names_size` bytes: `u16` 46, NUL-terminated names. A name offset counts from byte 4 |
| `4 + names_size` (`0x150b8`) | `u32 dir_count` (268); `dir_count` x `{i32 name, child_count, first_child, next_sibling, file_count, first_file}`; dir 0 is the root `.`, -1 = none |
| then (`0x169dc`) | `u32 file_count` (6,743); `file_count` x `{u32 name, offset, size}` |
| `0x2a800` | the data: the header rounded up to 2048 bytes; offsets count from here, files start on 2048-byte sectors |

Every file is reached from the root and ends inside the pack. Tree: `DATA/` with `LOADINGWORLD`, `HUB`, `STARTWORLD`,
`FX`, `VIDEOMESSAGE`, `CREDITS` and one folder per mini-game (`BOXING`, `WISHIWASHI`, `ROCKETRUMBLE`, `WHACKAMOLE`,
`BEATFREAK`, `BOOGIEDOWN`, `KUNGFOO`, `KEEPUPS`, `GHOSTCATCHER`, `UFO`, `PLATESPINNER`, `MIRRORTIME`), each with
`TEXTURES`, `MODELS`, `ANIMS`, `SOUNDS`, `FONTS`, `STRINGS`, `PARTICLES`, `DIALOGUE/<language>`. File types: `.ETI`
(1,685, textures; magic `BMOC`), `.MIH`/`.MIB` (1,516 pairs, sound header/body), `.ETA` (632, animations), `.ETC`
(295), `.TXT` (210, strings), `.FNT` (128), `.MSH`/`.MSB` (27), `.XML` (25), `.RAW` (10).

The game reaches it through `WADLINK.IRX` (`wadlink0:`; `WadHandler::PSSifLoadModule`, `FileSystemInitCD`,
`cacheRead`): the port's native answer will be a `wadlink0:` device reading this index.

## First boot (headless, 2026-12-01)

`eyetoy-headless` (engine 0.7.5, no override): the game prints its banner and memory map (code `0x100000` 2.18 MB,
heap `0x472780` 27.3 MB), reboots the IOP, loads four modules (`sio2man`, `mcman`, `mcserv`, `wadlink` through
`PSSifLoadModule` 0x128cb0) and then binds RPC service **0x434301** (client `0x3d8470`) in a loop that never ends:
`PSFileSystemInit+0x378`, 1,407 `sceSifBindRpc` calls in 600 fields. That service is WADLINK's.

### WADLINK's protocol (`runtime/eyetoy_wad.cpp` answers it natively)

Read from the game's own client functions (generated code, `build/bozo/eyetoy_gen/eyetoy_002.cpp`): `PSFileSystemInit`
0x1296a0, `PSOpen` 0x129310, `PSRead` 0x128ff0, `PSSeek` 0x128e60, `PSGetFileSize` 0x128f60, `PSClose` 0x128dc0.
Each calls RPC function 0 with the packet at `0x3d84c0` (its size in the first halfword) and a `0x4010`-byte reply at
`0x3cc500`:

| Command (+4) | Arguments | Result (reply +8) |
|---|---|---|
| 0 open | +8 mode (1), +0xc the path | a handle, or < 0 |
| 2 close | +8 handle | 0 |
| 4 read | +8 handle, +0xc bytes (at most `0x3fe0`) | bytes read; the bytes at reply +0xc (the game copies them out, `PSRead` keeps a `0x3fe0` cache at `0x3c4480`) |
| 8 seek | +8 handle, +0xc offset, +0x10 whence | the new position |
| 10 size | +8 handle | the file's size |
| 12 set-up | +8 a word (`0x3c4420`), +0xc the pack's path | 0 |

The other RPC clients in the game, for later: `sceCamera::send` 0x1583c0 and `sceCamera::sendBuffer` 0x158310 (the
camera, OV519's `cam_dispatch`), `BindAudioDevice` 0x16c570 (the camera's microphone), `SOUND_FlushIOPCommand`
0x172740 (the sound driver).

### Second boot: the sound driver

With WADLINK answered, the set-up succeeds (6,743 files), the game initialises the pads (`scePadInit`, two ports),
resets the GS, touches the DMA channels once (`IParticleSystemGFXEngine::Initialise`), loads 11 modules, then waits in
`SOUND_InitIOP` (0x175530) binding RPC service **0x12345** (client `0x3ee780`; it retries forever). Only
`MSTR61D.IRX` ("multi_streamer", 315 KB; imports sysmem, intrman, sifcmd, sifman, sysclib, thbase, thsemap, timrman,
cdvdman) holds the constant (`ori ..., 0x2345` at file offset `0x7188`): the game's sound and streaming driver, with
`LIBSD` and `SDRDRV` under it. Next: answer it natively, either compiled to C++ from the disc as Amplitude does its
sound modules (BozoEngine `docs/native-irx.md`: a static translation running on native libsd and the mixer, no IOP
model) or as a native server written for its protocol (`SOUND_FlushIOPCommand` 0x172740 is the EE side).

### Boots 3 to 8: sound, camera, files, the first frame's sync

- **Sound** (boot 4): `LIBSD`, `SDRDRV` and `MSTR61D` compiled to C++ (`tools/eyetoy_bozo_audio.py`: 62, 13 and 211
  functions, none rejected) run on the engine's native IRX host: "SDR driver version 4.0.1", "MultiStream V6.2 Thread
  Load"; `SOUND_InitIOP` passes. MSTR61D imports `cdvdman` 10 (`sceCdSearchFile`): the engine's
  native disc backend answers it (checked in BozoEngine 0.7.5's `compiled_libraries.cpp`).
- **IOP reboot**: `sceSifRebootIop` resets the compiled-module host and clears every RPC server, so WADLINK's server
  is installed as the game loads `WADLINK.IRX` (`runtime/eyetoy_audio.cpp`'s module loader), as on the console.
- **No camera** (boot 5, `runtime/eyetoy_camera.cpp`): `sceCamera::init` 0x158260 binds service `0x1394998 + index`
  and sends function `0xb` (`sceCamera::send` 0x1583c0: a 4-word packet at `0x3f9e10`, the result in reply word 0).
  Answered -1 (nothing bound): the game prints "camera driver not communicating. Giving up.", "video not
  initialized." and carries on. `BindAudioDevice` 0x16c570 (the microphone, service `0x80000213`) answered 0: "Vision
  failed to bind to ov519 audio device." Both are the game's own paths.
- **Files** (boot 7): the game names its files `..\data\LoadingWorld\load5.eti`; the server drops leading `./`
  and `../`. The loading screen's three files open and read.
- **The first frame** (boot 8, `runtime/eyetoy_render.cpp`): `DmaSync::Sync_Vu1_Gif_GS` 0x124fc0 spins on VPU-STAT
  bit 8 (`cfc2 $29`), `GIF_STAT` and the GS's `CSR`: answered at once (nothing is modelled to wait for). Then
  `DmaSync::KickDMA` 0x1253c0 starts VIF1 (`0x10009000`) and GIF (`0x1000a000`) chains and
  `DmaSync::DmaInterruptHandler` 0x125080 reaches a `break` at 0x125358 (its own check of the channel's state after
  the transfer). **This is where the native renderer starts**: the game's chains (`Renderer`, `DisplayList`,
  `DmaSync::KickDMA`) answered and drawn natively, as Amplitude's and TMB's renderers do.

### Boots 9 to 15: the frame's chains, sound banks, the world loader, movies (2026-12-01/02)

- **A frame's chains** (`runtime/eyetoy_render.cpp`). `DmaSync::KickDMA(vif1, gif)` 0x1253c0 starts two source chains
  that draw in lockstep. Each chain is cut into steps by `end` tags; the quadword after a step's end tag holds
  "Carry On" or "Finished" (written by `DmaSync::Continue` 0x125540 / `Terminate` 0x1254d0). On the console the
  interrupt handler 0x125080 waits for both channels to stop, reads TADR + 0x10, restarts both at TADR + 0x20, and on
  "Finished" sets `0x3c3f9d` (done) for `DmaSync::Sync` 0x125380. Natively `KickDMA` reads both chains into their
  steps (the loading screen: 4 steps, about 2,200 VIF1 and 3,900 GIF quadwords), marks the frame done and ends the
  host's frame (`bozo::port::frameEnd`). No DMA register is written and no interrupt is raised. The VIF1 chain carries
  UNPACK and MSCAL batches for the game's VU1 programs; the GIF chain carries the GS state, the textures (IMAGE) and
  the 2D. Drawing them natively is next. `EYETOY_TRACE_DMA=1`, `EYETOY_DUMP_DMA_FRAME=n` print them.
- **Sound banks** (`runtime/eyetoy_audio.cpp`). The game names its sound files `wadlink0:..\data\...\Hub_SFX.MSB`:
  on the console WADLINK.IRX's ioman device served them, and the engine's ioman only knows the disc's own files.
  MSTR61D's `SOUND_GetFileInfo(id, name)` 0x584d4 (a linked function of the compiled module) is bound natively: a
  `wadlink0:` name is looked up in DATA.WAD's index (its files start on sector boundaries) and answered as the
  disc's sectors (0x628cc the first sector, 0x628d0 the size, 0x628d4 = 1: read by sector, 0x628d8 the id); a
  `cdrom0:` name is the disc's own file. Read by sector, MSTR61D learns a read is done from cdvdman's callback,
  which only its CD set-up (0x593f8, a command the game never sends) registers: the binding registers the module's
  own notifier 0x4ef20 through its `sceCdCallback` import stub, as that set-up does. Without it the bank's stream
  read its first 32 sectors and stopped, and `Sound::SampleBank::Load` (the world loader's thread) waited forever.
- **Where the game is** (`runtime/eyetoy_trace.cpp`). `WorldManager::SwapWorld(id)` 0x13b470 and
  `LoadWorldAsynchronously(id)` 0x13bb90 (static: the id in a0), `HubWorld::FadeToScreen` 0x2ed1f0 and the two
  `PlayMovie`s print as they run, then run the game's own function. World ids (each World's `GetID()`): 1 Hub (the
  main menu), 2 VideoMsg, 3 Loading, 4 Start, 8 KungFoo, 9 PlateSpinner, 10 MirrorTime, 12 KeepUps, 13 BeatFreak,
  15 Boxing, 16 boogy, 17 GhostCatcher, 18 UFO, 19 RocketRumble, 20-35 the Playroom's effects, 36 Credits.
  `EYETOY_TRACE_THREADS=n` lists the threads every n frames.
- **Boot 14**: StartWorld loads and runs (`SwapWorld 4`), the memory-card check runs (no card: results -1, -4), and
  `StartWorld::PlayMovie 0` starts the intro. Sony's sample movie player is linked into the game (`MovieStart`
  0x31dba0, `MoviePlay` 0x31dcf0, `MovieQuit` 0x31ded0, `MovieEnd` 0x31dde0, `videoDecMain`...); its decoder writes the
  IPU's command register (`_peepBit`). `rom0:ROMVER` cannot be opened (the game carries on).
- **Movies** (`runtime/eyetoy_movie.cpp`): at first each movie ended at once (`MoviePlay` answering 0); they are
  decoded natively now (see "Movies, native").
  The intro plays `host0:..\data\MovieWorld\movies\HOWNTSC1.PSS` then `SPNTSC1.PSS`.
- **Boots 15-16**: after the intro StartWorld waits, whatever the pad does: EyeToy: Play's menus are driven by the
  camera, and with no camera the game stays on its `CameraUnpluggedScreen`.

### The simulated camera, and the main menu (boot 17, 2026-12-02)

Sony's video library has a source abstraction: `sceVideo::init(source, format, size, framerate, pool)` 0x158bc0 makes
the stream for its source (1 ov511, 3 svideo, 4 a recorded file, 5 ov519: the EyeToy) and calls its virtual `init`.
Vision (`Vision::Initialise` 0x13dc70) asks for source 5, format 4 (Y, Cr, Cb), size 0 (320x240), 60 fps, and attaches
three 16-bit images (`sceImage16`: +4 width, +8 height, +0x14 the pixels) at 0x3e5ed0, 0x3e5ee8, 0x3e5f00.

`ov519VideoStream` (+0x0c the frame number, +0x10/+0x14 width and height, +0x18/+0x1c/+0x20 the attached images,
+0x24 the state: 0 no camera, 1 not initialised, 2 initialised, 3 started, +0x28 the bitstream buffer, +0x30 the
sceCamera) is answered at its own functions (`runtime/eyetoy_camera.cpp`): `init` 0x15bd70, `status` 0x15c3a0,
`acquire` 0x15c410, `setAttribute` 0x15c790, `start` 0x15c7f0, `stop` 0x15c890. On the console `status` also reads SIF
register 0x1f (OV519.IRX sets it while a camera is plugged in), and `acquire` takes the newest frame from sceCamera's
two 0x8000-byte buffers (the frame number at each one's end) and decodes its `ipum` bitstream on the IPU
(`ipu_decompressYCrCb` / `Y` / `CrCb` / `RGB` by format). Natively the camera source writes the attached images.

`EYETOY_CAMERA=none` keeps the game's own "camera unplugged" path (`sceCamera::init` answers -1);
`EYETOY_CAMERA=synthetic` (the default) is a plain mid-grey picture (Y = Cr = Cb = 128, nothing moving). No device is
ever opened.

With it the game goes on (boot 17, headless, pad script `START`, then `CROSS` every 200 frames): StartWorld plays its
two movies, `LoadWorldAsynchronously 1`, `SwapWorld 1 (HubWorld)`: **the main menu**. The hub's memory-card set-up
creates its save files on the engine's fresh in-memory card, `HubWorld::FadeToScreen 0` opens the hub, then the presses
walk screens 1, 11, 22, 12 and 15 and start a mini-game (`SwapWorld 13 (BeatFreak)`). 3,600 frames, no fault.

## Drawing (the native renderer, 2026-12-02)

The user's choice: the game's display lists are read as data. Each GIF primitive and its GS register state becomes a
draw of BozoEngine's renderer, textures come from the game's own uploads, and each VU1 microprogram gets a native C++
answer that reads the game's batch data. No VU1 interpreter, no rasteriser, nothing drawn into a copy of the GS's memory.

- **The two chains.** `DmaSync::KickDMA(a0, a1)`: a0 is the GIF channel's chain (PATH3: texture uploads, among them the
  camera's 320 x 240 CT32 picture at 0x2d20), a1 VIF1's (VIF codes in the tags' upper halves, sent with TTE: DIRECT
  payloads are GIF packets, PATH2; UNPACK / MPG / MSCAL feed VU1's programs). `drawFrame` takes them step by step, the
  uploads first. The hub frame: about 520 sprites (text from a 4-bit font sheet, icons) and a few textured strips; a
  Beat Freak frame: about 700 VU1 program starts and thousands of primitives.
- **The translator** (`runtime/eyetoy_gs.cpp`): PACKED / REGLIST / IMAGE tags; PRIM, RGBAQ, ST, UV, XYZ(F)2/3, TEX0,
  TEX1, CLAMP, ALPHA, TEST, XYOFFSET, SCISSOR, TEXA, FOGCOL; sprites, triangles, strips, fans and lines in batches of
  one material and texture. ALPHA's common equations map to the renderer's blends, TEST's GEQUAL / GREATER to its alpha
  test. Points are counted, not drawn.
- **Textures**: the uploads are kept in the GS's memory arrangement (`runtime/eyetoy_gs_layout.h`, Amplitude's tables)
  only to decode them: the game's swizzled textures are T8 / T4 data uploaded as CT32, their palettes in the same
  pages. Decoded per TEX0 (with TEXA) and the generation of the 8 KB pages it reads; CSM1 palettes, CT32 or CT16.
- **The screen**: the game draws fields, 640 x 224 (its SCISSOR), shown doubled.
- **Captures**: `eyetoy --hidden` renders offscreen, `EYETOY_CAPTURE_FRAMES` / `EYETOY_CAPTURE_DIR` write PNGs. The
  first pictures (docs/screenshots): the memory-card notices, the hub's start screen ("stand inside the outline and
  wave over the start motion"), character and difficulty selection, Beat Freak's HUD and countdown. The 3D (Beat
  Freak's speakers, the hub's models) is VU1's: next.

### The 3D: VU1's programs (2026-12-02, in progress)

`runtime/eyetoy_vu1.cpp` reads VIF1's codes as data: UNPACK fills a 16 KB VU1 data memory (STCYCL fill, STMASK with
STROW / STCOL, STMOD, BASE / OFFSET / TOPS), MPG's microcode is kept only to recognise which program an entry starts
(a hash of the upload, and the upload's first instructions). No microcode runs. Study tools (outside the repo):
`dma_study.py`, `gs_study.py`, `vu_study.py` (a VU disassembler for the uploads, and `EYETOY_DUMP_VU1=<frame>:<dir>`'s
memory dumps).

The programs are recognised by their own instructions relative to where they are uploaded, and an entry by its offset
from that upload. The game uploads the same program at different addresses on different screens, and VU branches are
relative, so the same answer serves every copy. The addresses below are the ones seen.

| Image (where uploaded) | Entries (from the upload) | What it does | Native answer |
|---|---|---|---|
| lit mesh (0, 150 pairs) | 0 / 2 / 4 (batch at 0 / 256 / 512) | header .y = the vertices' quadwords; quadword 1 the game's GIF tag (PACKED ST RGBAQ NOP XYZ2, a strip); per vertex ST, colour, normal, position; projects (800-803), lights (normal matrix 804-806, lights 808-811, ambient 812), kicks | `litMesh`: the same values, the tag and vertices to the GIF translator; a triangle reaching behind the eye gets ADC |
| back-face cull (302, 230 pairs) | 302 / 305 / 308 | sets ADC on the strip triangles facing away from the eye (774); its last pair is patched by a one-pair upload "b 6" into the lit mesh, which then draws the batch | `cull` (the facing sign against each triangle's winding: its last vertex's w, low 16 bits) then `litMesh` |
| clip pass (254 pairs; at 149 in Beat Freak, at 302 in Kung Foo and behind the medallions) | +0 / +2 / +4 | ADC on triangles outside the frustum; the triangles crossing its edges clipped by a routine that kicks them; its end "b 6" into the lit mesh | `litMesh` (the GPU clips) |
| skinning (154 pairs; at 149 in the hub and Beat Freak, at 681 in Beat Freak's song) | +0 / +2 / +4 | blends each vertex by four bone matrices with its weights, normalises the normal, writes both back; its end "b 6" into the lit mesh, which draws the batch | `skin` then `litMesh` (below) |
| end of frame (0, 129 pairs, uploaded after the 3D; BASE 0, OFFSET 384) | 1 / 14 | 1: the nine quadwords unpacked at TOP, the first stored at 128 and 512; 14: kicks the two quadwords at TOP + 256 (a GIF packet) as they are | the same stores; `kick` (XGKICK as data: the packet's tags to EOP) |
| the cull image again, at 149 (after Beat Freak's song) and at 681 (Kung Foo) | +0 / +3 / +6 | the same code, its end (376) patched "b 6" into the lit mesh | `cull` then `litMesh` |
| the cull image again, 532 pairs higher | 834 / 837 / 840 | the same code on the same batches (the medallions); its relocated end, 1061, is patched "b 308" into the clip pass uploaded at 302, which ends "b 6" in the lit mesh | `cull` then `litMesh` |

**The VIF fill (the fix that brought most of the 3D):** the game writes its vertices' colours with STCYCL CL 0, WL 1
and a masked UNPACK: every write a fill from ROW / COL, no data read. Decoding CL 0 as 1 read the fill's vectors from the
stream and everything after it in the step was misread: refused batches, missing meshes, broken fills. ALPHA's FIX
equations (C = 2) below 0x80 blend by FIX (the vertices carry it as their alpha); at 0x80 and up the source alpha's
blend is kept, as the game's sprites drawn that way show. TEST's NOTEQUAL against 0 is an alpha test.

The Z buffer is Z32 (ZBUF PSM 0): the 3D's Z runs to 2^32, so the renderer's depth range follows ZBUF's format. CT24
uploads (three bytes a pixel, across quadwords) feed the 3D's textures. Where it stands: every program start in the hub and Beat Freak is
answered; the hub's 3D (the EyeToy Play logo, the mascot, the buttons, the medallions) and Beat Freak's models draw. Not
yet: particles. Render-to-texture, the skinning pass and the medallions: below. `EYETOY_DUMP_TEXTURES=<frame>:<dir>` writes a frame's decoded textures (the swizzled T8
portraits decode right); `EYETOY_TRACE_TEX=<frame>` lists that frame's triangles by TEX0, CLAMP, ALPHA and PRIM.
CLAMP's REGION_CLAMP is the renderer's `uvBounds`.

The medallions (character and difficulty selection, 2026-12-02): they showed triangular shards. The cause was the
back-face cull's winding. On these screens the chain is the cull relocated to 834, then the clip pass uploaded at 302
(its end "b 6"), then the lit mesh. The medallions' projection makes Z independent of the object's depth (matrix
column 802: z and w are 0), so a disc's front and back faces land on the same GS Z at a pixel. The console relies on the
cull to remove the back faces. The cull's comparison sign (vi9 / vi10) is no leftover from other programs: MTIR loads it
from the low 16 bits of each triangle's last vertex's position w, where the game stores the strip's winding per vertex
(0x20 or 0). The study disassembler printed MTIR (lower special 0x3c) as a NOP, so the winding had been taken for the
strip's alternation. The medallions' strips do not alternate, so some front faces were culled and back faces drawn,
fighting at equal Z. With the per-vertex winding (`cull` in `runtime/eyetoy_vu1.cpp`) the discs are whole, and the hub,
Beat Freak and the dancers draw as before. `EYETOY_CULL_FLIP` is gone. The two layers, opaque PRIM 0x0c and blended PRIM
0x4c at alpha 0x7d, are both untextured: there is no reflection pass to add.

### Render-to-texture: the previous frame (2026-12-02)

`EYETOY_TRACE_TARGETS=1` lists, per frame, the primitives drawn into a frame buffer that is not shown and those whose
texture lies in another frame buffer, and any local-to-local GS copy (TRXDIR 1 / 2). On the hub walk into Beat Freak:
no copies, no draws into a buffer that is never shown. The game double-buffers its fields (FBP 0 and 0x8c0, 640 x 224
x 32 bits each) and draws each frame into the one not shown. One effect reads the other: during Beat Freak's fade-in
(about 13 frames), 576 triangles (PRIM 0x5c: STQ, blended by As) sample the other buffer as a 1024 x 256 CT24 texture
(TBW 10). Those are four rings that grow out of the four speakers; each vertex's U/V is its own position plus half a
pixel, and the outer ones (alpha 0xfe) are shifted 10 pixels. That makes a refracting shockwave over the previous
picture. The previous frame is BozoEngine's previous presentation (`Material::kPreviousFrame`, `fromFrame`), with U/V
over the 640 x 224 field. No GS memory is modelled for it. The rule in `runtime/eyetoy_gs.cpp`: a primitive whose TBP
is a shown buffer other than its own FRAME samples the previous frame. A buffer that was drawn into before it was first
shown (the first frames, or a loaded state) is a screen, not a target. `EYETOY_PREVIOUS_FRAME=0` leaves those draws out
so the two can be compared. Over the grey test camera the rings show as dark edges, because the fading picture brightens
from frame to frame. A console picture is still needed to compare against.

So that the previous frame is the game's own, a hidden run (`eyetoy --hidden`) is in lockstep (BozoEngine's
`WindowOptions::lockstep`, as in TTA's port): the game holds after each frame until the window has presented it, and at
each capture frame until it is captured. Two runs from the same state now capture identical pictures. The whole hub walk
(3,400 frames) still takes about 70 s. `EYETOY_NO_LOCKSTEP=1` runs as fast as the window comes round instead.

### The skinning pass: Beat Freak's dancers (2026-12-02)

Found with `EYETOY_TRACE_VU1=1` over the hub walk run on into Beat Freak's song (frames 3,500 to 5,700). The program
starts about 880 times a frame and draws nothing until it is answered: only the dancers' rigid pieces (goggles,
discs) were on screen. Each batch is the lit mesh's layout (50 vertices of ST, colour, normal, position, every four
quadwords) plus 50 quadwords of weights at 256 - header.x. The bones are 16 matrices of four columns (x, y, z,
translation), uploaded each frame to 960-1023 before the batches.

The bones a vertex blends are packed into its normal. The microcode moves the low 16 bits of the normal's four words
into vi9 / vi8 / vi7 / vi6 with MTIR and loads a matrix from each. The game stored the matrix addresses in the floats'
lowest mantissa bits (a normal's x ends in 0x3fc: bone 1020), and the weights select among them (mostly 1, 0, 0, 0).
Per vertex: B = sum of w[e] x M[address e]; the position becomes B (p, 1), the normal B (n, 0) times ERLENG's 1 / length;
x, y, z are written back (the position's w keeps its flags), then "b 6" into the lit mesh draws the batch.
`skin()` in `runtime/eyetoy_vu1.cpp` does the same and then `litMesh`. A zero weight skips its bone, because the VU's
0 x anything is 0 and an unused address may hold anything. The study disassembler had printed MTIR (lower special 0x3c)
as a NOP, which is why the bones' source was missed at first.

Also seen on the same walk, after the song (frames 6,000 to 6,600, the score screen and the way back): entries 149 /
152 / 155 of the cull image's upload. It is the back-face cull again, uploaded 153 pairs lower, its end (376) patched
"b 6" into the lit mesh: the same answer (cull, then `litMesh`). The score screen's 3D room (the DJ booth) now draws
behind its panel, where there was only the background colour. With it, every program start on the walk from boot to
the hub after Beat Freak is answered. A save state loaded at frame 3,200 stalled at 3,431 in
`SOUND_EndCommand` (the sound side did not resume from the state; fixed below, "Save states").

### Kung Foo, and one recogniser for every address (2026-12-03)

`tools/pads/kungfoo_walk.txt` is the hub walk with RIGHT at the game list, so it goes into Kung Foo. It showed two
families of unanswered starts: the clip pass uploaded at 302 (entries 302 / 304 / 306) and the cull at 681 (681 / 684
/ 687). Before, the sky behind "Round 1" was black and the pagoda towers were missing; now both draw.

Instead of one more address per screen, `runtime/eyetoy_vu1.cpp` now keeps, per upload, its address (`g_uploadAt`) and
its kind (`g_kinds`, by the upload's hash), recognised by its first instructions relative to that address. A start is
answered by its offset from the upload.

The general recogniser also corrected an old mistake. The hub's 154-pair program at 149, which had been taken for a
"hub form" of the clip pass and drawn through the lit mesh alone, is the skinning pass: the same words as the one at
681, with its MTIR at +24. In the hub it poses the mascot and animates the motion buttons' progress pies (Start, Back,
Select). They had been drawn in their rest pose, as full pies. Now they are empty rings that fill as the test camera
waves over them (`EYETOY_CAMERA_WAVE=218,26,2050-2700` with `to_start.txt`) and turn yellow when the button fires. The
README's hub, character and difficulty screenshots are re-captured. Both walks (Beat Freak to 6,700 frames, Kung Foo to
6,700) answer every program start.

### Wishi Washi and Soccer Craze: no new programs (2026-12-03)

Two more walks, each the hub walk with more RIGHT presses at the game list: `tools/pads/wishiwashi_walk.txt` (two) and
`tools/pads/soccercraze_walk.txt` (three). Neither game needed a new VU1 answer: the recogniser above answers every
program start in both (Soccer Craze checked to 6,000 frames). In Wishi Washi the test camera's motion
(`EYETOY_CAMERA_WAVE=160,120,3300-4200`) wipes the soap away and shows the camera picture under it, and the cleaned
percentage rises. Soccer Craze draws its street, the ball, the HUD and the score screen.

### The other eight mini-games, sprites and bursts (2026-12-03)

The walks in `tools/pads` go one RIGHT further each: Boxing Chump (4), UFO Juggler (5), Slap Stream (6), Plate Spinner
(7), Disco Stars (8), Ghost Catcher (9), Mirror Time (10), Rocket Rumble (11). Boxing Chump, Plate Spinner, Ghost
Catcher and Mirror Time needed nothing new. The others needed three things.

**Sprites: the frame-end program's entry +18** (UFO Juggler, Slap Stream; `sprites()` in `runtime/eyetoy_vu1.cpp`).
Entry +1 loads eight quadwords into VU1's registers: the projection (TOP+1..4), the viewport's scale and offset (TOP+5,
+6) and a size scale (TOP+7, times the viewport scale). It was answered as a copy of TOP+0 only. Now it also keeps them
for the programs after it. Entry +18 draws sixteen sprites a batch: a centre (TOP+i), a size (TOP+16+i), two UVs
(TOP+32+2i, +33+2i) and a colour (TOP+64+i). The centre is projected, the size multiplied by 1/w, and the two corners are
written as RGBAQ, UV, XYZ2, UV, XYZ2 after the tag the game left at TOP+128, which is kicked. A sprite gets ADC when
CLIPW flags it or it is more than 128 wide. Slap Stream's clouds are these sprites; they were missing before.

**Bursts: a 177-pair program at 0** (Rocket Rumble; `burst()`). Entry +1 kicks TOP+256; +5 keeps two UVs and a spread;
+12 draws TOP+10.x sprites in one packet (the tag at TOP+18, its NLOOP written by the program). Sprite k's centre is
base + (r - 1.5) * spread * scale. r is three draws of VU1's random register (RINIT from TOP+9.x, RNEXT: the 23-bit
shift register under 1.0's exponent, bits 4 and 22 fed back), and its w carries over from the sprite before. Base,
colour, size and scale step per sprite. ADC: CLIPW, wider than 160, or a negative colour (the MAC sign flags). The
countdown and title sparks are these bursts.

**Disco Stars' dialogue** opens as `..\data\boogiedown\dialogue\\ENGLISH_US\251.MIH` (two separators). WADLINK's
answer did not find it, and MSTR61D later read its stream with a size of -1: the engine refused a `memcpy` of
0xFFFFFFFF bytes (sysclib 12, from 0x4f17c). Repeated separators are now collapsed in `runtime/eyetoy_wad.cpp`, and the
game plays through to its game over.

**Streamed music and dialogue: `wadlink0:` names in MSTR61D's file table.** MSTR61D keeps its stream files in a
table of 0xa4-byte entries (at `*(0x6b5a4)`, `*(0x628bc)` of them, free ones with id 0xffffffff; set up by 0x58d08):
+0 the id, +4 the size, +0x14 the first sector, +0x18 1 when read by sector, +0x1c a name. `SOUND_PlayStream` finds a
file by id (0x4d6c4). The banks are registered by name (0x58b2c: `SOUND_GetFileInfo`, answered natively above, then
0x58830). The music and the dialogue are registered differently. `Sound::Stream::Open` 0x142850 reads the `.MIH` and
takes the `.MIB`'s size through WADLINK. `Sound::Stream::Allocate` 0x142d90 sends `SOUND_SetFileInfo(id, 0, size, 0,
0)` (no sector: read through ioman) and `SOUND_StoreHOST0FileName(id, "wadlink0:..\data\hub\sounds/Hub_Music.MIB")`.
MSTR61D then opens that name through ioman: WADLINK.IRX's device on the console, unknown to the engine's ioman, so
nothing streamed. Disco Stars, whose dialogue names did not even resolve in WADLINK's answer (above), read its stream
with a size of -1. MSTR61D's `StoreHOST0FileName` (0x58674) is now answered natively in `runtime/eyetoy_audio.cpp`.
It keeps the name, as the routine does, and a `wadlink0:` name found in DATA.WAD also sets the entry's first sector
and the by-sector flag (and 0x62930, as registration does for such files), so the stream is read from the disc by
sector, like the banks. Recorded headless (`--wav`), the hub now plays its music between the effects (before: silence),
and Disco Stars (intro, "Boogie Pants", the spoken lines) and Beat Freak (intro, "Bangin'", dialogue) stream theirs. The other ten mini-games, recorded the same way through their walks, play their music to the end
of the recording (4,300 frames), silent only for a second at a scene's change.
(An earlier reading of this table at 0x7b5a4 was wrong: the pointer is at 0x70000 - 0x4a5c.)

Mirror Time's flips show black around the camera picture as it turns: the game's own. Each frame starts with an
untextured black sprite over the whole field (0,0 to 640,224, RGBA 0), and the picture is drawn on it, turning.

## The window build: sound and controls (2026-12-02)

`eyetoy` plays in real time (BozoEngine's FramePacer holds each game frame to the field rate), sends the mixer's output
(the compiled sound driver's, 48 kHz stereo) to the PC's audio device, and reads the PC's keyboard and gamepads
(`bozo::app::DevicePad`, BozoEngine's input.ini) as the PS2's pad, unless a pad script is given. `--mute` keeps it
silent; `--hidden` (captures, tests) is always muted, and runs unpaced but in lockstep with its window (above). A headless recording (`--wav`) of the hub walk into Beat
Freak: the hub's sound effects come in short bursts, and Beat Freak's music plays (about 7,000 RMS); the hub is otherwise
silent (whether it has background music to stream is to be checked). The menus are made for the camera: with a pad the
game's own pad support moves through them (the hub walk's CROSS presses).

## Waving at the game: the moving test camera (2026-12-02)

The camera images are row-major 16-bit pixels (Vision's `image_count_rect16` 0x13c160 reads `data + (y * width + x) * 2`),
not mirrored. `Vision::Update` 0x13d620, on each new frame number from `acquire`, takes the Y image against the previous
one (`motion_and_threshold` 0x13bd80, threshold at 0x331980) into a motion image; each `Vision::MotionButton`
(`Update` 0x13e9e0) maps its screen rectangle onto it, counts the motion pixels and is covered when they pass a fraction
of its area (its +0x30).

`EYETOY_CAMERA_WAVE=x,y[,from-to]` (runtime/eyetoy_camera.cpp) puts a bright 40 x 40 "hand" in the synthetic picture at
camera pixel (x, y), swinging 16 pixels each camera frame, between game frames from and to. Over the hub's Select
(218, 26) the button sees about 1,440 of 2,068 pixels move. With `tools/pads/to_start.txt` (the pad up to the hub's
start screen) and `EYETOY_CAMERA_WAVE=218,26,2050-2700`, waving alone takes the menus' defaults screen after screen
into Beat Freak. `EYETOY_TRACE_MOTION=1` prints the buttons' counts.

Activating a button spawns particles: `CParticlePacket::Update` 0x313790 runs VU0 microcode (VCALLMS 0) that
`CParticleManager::Update` uploads every frame through VIF0 (from .vutext 0x329c68, 84 pairs). It is answered natively
(runtime/eyetoy_render.cpp, `vu0Particles`): with f the quadword at 144, for 16 particles out2 = A * f + B (48, 16 ->
112), out1 = out2 * f + C + D (0, 64 -> 96), and out3 = E + F (80, 32 -> 128); then vf1-vf31 = quadwords 96-126.

### A recorded clip as the camera (2026-12-03)

`EYETOY_CAMERA=clip:FILE` plays a recording as the camera, so the game can be tested with real motion and no device.
The file is YUV4MPEG2 (`.y4m`): uncompressed, 8-bit 4:2:0 or 4:4:4, any size and rate, which FFmpeg writes from any
recording (`ffmpeg -i in.mp4 -vf scale=320:240 -pix_fmt yuv420p clip.y4m`). Only libavcodec and libavutil are
linked (for the movies), so no container is parsed here. The clip plays in the game's time from the stream's start
(`start` 0x15c7f0): its frame rate against the game's 60 frames a second, looping. Each `acquire` scales its Y, Cr and
Cb planes into the attached images, nearest sample. The images are Y, Cr, Cb in that order: FFmpeg's test pattern
(`testsrc2`) comes out in its own colours.

The game asks the camera for no attribute (`setAttribute` is never called in the hub) and draws the picture as it gets
it: the test pattern's clock reads the right way round. On the console the players see themselves as in a mirror, so
the EyeToy's pictures come mirrored, unlike a recording's. The clip is mirrored left to right; `EYETOY_CAMERA_MIRROR=0`
plays it as it is.

Checked with `testsrc2` (320 x 240, 30 frames/s, 20 s): the hub shows it behind the menus, and in Wishi Washi its
moving shapes alone (no pad, no test hand) wipe the windows: 84 % of one, a score of 2,832 after a minute.

### Video files and the webcam, through Media Foundation (2026-12-03)

`runtime/eyetoy_camera_mf.cpp` reads pictures with Windows' Media Foundation: a source reader that hands out RGB32
frames (its video processing converts), turned into Y, Cb and Cr (BT.601, video range, as the Y4M clips are) and
scaled and mirrored into the game's images as the clips are.

- `EYETOY_CAMERA=clip:FILE` with a file that is not `.y4m` (MP4, AVI, WMV: anything Windows plays) is read on demand
  in the game's time. Each `acquire` reads on to the first frame at or after the time since the stream started. The
  file loops: its length is learnt at its first end. Times count from the file's first frame (an H.264 MP4's first
  frame was stamped 0.133 s, its decoder's delay). When the time goes back by more than 0.2 s (the loop, or the game
  starting the camera again, which it does five times on the way to the hub), the file is read from its start.
- `EYETOY_CAMERA=webcam[:N]` opens Windows' video capture device N (0 the first) when the game first starts the camera,
  and a thread keeps its newest picture; `acquire` takes it. The webcam code is only in the window build, and the window
  honours it only when shown: `--hidden` runs and `eyetoy-headless` print "no webcam in a headless or hidden run" and
  use the synthetic picture. The original EyeToy works as a Windows webcam with a driver, so it can be the camera here.
  **Not tested yet**: no camera was opened by the port's tests (one is to be plugged in and tried by hand).

Checked on MP4s made from FFmpeg's `testsrc2` (no camera): in the hub the test pattern's clock reads 14.775 s at game
frame 2,100 (887 frames after the stream started: 14.78 s), as the Y4M clip does. A 5 s MP4 shows 4.800 s there (looped
twice). In Wishi Washi the pattern alone wipes 73 % of a window, a score of 2,932. With the default camera the hub
walk's pictures are byte-identical to the previous build's.

## Movies, native (2026-12-02)

The movies are disc files (`MOVIES\HOWNTSC1.PSS`, `SPNTSC1.PSS`, `HOWNTSC2.PSS`, `SPNTSC2.PSS`); the game names them by
its development path (`host0:..\data\MovieWorld\movies\X.PSS`). Its player (Sony's sample, linked in) decodes with
libmpeg's `sceMpegGetPictureRAW8` (raw macroblocks from the IPU) and converts them with VU1 programs of its own;
BozoEngine's native libmpeg answers `sceMpegGetPicture` (RGB), not that path (`EYETOY_MOVIES=player` shows the player
reaching libmpeg's `_peepBit` and the IPU). So the movies are answered at the game's movie API
(`runtime/eyetoy_movie.cpp`): `MovieStart` reads the PSS from the disc image, takes its MPEG-2 video and its first audio
substream out of the program stream (private stream 1: `ff a1 00 NN`, then Sony's `SShd` header: format 0x10 the SPU's
ADPCM, 48000 Hz, 1 channel, and `SSbd`); each `MoviePlay` is a field, a new picture (FFmpeg's mpeg2video, BT.601 to RGBA)
every second one, drawn full screen; the sound is decoded from the ADPCM and mixed into the fields' sound
(`mixMovieSound`, from the runner's audio callback). The intro is 3,448 pictures (115 s) with as long a sound. Start or
Cross skips (`MovieQuit`). `EYETOY_MOVIES=skip` ends each movie at once (the hub-walk pad scripts assume it).

## Memory cards on disk (2026-12-02)

The window build names its user folder (`bozo::app::setIdentity`: %APPDATA%\EyeToy_Recomp, also for input.ini and
video.ini) and keeps a played game's memory cards there (BozoEngine's card folder: `mc0/BASCUS-97319G/` holds the
progress file, `icon.sys` and the 3D icon `cube.ico`). Scripted, hidden and headless runs keep fresh cards in memory
unless given `--card-dir`, so a test never touches the player's saves; `EYETOY_MEMORY_CARDS=1` keeps a played game's in
memory too. Checked headless: a first run's hub walk creates the progress file (OpenFile -4, then MCS_CREATE_FILE); a
second run with the same folder opens it (OpenFile 2) and loads it (MCS_FILE_LOAD).

## Speed (2026-12-03)

Before: the hub ran at about 22 frames/s in the window with the renderer in lockstep, and a headless run took 43 s for
the 2,400 frames of the hub walk. `tools/sample_profile.py` (a sampling profiler: it suspends the threads every few
ms and maps their instruction pointers to the executable's symbols) showed where the main thread's time went:

- **The loading thread's idle loop, about 40%.** WorldManager's loading thread (`LoadingThreadFunc` 0x13bbb0) waits
  for a world to load by polling: while the pending world (the byte at gp-0x7d34) is -1 it calls
  `RotateThreadReadyQueue(20)` and looks again. On the console that only fills the EE's idle time; here every pass is a
  kernel call, and the scheduler went round it until the next event: 239 million kernel calls in the walk, about
  100,000 a frame. `runtime/eyetoy_threads.cpp` answers `RotateThreadReadyQueue` 0x10b0d0 as the kernel does
  (`bozo::port::rotateReadyQueue`, then the switch, as TMB_Recomp does). When the loading thread's poll finds nothing
  pending and no other thread is ready, only an event can end the wait, so the EE clock goes to the next event at once
  (`accountCycles`), as the dispatcher idles when every thread waits (Shinobido_WOTN_Recomp does the same for its
  frame-end wait). Now there are two polls a frame and 11,835 kernel calls in the walk. `EYETOY_IDLE_LOOP=1` keeps the
  loop as it was; `EYETOY_TRACE_IDLE=1` counts the polls.
- **Texture uploads, about 30%.** The hub sends 1 to 1.7 MB of textures every frame, most of them the same data to the
  same place (a 256 x 1024 T4 texture twice a frame, among others). Each pixel went through a format switch and the
  swizzle per pixel, and every upload moved its pages' generation, so 17 or 18 textures were decoded again each frame.
  Now (`runtime/eyetoy_gs.cpp`):
  - a page's generation moves only when an upload changes its contents;
  - CT32, T8 and T4 data are written a row at a time (the row's blocks and columns looked up once);
  - a transfer sent whole in one IMAGE tag is remembered by its place (BITBLTBUF, TRXPOS and TRXREG as the GS reads
    them: the game leaves float bits in the fields the GS ignores, which change from frame to frame), a hash of its data
    and its pages' generations. Sent again while those pages are as it left them, it is passed over.
  In the hub, 33 to 40 of the 42 to 56 uploads a frame are passed over, and 3 to 6 textures are decoded a frame.
  `EYETOY_TRACE_UPLOADS=<frame>` lists a frame's transfers.

After: the hub walk takes 14 s headless. In the hidden window with the renderer in lockstep the hub runs at 62 to 70
frames/s, Kung Foo at 125 to 195 and Disco Stars at 87 to 98 (one PC; other work was running on it).
The last pictures of the hub walk and all eleven mini-game walks are byte-identical to the previous build's. The
recorded sound is the same, shifted by one or two samples from about 30 s in, because the sound driver's events
come at slightly different times.

## Stages

1. Extract the disc (`scripts/extract_iso.sh`), check the executable. Done.
2. Engine: BozoEngine 0.7.5 pinned (`cmake/bozo_engine.json`); `scripts/build_runtime.sh` builds bozo-recomp and bozo-externals with the port, under
   the bench lock (`scripts/bench_run.sh --alone 40 "build" scripts/build_runtime.sh`).
3. Prepare the ELF (code only), recompile with bozo-recomp; unresolved jumps and code inside data handled.
4. Runtime: answer each kernel and library call; `wadlink0:`; first boot to the menus with no camera.
5. Native drawing and sound, movies, memory cards, input.
6. The camera path (above), then the headless route bot on the synthetic camera, then the player zip and launcher.

## Save states: the port's part (2026-12-03)

The engine saves its own state (the EE, its RAM, the libraries) and a section per port that asks for one
(`Port::stateSections`). This port asked for none, so a state left out everything kept outside the EE: the compiled
sound modules (LIBSD, SDRDRV, MSTR61D: their IOP memory, threads and the mixer), VU1's memories with the programs the
game uploaded once per world, the GS translator's memory (the textures) and registers, WADLINK's open files and the
frame count. Loaded, the game ran on with all of it as boot left it: a load at frame 3,200 stalled at 3,431 in
`SOUND_EndCommand`, waiting for a sound driver that did not know the commands before it.

`installState` (`runtime/eyetoy_audio.cpp`, after Amplitude_Recomp's) adds an "eyetoy" section: the compiled sound
modules (`CompiledLibraries::serialize`), then a nested "port" part: `vu1::serialize` (VIF1's registers, VU1's data and
code memories, each pair's upload and the uploads' kinds, the registers the sprite and burst programs keep between
starts), `gs::serialize` (the GS's memory, registers, an IMAGE transfer in progress, the screens learnt; the decoded
textures are dropped on load and decoded again), `serializeWad` (open files by name and position) and the frame count.
The camera's state is the game's (in its RAM). A state written before this is refused. Checked on the Beat Freak walk:
saved at 3,200 (40 MB), loaded, it runs on to 3,900 drawing the dancers as the run from boot does, every program start
answered, and its music plays on.

### Checked by recording (2026-12-03)

- The intro movie's sound: a headless run from boot with the movies on (`--wav`) plays HOWNTSC1.PSS's sound from about
  12 s in, at a steady level, to the end of the recording.
- Rocket Rumble with the moving test camera: the hand (`EYETOY_CAMERA_WAVE`) at five places (the launchers at the
  bottom corners, the sky) never met a rocket in flight, so the score stayed 0: the rockets cross at random and the
  hand is a fixed 40 x 40 square. The flying rockets and the fireworks bursting at the top draw. A hit came with the
  moving test pattern (below).

### Every mini-game played by a moving picture (2026-12-03)

The eleven mini-game walks (`tools/pads/*_walk.txt`) run to frame 6,000 with an MP4 of FFmpeg's `testsrc2` as the
camera (`EYETOY_CAMERA=clip:testsrc.mp4`), its moving band, squares and noise the only motion. Scores at frame 6,000:

| Game | At frame 6,000 |
|---|---|
| Boxing Chump | 16,000, round 2 |
| Disco Stars | 2,356 |
| Ghost Catcher | played to its end: "You'll get them next time!" |
| Kung Foo | the score screen: 8 enemies, 1,300 |
| Mirror Time | 0 (below) |
| Plate Spinner | 4,744 |
| Rocket Rumble | 1,100: rockets hit |
| Slap Stream | the score screen: 4 enemies and skill, 2,100 |
| Soccer Craze | 1,361 |
| UFO Juggler | played to its end (the ship lost) |
| Wishi Washi | 11,984 |

Mirror Time stayed at 0 to frame 10,000: it shows the camera's picture turned over (its twist), and the pattern's
motion seldom meets its bubbles. With the test hand (`EYETOY_CAMERA_WAVE=286,27,6800-7400`: the top right of the
camera's picture, the bottom right of its screen) its motion button at (261, 7) counts 651 pixels each frame and the
score reaches 1,000. Every mini-game answers the camera; none was played by hand.


### The Playroom: fourteen camera effects (2026-12-03)

The Playroom is the main menu carousel's entry to the left of Single Player Game: `HubMainMenu::ButtonPressed`'s
jump table (0x37b0d0) sends entry 1 to hub screen 9, the global `HubPlayroomMenuScreen` built in its static
initialiser (it derives from `HubGameSelectionScreen`). Its list is a table at 0x34e4b0, 12 bytes an effect: the
effect's name text, its world, the mini-game whose score unlocks it (0xff: always open) and its icon. This release's
`GameProfile::IsEffectUnlocked` returns 1, so all fourteen are open. Worlds 30 (`CrystalBallEffect`) and 33 are not
in the table.

`tools/pads/playroom_walk.txt` reaches the menu and starts Underwater; adding RIGHT presses before the last CROSS
picks the others. All fourteen run with the clip camera (FFmpeg's `testsrc2`) for 40 seconds and draw over the
camera's picture, the port unchanged:

| World | Effect | Seen |
|---|---|---|
| 20 | Materialise | the picture dissolving into coloured dots |
| 21 | Nervous | an 18-frame ring of pictures, one picked at random each frame (MT19937): jumps in time |
| 22 | Copycat | a 36-frame ring: the picture 36 frames late |
| 23 | Spider | a web and spiders |
| 24 | Mirror | the picture bent |
| 25 | Balloon | balloons |
| 26 | Bee | a hive and bees |
| 27 | Sparkle | green sparkles on the moving edges |
| 28 | Leaf | falling leaves |
| 29 | Snow | snowflakes and frost |
| 31 | Underwater | the picture waving, fish and bubbles |
| 32 | Bubble | soap bubbles |
| 34 | VirusFX | the picture's colours burnt and smeared |
| 35 | Live video | the camera's picture, mirrored |

Holding a hand over the lens leaves an effect: a clip that turns black after 20 seconds (`Vision::IsCovered`) takes
the Underwater effect back to the hub. The trace (`[eyetoy:world]`) now names the effect worlds.

### The main menu's other entries, and saving over a progress file (2026-12-03)

Every main menu entry was walked with the clip camera (`tools/pads/hub_walk.txt` to the carousel, RIGHT presses, then
CROSS): Multiplayer Game (the battle types, profiles, characters), Video Messaging (VideoMsgWorld: backgrounds and
lengths), Edit Profile ("No profiles were found" on a fresh card), Save/Load Progress File, the Animated Manual (the
hub's movie), the extras. All draw and answer.

Saving failed: "Save failed. Do you wish to retry?" after "Do you want to overwrite the progress file?". The boot
makes the progress file's directory on a fresh card; a later save makes it again, and BozoEngine 0.7.5's `sceMcMkdir`
answers -8 for an entry that exists. libmc answers -4, and the game counts on it: `HubMemoryCardScreen::Update`'s
MCS_CREATE_DIR step goes on to MCS_CREATE_FILE for 0 or -4 and fails on anything else. The same held for a played game
with its cards on disk: every save after the first failed. `runtime/eyetoy_mc.cpp` answers `sceMcMkdir` (0x11bdb0, a
stub already, so no regeneration) as the engine does except for that result, from the engine's public card state
(`Libraries::mc`). The save now writes its three files and returns to the menu. An engine fix belongs to BozoEngine's
maintainers: `runtime/libs/mc.cpp`'s mkdir, -8 for an existing entry where libmc gives -4.

### Profiles and video messages: the camera's compressed frames (2026-12-03)

Creating a profile works with the clip camera as it was: Single Player Game, Create New Profile, the name, the three
photos (Happy, Sad, Silly: the camera's picture in the outline, a countdown each), the review, the profile saved.

Recording a video message stopped the run at its first picture: an unhandled write to IPU_CMD (0x10002000) in
`ipu_setup`. The EyeToy sends the console every picture compressed, as an "ipum" packet: "ipum" at +0, the packet's
size at +4, the stream from +0x10. `ov519VideoStream::acquire` copies the newest packet into the stream's buffer
(+0x28, 0x8000 bytes from `mymemalign(64, 0x8000)` in its init) and decodes it on the IPU; a video message keeps the
packets themselves: `VideoStreamWriter::Write` takes the stream's packet (`sceVideo::get_bitstream`), stores it whole
and decodes it for the preview, `VideoStreamReader::Read` decodes stored ones, both with `ipu_decompressYCrCb`. The
port's camera answers `acquire` with pictures and its `init` never made the buffer, so the writer handed the decoder
nothing, and the decoder drives the IPU.

The stream, read from `ipu_setup`, `getFlags` and `ipu_decompressYCrCb`'s IPU commands: a flags byte that becomes
IPU_CTRL bits 16-23 (intra DC precision, alternate scan (cleared), intra VLC format, q scale type, MPEG-1); the first
macroblock's type (VDEC table 1) and a 5-bit quantiser scale (FDEC); for each later macroblock its address increment
and type (VDEC tables 0 and 1); each macroblock's six intra blocks (BDEC, MBI set, DC reset only on the first). That is
an MPEG intra slice body over the whole picture, 4:2:0, with MPEG's default intra matrix (sceIpuInit's SETIQ table at
0x32d910, zigzag order). `macroblock_411unpack16` then copies each 16 x 16 Y and 8 x 8 Cb, Cr into the images.

Both ends are now the port's, at the game's functions and with no IPU: `runtime/eyetoy_ipum.cpp` encodes a picture
as such a stream (MPEG-1, the quantiser raised until the packet fits about 2.6 KB for 160 x 112, so ten seconds at 60
frames fit the 1,618 KB the game asks for) and decodes one (MPEG-1 and MPEG-2 dequantisation, B.14; table B.15
streams are reported, not decoded). `sceVideo::get_bitstream` (0x158a80) makes the camera's packet from the picture
the last acquire took, once a frame, in the buffer the game's init would have made; `ipu_decompressYCrCb` (0x15de80)
decodes a packet into the three images (16- or 8-bit samples by the image's `pixsize`).

`tools/ipum_check.cpp` and `tools/ipum_check.py` check the codec: pictures (FFmpeg's testsrc2, a Mandelbrot, cellular
noise, sparse dots for long zero runs) encoded at quantiser scales 2 to 31 decode here and, written as an MPEG-1
elementary stream with the same macroblocks, in FFmpeg; the two pictures differ by the IDCT's rounding at most (1
level, 65 dB and up).

In the game (the clip camera): the 10-second message records with its preview, plays back ("view this new message?"
Yes), and "view this message again?" No (TRIANGLE on the pad; CIRCLE does nothing there) asks to save 1,617 KB and
saves, "Save complete.": `BASCUS-97319M0000001/` with the message (a 64-byte header, the packets, 20 bytes of
trailer: 1.6 MB), `message.ico` and `icon.sys`. Every packet decoded whole. The writing takes about 900 frames after
the answer: a run cut at frame 10,400 had only the message file, the icon and `icon.sys` come last.

Loaded back after a restart (the same `--card-dir`): the boot finds the message (`sceMcGetDir "/BASCUS-97319M*"`, its
header read) and the title screen shows a "Message Received" button top left; TRIANGLE opens the load menu
(`LoadMenuScreen`: "Message 001"), CROSS loads it (1.5 MB read, "Load complete.") and "view this new message?" Yes
plays it to "The End". `tools/pads/video_message_save.txt` (fresh cards: record ten seconds and save) and
`tools/pads/video_message_load.txt` (cards holding a message) are the two walks; `EYETOY_TRACE_MC=1` logs the game's
card calls (open, read, write, close, chdir, getdir, delete, rename, setfileinfo) with their paths and results.

## The EyeToy itself, on Windows (2026-12-03)

The goal: a player gives the disc and starts the game, nothing else. Windows has no driver for the EyeToy's camera:
the device (USB `VID_054C&PID_0155`) has two interfaces, the microphone (MI_01, Windows' own audio driver) and the
camera (MI_00, vendor class 0xff: "drivers not installed", code 28). So the port reads the camera itself, as the
game's IOP driver does, through Microsoft's WinUSB. No emulation: the camera's own compressed pictures are read from
USB and decoded natively.

**The driver** (`runtime/eyetoy_winusb_setup.cpp`). Windows' inbox, Microsoft-signed `winusb.inf` has a generic
"WinUsb Device" model (hardware ID `USB\MS_COMP_WINUSB`, class USBDevice). Bound to the camera interface with SetupAPI
(SetupDiBuildDriverInfoList on that INF alone, DI_FLAGSEX_ALLOWEXCLUDEDDRVS, SetupDiSetSelectedDriver, DiInstallDevice)
and the interface GUID the port opens it by (`DeviceInterfaceGUIDs` = {B0B5B2E7-80F1-462B-B00D-68F9F5389D62}). Nothing
is downloaded and no certificate is added. Binding a driver needs an administrator: the first time a played game finds
an EyeToy without a driver it says why in a dialog, then runs itself again elevated with `--setup-eyetoy-camera` (one
Windows prompt), once. Undo: Device Manager, "WinUsb Device", Uninstall device. A camera bound to another driver (a
legacy EyeToy driver) is left alone and used as a webcam.

**The camera** (`runtime/eyetoy_ov519.cpp`), read from OV519.IRX on the disc (it keeps its symbols):

- register writes and reads are vendor control transfers (0x40 / 0xc0, request 1, the register as index, one byte);
  the OV7648 sensor sits behind the bridge's I2C (0x42 register, 0x45 value, 0x47 = 1 to write; 0x43, 0x47 = 3 then 5,
  0x45 to read; addresses 0x42 / 0x43; its ID 0x7f 0xa2);
- `attach` takes the first alternate setting whose isochronous IN endpoint carries 896 bytes or more;
- `camera_init`, `set_frame_rate`, `camera_set_mode` and `set_auto_compression` are replayed in order (their register
  lists are in the source). The sensor's register 0x12 = 0x45 sets its mirror bit: the EyeToy mirrors its own picture,
  so the port does not mirror it again. The LED is the bridge's register 0x71 bit 0, lit while the camera is open;
- the stream is put together as `usb_data_ready` does: 16-byte chunks; ff ff ff 50 starts a frame (the marker chunk
  dropped), ff ff ff 51 ends it, whole when that chunk's byte 9 is 0; chunks starting ffffffff are padding. A frame is
  an "ipum" packet (the same the video messages store), its length written at +4 as `send_frame_to_ee` does.

The camera's packets use what the encoder did not: MPEG-2 dequantisation (flags byte 0) and macroblock address
increments above 1 (skipped macroblocks keep their picture). `runtime/eyetoy_ipum.cpp` decodes both now (still within
the IDCT's rounding of FFmpeg).

Two WinUSB findings. The isochronous packet descriptors' offsets on this PC wrap to 0 after 50 packets, so each
packet's place is computed (k times the packet size) and the reported offsets are ignored: before that, pictures broke
at random places. And a transfer is handed back whole: with 64 ms transfers the game saw a new picture every fourth
frame, too few for its motion buttons (a wave needs motion on consecutive frames). Transfers of 8 ms, 16 kept queued,
give every picture as it arrives (177 of 178 in a test). Each picture is decoded on the reader's thread; the game's
thread takes the newest decoded picture and its packet (`sceVideo::get_bitstream` hands that packet to the video
messages as it is).

With no `EYETOY_CAMERA` set, a shown, played game uses the EyeToy when one is plugged in (bound or not), else the PC's
webcam. `tools/eyetoy_camera_setup.cpp` prints the binding's state and binds; `tools/ov519_check.cpp` reads the
camera and prints frame counts and decode results only. Neither saves a picture.

Played by hand with the EyeToy (2026-12-03): the save dialog's Yes pressed by a wave, Beat Freak played, a profile
made, Wishi Washi played.

## Speed on the camera's screens (2026-12-03)

With the EyeToy the game fell to 36 to 40 frames a second in the hub and on the profile screens, and the menus
stuttered. Three causes, all in the renderer, none in the camera:

- **The same textures decoded again.** In the hub the game uploads the camera's picture (320 x 240, CT32) into the GS
  memory under its 256 x 1024 T4 texture and puts the texture back, every frame. The pages' generations moved, so the
  texture was uploaded pixel by pixel and decoded again (262,144 texels) each frame. Now a texture whose pages changed
  is first compared by the bytes it reads (its data and its palette: a hash): if they are those of a version decoded
  before (three are kept per TEX0), that one is used. The GPU's copy is keyed by the texture object, so going back to
  an older one sends it again, as it must.
- **The same uploads swizzled again.** A transfer that fills whole pages (its width the buffer's, both multiples of the
  page) writes one run of bytes from its BP. The second time the same data comes to the same place, the run is kept;
  later it is copied back instead of written pixel by pixel. Four transfers are kept per place: on the name entry
  screen two 256 x 1024 T4 textures take turns at one place several times a frame.
- Smaller: the VU's FTOI used `ldexp` (a library call per component; now a multiply by 2^n, exact), the vertices'
  32-bit V3 / V4 UNPACKs are copied as they are, the DMA's pieces are appended as runs, and buffers are kept between
  batches.

The hub walk runs in 7.5 s headless instead of 12.1 s. Name entry (the slowest screen, the camera on) went from 20 ms
a frame to 11, the profile screens from 11 to 8. `EYETOY_TRACE_FRAMES=1` prints the host's time for every 60 frames
and the slowest. The captured pictures are byte-identical to the previous build's (the hub walk, 12 frames; profile
creation, 37 frames; Wishi Washi, 71 frames). With frames under the display's period the engine's pacer ends each
frame on the display's refresh again, and the menus no longer stutter.

## The clip pass: Wishi Washi's windows (2026-12-03)

Played with the EyeToy, Wishi Washi's 3D broke: as the camera moved between windows, large polygons of the window
frames and curtains covered the screen while the player was wiping. The mini-games' clip pass (254 pairs, uploaded at
149 in Wishi Washi; the skinning pass's end, 832, and the relocated cull's, 1061, are patched "b 155" into it) had been
answered by the lit mesh alone, leaving the clipping to the GPU. Its microcode, read from the frame's MPG uploads:

- per vertex, f = C (position, 1) with C at 768-771 (columns), and the guard band's g = f * 772 + f.w * 773
  (Wishi Washi: 772 = 0.625, 0.21875, 1, 1; 773 = 0), each tested with CLIPW;
- a strip triangle not culled before (its last vertex's position w negative: the cull's 779.w) whose three vertices
  lie beyond the same frustum plane gets ADC (779.w into its last vertex's w);
- one with a vertex beyond the guard band goes to the clipper (`bal vi10, 425`, in the 254 pairs uploaded at 403),
  which kicks the part inside itself, and gets ADC.

The guard band keeps the GS's coordinates in range. A vertex past it (just before the eye, or far to a side)
projects beyond what XYZ2's 16-bit 12.4 coordinates hold, and the triangle drawn whole wraps across the screen: the
broken frames. `clipPass` in `runtime/eyetoy_vu1.cpp` does the same for the lit mesh's batch: the trivial rejection, and
for a triangle crossing the guard band a Sutherland-Hodgman clip against its six planes in homogeneous space (the
vertices' position, ST, colour and normal interpolated), each clipped polygon made into lit mesh vertices and drawn as
a fan with the batch's PRIM before the batch. It applies to the batches that reach the full clip pass (started there,
or through a cull or skinning pass whose end branches into it). The hub's flags-only form (154 pairs) is unchanged.

After: every window of the Wishi Washi walk draws whole, and things the broken polygons hid show (a lamp and a
gecko at one window, a creature at another). The hub walk and profile creation are byte-identical to before.

## The picture bobbing up and down (2026-12-03)

The game draws 640 x 224 fields, as on a TV. Every other frame it moves context 1's XYOFFSET down by half a line:
(1728, 1936.0), then (1728, 1936.5), traced with `EYETOY_TRACE_OFFSET=1` (the offsets each frame, printed at the
frame's end). On an interlaced TV that half line puts each field on its own lines. Drawn progressively and scaled to
the window (224 lines to 720 or 1080), it became a 2 to 5 pixel jump of the whole picture at 30 Hz. The player saw
the screen "going up and down a lot".

vertexKick now takes the Y offset in whole lines only (`& 0xFFF0`), so every frame is drawn in one place. In the hub's
still frames, consecutive captures went from a 2 pixel shift each frame (720 lines) to identical pictures.

The clip pass checked across the eleven game walks (clip camera, frames 3000 to 7200 every 300, against
`runtime/eyetoy_vu1.cpp` from before it): nine games identical in all 15 frames. Wishi Washi differs in 11, its
windows' frames now clipped. Disco Stars differs in one (frame 6600): before, one grey polygon wrapped over the whole
screen; now the dancer and the stage are drawn. Its camera-close shot crosses the guard band the same way.

## Linux (2026-12-03)

The port built on Linux at the first try: Ubuntu under WSL (GCC 15, CMake 4.2, Ninja), `cmake -S . -B build/linux`
and `cmake --build build/linux`, BozoEngine's SDL3 built for X11 and Wayland, FFmpeg found through pkg-config.
`eyetoy-headless` walks to the hub with no unknown register access. The window build's offscreen captures (Mesa's
llvmpipe) match the Windows build's (NVIDIA) at five hub frames: the largest difference is 24 levels on a few edge
pixels; under 0.01% of pixels differ by more than 8.

The camera on Linux: `runtime/eyetoy_camera_v4l2.cpp`, Video4Linux2, behind the same `openWebcam` / `webcamFrame` as
Media Foundation's webcam on Windows (`EYETOY_HOST_WEBCAM` in `eyetoy_camera_mf.h`). The capture devices are listed
with the EyeToy first (the kernel's gspca_ov519 driver: `driver` "ov519"), so a played game with one plugged in gets
it, else the first webcam. YUYV is read directly; MJPEG and JPEG (all gspca_ov519 offers) through libavcodec's MJPEG
decoder (gspca leaves out the Huffman tables; FFmpeg's defaults are the standard ones), full-range JPEG samples moved
to video range as Media Foundation gives them. No setup: V4L2 devices are open to the desktop's user, unlike the raw
USB device a libusb reader would need (a udev rule). gspca leaves the sensor's mirror bit off (Sony's OV519.IRX sets
it), so HFLIP is set off and the picture is mirrored in software as every webcam's is.

Untried: WSL's kernel has neither gspca_ov519 nor v4l2loopback, so nothing has read a V4L2 device yet. It needs a
real Linux PC with the EyeToy or a webcam (a hand test).

## The player release (2026-12-03)

The release tooling is the ports' shared one, adapted from Shinobido_WOTN_Recomp's (itself TMB_Recomp's): `EyeToy
Launcher.exe` (launcher/), `tools/eyetoy_build.py` (the build on the player's PC), the build kit
(`tools/make_build_kit.py` and its MSYS2 pins: GCC, CMake, Ninja, an embeddable Python, an LGPL FFmpeg with the
MPEG-2 decoder only, SDL3 and ImGui sources), `tools/make_release.py` (the zip: the launcher, `source\` from a commit
plus the pinned BozoEngine, `kit\`, the licences), `tools/apply_update.py`, `recomplauncher.json` and the tag-driven
workflow, which only drafts a release. `tools/fresh_mtimes.py` (portkit) re-dates the release's files before a build.

What EyeToy needed of its own:
- The build reads `SCUS_973.19` (its SHA-1 checked), `SYSTEM.CNF` and `MODULES/*.IRX` from the disc; the game reads
  the rest (`DATA.WAD`, the movies) from `game\disc.iso`, a hard link to the player's image when it can be. The
  prepared ELF keeps the executable's symbols: no symbol map is staged.
- CMake: `EYETOY_FFMPEG_ROOT` (the kit's static FFmpeg, handed to BozoEngine; our movie player includes libavcodec
  itself, so its headers are added to our targets), `EYETOY_GUI_SUBSYSTEM` (no console, linked static: one 46 MB
  exe, no DLL), the window's icon resource.
- The compile job count follows the free memory (1 GB a job; a compiler on the game's code peaks at 0.55 GB). The
  first test build, with 16 jobs while two other ports built, failed with "cc1plus.exe: out of memory".

Tested from a test zip (`0.1.0-test.1`, 144 MB) unzipped into a folder with a space, with Shinobido's kit (the same
pins): the launcher's `--version` and `--self-check`, the disc check (the real disc accepted, a file of zeros
refused), the whole build offline (configure 3 min, the compile about 6 min alone on 16 threads), the staged game's
hidden hub walk byte-identical to the development build at five frames, and the intro movie decoded by the kit's
FFmpeg. Then by hand, from a second test zip (`0.1.0-test.2`): the launcher's Prepare (5 min 19 s: configure 109 s,
tools 23 s, compile 162 s, on a PC shared with other builds) and Play with the EyeToy. Not yet:
the release workflow on GitHub (it needs a tag, the owner's go).
