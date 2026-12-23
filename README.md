# Worldgen

A standalone procedural geography generator built on Crease. Worldgen owns the generation algorithms and exports geographical data; games such as Caravel can consume that data without depending on this application.

## Current milestone: 0.6 — geological variety

- Seeded irregular island coastline using domain-warped fractal value noise.
- Seed-specific combinations of independent mountain ranges, broad massifs, volcanic cones and interior basins.
- Thermal relaxation and drainage-based river carving as separate, repeatable terrain modifiers.
- Slope/elevation diagnostic coloring.
- Orthographic isometric viewer with pan and zoom.

The terrain generator is code-first: geological features are generated from the seed rather than selected from hand-authored island meshes or fixed templates.

## Requirements

- Windows 10/11, x64
- Visual Studio 2022 with Desktop development with C++
- CMake 3.25+
- vcpkg, with `VCPKG_ROOT` set
- A local Crease checkout (default expected location: `C:\\dev\\Crease`)

Worldgen is a separate repository and adds the local Crease checkout as a CMake subdirectory. Its vcpkg manifest declares the dependencies needed by the combined build.

## Build and run

Open **Developer PowerShell for VS 2022** from the repository directory:

```powershell
cmake --preset windows-debug
cmake --build --preset windows-debug --config Debug --target worldgen
.\\build\\windows-debug\\bin\\Debug\\worldgen.exe
```

If Crease is elsewhere, change `CREASE_SOURCE_DIR` in `CMakePresets.json` or pass it during configure:

```powershell
cmake --preset windows-debug -DCREASE_SOURCE_DIR=C:/path/to/Crease
```

For subsequent updates, run the local build immediately after pulling:

```powershell
git pull
cmake --build --preset windows-debug --config Debug --target worldgen
```

## Controls

| Input | Action |
|---|---|
| Middle mouse drag | Pan |
| WASD / arrow keys | Pan |
| Mouse wheel | Zoom |
| R | Regenerate with the next seed |
| Generation panel | Edit seed and terrain settings, then generate |
| Thermal erosion | Apply one talus-relaxation pass |
| Drainage / river carving | Apply one flow-routing and incision pass |

## Architecture direction

Worldgen is separate from Caravel and from Crease's water-rendering work. Generated geography is intended to become independent data layers (elevation, bathymetry, land/water mask, drainage, climate and biome data) with a game-neutral export format.

Planned progression:

1. Improve geological variety and terrain formation.
2. Expand erosion, watersheds and coastal processes.
3. Generate multi-island archipelagos and ocean bathymetry.
4. Add tectonic and climate systems.
5. Establish stable import/export and automated generation tests.

## Current limitations

- The viewer currently generates one island, not a complete archipelago.
- The terrain is a procedural heightfield, not a full tectonic or sediment-transport simulation.
- Build and runtime verification must be completed on a Windows machine with the local Crease checkout.
