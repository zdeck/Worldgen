# Worldgen

A standalone procedural geography generator built on Crease. Worldgen owns the generation algorithms and exports geographical data; games such as Caravel can consume that data without depending on this application.

## Current version: 1.9.11 — open river-mouth banks

- Replaces the centered offshore mouth bar with two shallow, rounded bank lobes, preserving an open channel through the river outlet.
- Reapplies outlet sediment after drainage incision, so repeating the river-carving pass retains the expanded banks instead of cutting them away.
- Keeps river carving itself unchanged and rebuilds the underwater skirt from the resulting shoreline.

## Previous version: 1.9.10 — softened river-mouth deposits

- Replaces the narrow wedge-shaped outlet deposit with a rounded, shallow elliptical bar and eased height profile to reduce large triangular terrain facets.
- Retains smaller deposits along existing river banks, then rebuilds the underwater skirt around the expanded shoreline using the configured slope.
- Keeps deposition localized to the outlet rather than scattering sediment inland or creating disconnected offshore deposits.
- River carving remains unchanged; this update only adjusts sediment-deposit geometry.

## Previous version: 1.8.6 — 1:1 submerged coastal skirt

- Extends terrain mesh elevations below sea level from the nearest shoreline at a 1 m vertical drop per 1 m horizontal distance.
- The underwater skirt continues across ocean and lagoon samples to the map edges, removing the abrupt vertical terrain cut at the shoreline.
- Leaves above-water island relief, the fixed sea-level datum, and the separate bathymetry depth field unchanged.

- Places generated land elevations above the fixed 11.2 m sea-level datum, while retaining island-size-scaled relief.
- Ocean cells remain below the water datum; the existing metre-based bathymetry depth curve remains unchanged.
- Updates the proportional-profile validation to compare land relief relative to sea level.

- Keeps landform elevation, beaches, and erosion features proportional to island footprint.
- Restores a fixed 11.2 m sea-level datum at all map widths, rather than scaling the waterline to 0.35 m on a 128 m map.
- Keeps the existing metre-based bathymetry depth curve, including the 8 m nearshore shelf, independent of island scale.

- Restores vertical terrain scaling with map cell size so mountains, hills, beaches, and erosion features scale with the island footprint instead of remaining 4 km tall on small maps.
- Sea-level classification and shoreline/elevation colour thresholds follow the same landform scale.
- Ocean-floor depth remains generated independently in metres; the nearshore depth profile is not multiplied by map cell size.
- Replaces the previous fixed-height validation with a proportional-profile check: the same seed and island type must retain the same normalized elevation profile at 128 m and 4,096 m widths.

- Decouples vertical terrain dimensions from horizontal map cell size. The established 4,096 m terrain profile is now used as the fixed physical-height reference at every supported world width.
- Keeps the 11.2 m sea-level datum and the existing metre-based offshore bathymetry profile, including the 8 m nearshore shelf depth.
- Applies the same vertical reference to atoll and low-island elevation, thermal talus, coastal erosion, river incision and valley depth, and sediment deposits.
- Keeps horizontal footprint, sample spacing, bathymetry shore-distance calculations, and climate latitude span tied to actual world dimensions.
- Adds deterministic validation that standard and atoll terrain retain identical physical elevations when generated at 128 m and 4,096 m widths with satellites disabled.

- Replaces the probe's iterative bilinear-height intersection with nearest-hit ray intersection against the exact two triangles used by Crease's terrain mesh.
- The probe now selects the first visible terrain surface along the camera ray, including steep slopes and ridge silhouettes, instead of potentially jumping through a ridge to terrain behind it.
- Adds deterministic validation checks for flat ground, a steep plane, and first-hit selection on a ridge.
- Leaves terrain generation, shoreline classification, ocean depth, and vertical scaling unchanged.

## Previous version: 1.8.2 — fixed vertical terrain reference

- Temporarily made landform heights independent of world width. This was superseded in 1.8.3 because it made mountains disproportionately tall on small maps.
- Kept bathymetry depth in metres.

## Previous version: 1.8.1 — rendered-surface elevation probe

- Replaces the probe's iterative bilinear-height intersection with nearest-hit ray intersection against the exact two triangles used by Crease's terrain mesh.
- The probe selects the first visible terrain surface along the camera ray, including steep slopes and ridge silhouettes, instead of potentially jumping through a ridge to terrain behind it.
- Adds deterministic validation checks for flat ground, a steep plane, and first-hit selection on a ridge.
- Leaves terrain generation, shoreline classification, ocean depth, and vertical scaling unchanged.

## Previous version: 1.7.4 — broader sandy atoll beaches

- Extends the sandy shoreline classification across low-gradient coastal slopes, so atoll beaches no longer show a brown earth band before reaching the grass plateau.
- Lightens the sand palette and increases its blend strength while retaining the existing low atoll elevation profile.

## Previous version: 1.7.3 — softened lagoon entrance channels

- Widens the angular transition at lagoon entrances so channel banks taper into the reef instead of forming steep cut walls.
- Retains the existing inlet count and opening widths while spreading the bank slope over a broader distance.
- Keeps the 1.7.2 low-relief outer beach, lagoon-facing slope, and barely elevated grassy plateau.
- Retains variable reef thickness, one-to-three lagoon entrances, and independent standard / low / atoll satellite profiles.
- Atolls now generate one to three naturally shaped lagoon entrances, with variable ring thickness around the circumference.
- Adds independent satellite island profiles: Standard (full hills/ridges/mountains), Low island (rolling low relief), and Lagoon / atoll. Satellite terrain type is independent of the main island, so standard mountainous satellites can surround a lagoon atoll.
- Strongly negative satellite spacing can place islands within the main island's footprint, including the central lagoon at -1000 m, where the generated satellite landform can occupy the lagoon.
- The 1.6.0 coastal erosion and drainage sediment-deposit modifiers remain separate manual passes.

- Adds a distinct Lagoon / atoll island type: a low, irregular reef ring enclosing a central lagoon, with a natural ocean inlet. The island-type choice is independent of the existing archipelago layout controls.
- Adds repeatable Coastal erosion and Drainage sediment deposits buttons alongside thermal and river-valley erosion. Coastal erosion retreats exposed shore slopes without cutting below sea level; sediment deposition raises low-energy river reaches and banks, with stronger deposits on larger channels.
- Each terrain modifier is a separate pass on the currently displayed heightmap. Pass counters reset when a new island is generated.
- The 1.5.0 island sizing, spacing and archipelago layout controls remain available.

## Previous version: 1.4.0 — archipelago layouts and river valley shaping

- Adds four deterministic archipelago layouts: balanced, island chain, clustered and scattered.
- Adds shallow valley shoulders around D8 channels, with width and depth responding to stream order and discharge.

## Previous version: 1.3.0 — workflow and usability update

- The control panel can now be resized and repositioned; its size and position persist for the session.
- Generation controls show a clear dirty-state warning whenever the entered seed or terrain settings differ from the currently displayed map.
- Export now asks for confirmation before replacing an existing `exports/worldgen_<seed>.json` file.
- The export schema and geography-generation algorithms are unchanged.

## Previous version: 1.2.0 — diagnostic and export caching update

 - River network diagnostics and watershed delineation share a D8 discharge backbone for channel thresholds, Strahler ordering and ocean-connected basin outlets. MFD accumulation remains dedicated to terrain erosion.\n- Adds a latitude- and elevation-based mean-temperature estimate, using a 6.5 °C/km environmental lapse rate.
- Refines prevailing-wind moisture transport: air parcels trace upwind, off-map approaches and ocean crossings replenish humidity, orographic uplift removes moisture through precipitation, and a small land-surface recharge prevents permanent inland drying. Background precipitation is now retained more evenly across flat terrain, while stronger orographic uplift remains the main directional rainout driver. The rainfall diagnostic evaluates local windward lift over a 256 m fetch so precipitation is not restricted to a narrow one-cell coastal fringe.
- Adds a configurable satellite coastline gap from -400 m (overlapping/merged islands) to +800 m, with small deterministic placement variation.\n- Increases per-pass drainage incision strength by 50% and raises its per-cell cap by 50%.\n- Adds configurable latitude, wind travel direction, and wind strength, with separate temperature and relative-rainfall map views.
- Climate settings are staged and recalculated explicitly; terrain regeneration and erosion refresh the climate layers automatically.
- Climate output is an intentionally simplified annual-climate foundation, not a calibrated weather or atmospheric simulation. The 2 km upwind trace and relative rainfall index are tuning parameters, not physical forecasts.

- Adds a biome diagnostic layer derived from the temperature, relative rainfall, and elevation fields.
- Classifies tropical rainforest, tropical seasonal, hot desert, temperate forest, temperate grassland, dry shrubland, boreal forest, tundra, and alpine terrain.
- Biome output is categorical and diagnostic only; no vegetation geometry or game-specific ecology is generated.
- The biome diagnostic blends neighbouring land classifications across an approximately 80 m transition footprint; uniform biome interiors retain their original colours and ocean pixels are excluded from the blend.

- Adds seed-specific, seamless multi-scale shoreline variation. Broad coastal lobes form bays and headlands, with finer coves and points layered on top; each island receives an independent coastline pattern.
- Adds a generation control for 0–8 satellite islands, independent of the main island.

## 1.2.0 performance notes

- The 4x biome diagnostic now samples each diagnostic-grid position once and reuses it for neighbouring transition blends. The previous implementation remains as a reference path in the local validation suite, which compares biome texture bytes at all three supported world scales.
- Export reuses the latest hydrology, climate and bathymetry fields produced during map refresh. Climate recalculation refreshes the cached climate field, and a changed seed refreshes bathymetry before export. Exported layer values and the v1 JSON schema are unchanged.

## Geography export format v1

Use **Export geography JSON** in the Geography Export panel to write the currently generated terrain to `exports/worldgen_<seed>.json`, relative to the application's working directory. An existing file with the same seed is replaced.

The document identifies itself with `format: "worldgen-geography"` and `format_version: 1`. The format version is independent of the Worldgen application version. The export records the generator version, seed, grid dimensions, sample spacing, sea level, generation settings, climate settings and erosion pass counts.

All nine data layers use the native heightmap grid (129 × 129 samples), flattened in row-major order: each z row contains x samples in increasing order. Every layer therefore contains `width_samples * height_samples` values:

| Layer | Meaning |
|---|---|
| `elevation_m` | Terrain elevation in metres |
| `bathymetry_depth_m` | Ocean depth in metres; zero on land |
| `land_mask` | 1 for land, 0 for ocean |
| `stream_accumulation_d8` | D8 upstream contributing-cell accumulation |
| `stream_order_strahler` | Strahler river order; zero outside mapped streams |
| `watershed_id` | Basin identifier; zero where no significant basin is assigned |
| `temperature_c` | Estimated mean temperature in degrees Celsius |
| `rainfall_index` | Relative rainfall index from 0 to 100, not millimetres |
| `biome_id` | Categorical biome identifier listed in `biome_ids`; 255 denotes ocean |

Biome IDs are stable within format version 1: tropical rainforest 0, tropical seasonal 1, hot desert 2, temperate forest 3, temperate grassland 4, dry shrubland 5, boreal forest 6, tundra 7, alpine 8 and ocean 255. The export contains data only: it does not prescribe game objects, vegetation, resource placement, navigability or rendering.

## Validation

The Geography Export panel includes **Run generation validation**. It checks five fixed seeds (1, 42, 1337, 8675309 and 0xDEADBEEF) at 128 m, 1,024 m and 4,096 m world scales (15 seed/scale combinations). For each case it verifies exact repeatability of terrain, hydrology, climate and bathymetry; distinct terrain across the selected seeds; expected native layer sizes; finite numeric values; valid biome IDs; and zero bathymetry on land.

Every geography export is also checked before it is written: the JSON is serialized and parsed again, all nine layer arrays are checked against the grid dimensions, numeric values are checked for finiteness, and land-mask/biome/bathymetry relationships are validated. The completed file is then reopened and parsed to verify that the on-disk document matches the generated document.

These checks run locally in the application; no CI or external build service is required.

## Earlier geography foundations

- Watershed basins and Strahler stream ordering, derived from a deterministic steepest-descent drainage backbone while retaining multiple-flow accumulation for erosion and flow visualization.

- Seeded archipelago layouts with one primary island and several smaller satellite islands.
- Independent island coastlines with irregular coves and points.
- Seed-specific mountain ranges, broad massifs, volcanic cones and interior basins.
- Thermal relaxation and drainage-based river carving as separate, repeatable terrain modifiers.
- Priority-Flood and slope-weighted multiple-flow routing produce reusable flow accumulation. A separate steepest-descent drainage backbone derives Strahler stream order and groups catchments by significant river mouths. The watershed view shows basin divides and stream hierarchy.
- Independent ocean-depth data generated outward from the coastline, with a shallow continental shelf, continental slope and deeper offshore basin. Broad and medium-scale noise warps the distance field and adds coherent submarine ridges and troughs, avoiding uniform depth bands.
- A dedicated bathymetry diagnostic view with depth colors and 250 m contour bands; terrain elevation remains unchanged.
- Slope/elevation diagnostic coloring with explicit ocean, shoreline, lowland, and highland colors. Diagnostic textures are evaluated at 4x the heightmap sample density.
- Orthographic camera with orbit, camera-relative keyboard pan and mouse pan, plus a live metre scale bar.
- Configurable square world dimensions from 128 × 128 m to 4,096 × 4,096 m, with a fixed 129 × 129 heightmap. Sample spacing adjusts with world width; physical vertical terrain dimensions remain fixed to the established 4,096 m reference profile.
- Terrain overlay UV scale is recalculated on each generation so all diagnostic layers cover the full map at every island scale.
- The Generate button reuses the entered seed; the R hotkey generates a new random seed.
- Windward moisture traces the full upwind map extent, uses a scale-relative local uplift fetch, and retains more humidity inland to carry precipitation farther toward interior ridges.

Bathymetry is currently a generated data layer held separately from the terrain heightmap. Its shelf widths and depth profile are first-pass parameters for inspection and calibration, not a physical ocean simulation.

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
| R | Regenerate with a random seed |
| Generation panel | Edit seed, island scale and terrain settings, then generate |
| Map display | Switch between terrain, ocean bathymetry, river-network and watershed diagnostics |
| Thermal erosion | Apply one talus-relaxation pass |
| Drainage / river carving | Apply one flow-routing and incision pass |

## Architecture direction

Worldgen is separate from Caravel and from Crease's water-rendering work. Generated geography is intended to become independent data layers (elevation, bathymetry, land/water mask, drainage, climate and biome data) with a game-neutral export format.

The original implementation roadmap is complete. Worldgen 1.0 passed the local Windows build, multi-seed determinism suite, and geography export integrity checks. Version 1.1.0 reduced repeated diagnostic texture work and moved invariant basin setup out of the per-sample generation loop. Version 1.2.0 caches biome diagnostic samples and reuses derived geography fields during export. Version 1.3.0 added staged-generation safeguards, export overwrite confirmation and a resizable panel. Version 1.4.0 adds deterministic archipelago layouts and D8-driven river-valley shaping while retaining the balanced layout as the default.

## Current limitations

- Bathymetry remains a first-pass depth field, not a physically simulated seafloor. The v1 export records native-resolution data layers; diagnostic display textures are not exported.
- Island elevations and bathymetric shelf widths are first-pass kilometre-scale models; coastal shape now has multi-scale variation, but shoreline resolution remains limited by the 32 m source heightmap spacing.
- The terrain is not a full tectonic or sediment-transport simulation.
- Generation and export validation are deterministic within the same build/platform; cross-platform floating-point identity is not guaranteed.
