# Changelog

All notable changes for players. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

### Fixed
- After an update, the game could still be the previous version's: EyeToy Launcher's Play started the game built before the
  update until you pressed Rebuild now, and RecompLauncher did not build it again at all, so the update's fixes
  were missing. Play now builds the game again first (only what changed), and RecompLauncher rebuilds it after each
  update.

## [0.1.0] - 2026-12-03

The first release: EyeToy: Play (USA, SCUS-97319) as a native Windows game, built on your PC from your own disc by the
launcher.

### Added
- **The launcher**, `EyeToy Launcher.exe`: checks your disc image, prepares the game from it on your PC (a few minutes,
  once), and starts it. Nothing of the game is in the download.
- **The EyeToy itself**, plugged into a USB port: the game sees it as the PS2 did. The first time, Windows asks once to
  let the game install the camera's driver (WinUSB, Microsoft's own).
- The menus, the profiles, all twelve mini-games and the Playroom with its fourteen camera effects; video messages,
  recorded and played back; the memory cards (your profiles and progress) in `%APPDATA%\EyeToy_Recomp`.
- Sound and music, the movies, gamepads and the keyboard; the settings (F2): display mode, render scale,
  anti-aliasing, texture smoothing, save states.

### Known issues
- Without an EyeToy the game uses the PC's webcam: written, not tried yet.
- Only Beat Freak and Wishi Washi have been played by hand with the real camera so far; the other mini-games were
  played with a recorded video as the camera.
