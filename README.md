# Alpines2k8Recomp

Native Windows static recompilation of All-Pro Football 2K8 (Xbox 360, USA,
title ID `54540807`, revision `0.0.0.2`), built with ReXGlue 0.13.1.

No game files, disc images, executables, or third-party assets are included in
this repository. You must supply your own legally dumped USA Xbox 360 copy of
All-Pro Football 2K8 (`default.xex`, `0A`, `0B`, `1A`, `1B`).

## Supported Release

* Title: All-Pro Football 2K8 (Xbox 360, USA)
* Title ID: `54540807`
* Media ID: `7744078F`
* Version: `0.0.0.2`
* `default.xex` SHA-1: `b03f8b477aa1af88d386d79f83c28277a47588a0`
* `default.xex` SHA-256: `981a57143b0a665b2220f72366e1368c5374b91c77a22d93945439d51a2cd28f`

## Features

* Native Windows x64 executable using Direct3D 12 via ReXGlue 0.13.1.
* Optional 2x internal resolution scaling (1440p downsampled) and 16x anisotropic texture filtering.
* Native XInput support for Xbox controllers alongside SDL3 + `gamecontrollerdb.txt` for PlayStation, Switch Pro, 8BitDo, and DirectInput controllers, with automatic Xbox controller deduplication.
* Loose-file mod loader via `APF_MODS` supporting `.iff` and `.cdf` archive overrides without modifying your disc files.
* Per-team helmet, shoulder, and sleeve decal orientation support via `helmet_logos.txt` inside the mods folder (`right`, `letters`, or `left` per logo ID).
* Optional ROV render target launcher (`scripts\play-1080p-rov.cmd`) for Direct3D 12 GPUs that show green wall specks under the standard RTV path.
* Playoff bracket fix that keeps your selected team name visible instead of blinking off.
* Safe startup wait for `global.iff` to prevent a race crash during initialization.
* Optional experimental gameplay and mode enhancements (disabled by default).

## Build Requirements

* Windows 10 or Windows 11 (x64) with Direct3D 12 GPU.
* Visual Studio with Desktop development with C++ and Clang tools for Windows.
* CMake 3.25+ and Ninja (included with Visual Studio C++ tools).
* ReXGlue 0.13.1 SDK for `win-amd64`.

## Quick Install (Windows)

Download `Alpines2k8RecompSetup.exe` from Releases, run it, choose your USA Xbox 360 ISO (or extracted disc folder containing `default.xex`, `0A`, `0B`, `1A`, and `1B`), and click Install. The installer verifies your disc copy, extracts the required files, installs the PC build, and creates Desktop and Start Menu shortcuts. Run it again and click Uninstall to remove installed files while keeping your saves and mods.

## Building and Running

1. Extract your USA Xbox 360 disc dump so that `default.xex`, `0A`, `0B`, `1A`, and `1B` sit inside `input\`.
2. Verify your files:
   ```powershell
   pwsh -File scripts\verify_dump.ps1
   ```
3. Point `REXGLUE_SDK` at your ReXGlue 0.13.1 `win-amd64` SDK folder (or place it at `sdk\win-amd64`), then run:
   ```bat
   scripts\build.cmd
   ```
4. Launch in a window or fullscreen:
   ```bat
   scripts\play.cmd
   scripts\play-1080p.cmd
   scripts\play-1080p-rov.cmd
   ```

Saves, logs, and shader caches stay inside `run\`. Place optional `.iff` or `.cdf` overrides inside `mods\`.

## Controls and Kicking

Xbox controllers work natively over XInput. PlayStation, Nintendo Switch Pro, and other controllers work through SDL3 using `run\gamecontrollerdb.txt`. Both backends stay active together with `--hid.drivers=xinput,sdl3`, and Xbox controllers are read once rather than duplicated.

All-Pro Football 2K8 does not use a traditional moving 3-click power bar for kicking. Field goals, extra points, punts, and kickoffs use the right analog stick:

1. Aim the on-field directional arrow with the left stick (accounting for wind shown on the wind indicator).
2. Pull the right stick straight back (down) and hold it to start the snap and kicker approach.
3. Push the right stick straight forward (up) right as the kicker plants their non-kicking foot to strike the ball.

Pushing too late or angling the stick diagonally reduces distance or hooks the kick. After impact, the game displays timing and aim feedback (`Perfect`, `Slightly Early`, `Very Early`, or `Late`).

## Launcher Integration

* **RecompLauncher / Quiver:** `recomplauncher.json` is included for automatic setup, disc checking, save tracking, and video/controller settings. Include it beside `apf2k8.exe` at the root of any release archive.
* **Hydra Launcher:** `hydra-source.json` provides the download source manifest template. Update the release zip URL and file size once a release archive is published.
* **recomp.fyi:** `.recomp.json` at the repository root follows schema `v1`.

## License

Copyright (c) 2026 AlpineStatic. This repository's source code and build scripts are licensed under the GNU General Public License v3.0 (GPL-3.0). See `LICENSE` and `THIRD_PARTY_LICENSES.md`.
