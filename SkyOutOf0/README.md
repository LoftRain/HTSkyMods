# Out of Zero
<p align="center">
<img alt="Package name" src="https://img.shields.io/badge/package-out--of--0-orange">
<img alt="Version" src="https://img.shields.io/badge/version-v1.1.0-blue">
<img alt="SDK version" src="https://img.shields.io/badge/SDK_version->=v1.10.0-blue">
<img alt="Game edition" src="https://img.shields.io/badge/game_edition-All-blue">
</p>

A general optimization mod for Sky.

## Features
- FPS limitation unlock.
- **Under development...**

## Compatibility
- Sky PC **0.35.6** (build `0.35.6.433304`) — current target, verified with
  `tools/verify_sky.py`.
- Sky PC **0.35.2** (build `0.35.2.426499`) — previous target; the same
  signature matches the current build.

Verified limiter layout for `0.35.6.433304`:

| Item | Value |
| --- | --- |
| Limiter function | RVA `0x1B43A20` (VA `0x141B43A20`) |
| Requested FPS field | `self + 0x4AC` |
| Display refresh field | `self + 0x4A8` |
| Rate-selection branch | `JA` at `+0xBA`, patched to `JMP` |

The signature and the branch are version-specific. After a game update, run

```sh
python tools/verify_sky.py "path/to/Sky.exe"
```

or `mingw32-make verify SKY_EXE="path/to/Sky.exe"`. A non-zero exit code (or
`[Out of 0] Unsupported Sky build` in the loader console) means the signature
needs to be refreshed.

## Build
Requires an MSYS2 UCRT64 (or equivalent MinGW-w64) toolchain and the HT Mod
Loader SDK under `../libraries/htmodloader`:

```sh
mingw32-make
```

The output is `dist/out-of-0.dll`. Install it together with `manifest.json`
under `<game>/htmodloader/mods/out-of-0/`.

## Changelog
- **v1.1.0** — Updated for Sky `0.35.6.433304`: verified the limiter signature
  and object offsets, hardened the branch patch (it now also checks the
  target-rate load, the display-rate fall-through, and the `VCVTSI2SD` target),
  added `tools/verify_sky.py`, and fixed `make clean`.
