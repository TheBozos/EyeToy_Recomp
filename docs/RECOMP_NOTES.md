# EyeToy_Recomp: notes

How the port of *EyeToy: Play* (NTSC-U, `SCUS-97319`) is made, stage by stage, and what each stage found. Written as the work goes.

## The disc

- Serial `SCUS-97319`, executable `SCUS_973.19`, SHA-1 `aeba6ae74e01512616f09358543472887563c6e9`.
- Layout, modules, the executable's sections and what is stripped: _to fill in_.

## Stages

1. Extract the disc (`scripts/extract_iso.sh`), check the executable.
2. Symbol map (`scripts/symbols.sh <reference.elf>...`): library names matched from other games' executables, then read by hand.
3. Recompile with bozo-recomp; unresolved jumps and code inside data are listed and handled.
4. Runtime: answer each kernel and library call the game makes; first frame, then the title, menus, gameplay.
5. Native drawing and sound, movies, save states, memory cards.
