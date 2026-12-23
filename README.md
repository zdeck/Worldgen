# Worldgen

A standalone procedural geography generator built on Crease. Worldgen owns the generation algorithms and exports geographical data; games such as Caravel can consume that data without depending on this application.

## Current version: 0.9.2 — terrain color detail and navigation correction

- Seeded archipelago layouts with one primary island and several smaller satellite islands.
- Independent island coastlines with irregular coves and points.
- Seed-specific mountain ranges, broad massifs, volcanic cones and interior basins.
- Thermal relaxation and drainage-based river carving as separate, repeatable terrain modifiers.
- Slope/elevation diagnostic coloring with explicit ocean, shoreline, lowland, and highland colors. The world-aligned terrain texture spans the full 4,096 m map extent and is evaluated at 4x the heightmap sample density for crisper color boundaries.
- Orthographic camera with orbit, camera-relative keyboard pan and mouse pan, plus a live metre scale bar.
- 4,096 × 4,096 m map dimensions (4.096 km per side), with 32 m sample spacing.
- Elevation and erosion thresholds scaled consistently with the larger horizontal world units.
- Enlarged satellite islands with spacing tuned to keep them distinct.

The terrain generator is code-first: island placement and geological features are generated from the seed rather than selected from hand-authored maps.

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
| Right mouse drag | Orbit around the archipelago |
| Middle mouse drag | Pan (drag direction follows the cursor) |
| WASD / arrow keys | Pan |
| Mouse wheel | Zoom |
| R | Regenerate with the next seed |
| Generation panel | Edit seed and terrain settings, then generate |
| Thermal erosion | Apply one talus-relaxation pass |
| Drainage / river carving | Apply one flow-routing and incision pass |

## Architecture direction

Worldgen is separate from Caravel and from Crease's water-rendering work. Generated geography is intended to become independent data layers (elevation, bathymetry, land/water mask, drainage, climate and biome data) with a game-neutral export format.

Planned progression:

1. Continue improving archipelago placement and island-scale geological variation.
2. Add ocean bathymetry, continental shelves and coastal processes.
3. Expand watersheds and erosion beyond the current prototype modifiers.
4. Add tectonic and climate systems.
5. Establish stable import/export and automated generation tests.

## Current limitations

- Ocean color is inferred from low-elevation heightfield cells; realistic bathymetry and a separate ocean-depth data layer are not yet implemented.
- Island elevations are a first-pass kilometre-scale model; settlement-friendly coastal gradients and sea-level distribution still need calibration.
- The terrain is not a full tectonic or sediment-transport simulation.
- Build and runtime verification must be completed on a Windows machine with the local Crease checkout.
