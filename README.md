# Worldgen

A standalone procedural geography generator built on Crease. Worldgen owns the generation algorithms and exports geographical data; games such as Caravel consume that data without depending on this application.

## Current milestone: 0.1

- Seeded procedural island heightfield.
- Irregular coastline using domain-warped fractal value noise.
- Crease terrain mesh rendering.
- Orthographic isometric camera.
- Middle-mouse / WASD pan and wheel zoom.
- Regenerate with **R** or the Worldgen panel.

This is intentionally a code-first prototype. No hand-authored island meshes or external terrain assets are required.

## Requirements

- Windows 10/11, x64
- Visual Studio 2022 with Desktop development with C++
- CMake 3.25+
- Ninja
- vcpkg, with `VCPKG_ROOT` set
- A local Crease checkout (default expected location: `C:\dev\Crease`)

Crease supplies the engine dependencies through its vcpkg manifest. Worldgen disables the Crease sandbox, tests and Tracy profiling when adding the engine as a subdirectory, avoiding duplicate executables and unnecessary profiling dependencies.

## Build and run

Open **Developer PowerShell for VS 2022**:

```powershell
git clone https://github.com/zdeck/Worldgen.git C:\dev\Worldgen
cd C:\dev\Worldgen
cmake --preset windows-debug
cmake --build --preset windows-debug
.\build\windows-debug\worldgen.exe
```

If Crease is elsewhere, change `CREASE_SOURCE_DIR` in `CMakePresets.json` or pass it during configure:

```powershell
cmake --preset windows-debug -DCREASE_SOURCE_DIR=C:/path/to/Crease
```

For subsequent updates, run the local build immediately after pulling:

```powershell
git pull
cmake --build --preset windows-debug
```

## Controls

| Input | Action |
|---|---|
| Middle mouse drag | Pan |
| WASD / arrow keys | Pan |
| Mouse wheel | Zoom |
| R | Regenerate with the next seed |

## Architecture direction

Worldgen is separate from Caravel and from Crease's water-rendering work. The generated geography will ultimately be represented as independent data layers (elevation, bathymetry, land/water mask, drainage, climate and biome data) and exported in a game-neutral format.

Planned progression:

1. More convincing island silhouettes and mountain structure.
2. Erosion, rivers and coastal shelves.
3. Multi-island archipelagos and ocean bathymetry.
4. Tectonic and climate simulation.
5. Stable import/export format and automated generation tests.

## Current limitations

- Uses a small deterministic value-noise implementation rather than adding a third-party noise dependency.
- The first viewer is a single island, not a complete archipelago.
- The current heightfield is a prototype and does not yet model realistic erosion, geology or ocean depth.
- Build and runtime verification must be completed on a Windows machine with the local Crease checkout.
