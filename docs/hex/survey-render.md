# Renderer and host survey for hex (2026-12-25, read-only; play `cf99f494`)

MV = `src/render/MapView.cpp`, MW = `src/render/MapWindow.cpp`, MC = `apps/oc4core/MapCapture.cpp`. Nothing was run; check before trusting.

## Mapping (no central function today)
- World origin = SW corner; plot (x,y) spans `[x,x+1)*S`. `S()` = `map.plotSize` (MV:1278) from `GC.getPLOT_SIZE()` (MC:1552). `worldW()/worldH()` MV:1279-1280, `worldSize()` MV:7110.
- Inline `(v+0.5f)*S()` centres: MV 1154 1250 2260 2261 2948 3234 3280 3282 3295 3374 3764 4097 4122 4323 4461 4909 5466 6068 6274 6893 7005; MW 584 1012 1032 1256 1294 2046 2553 2660 2785 2805 2870 2874; `plotPoint(x+0.5,y+0.5)` MW:559, 641, 727, 735, 758.
- Floor to plot: MV 2136-2141, 2301, 2793, 3364, 3663, 7117 (`plotAt`), MW:1294.
- Plot units cross the API as "x+0.5" floats: `MapWindow::look()` MW:3826, `lookAtPoint/centerOnPoint/enterBattleView`, `triggerEffect`, sound places (Interface.cpp:207, 487; Screens.cpp:884; MV:4249, 6012).
- X wrap: mesh drawn at -worldW, 0, +worldW (MV:5079-5108, water 5156-5174, clouds 4610, far sheet 4823); objects by `wrapOffset` MV:4312. No Y copies.
- Shaders repeat `world.xy / plotSize` and floor: terrain MV:244, border MV:398, water vertex shader, models' `fogAt` Renderer.cpp:121-145.

## Picking
`groundAt` MW:519 (ray on a flat plane), `plotUnder` MW:886 -> `MapView::plotAt` MV:7113. `clickAt` MW:3785, `hoveredPlot` MW:866. Minimap: `onMinimap`, `jumpFromMinimap` MW:3286-3308.

## Terrain
- Mesh `buildTerrain` MV:2191: regular grid, `kSub`=16 quads a plot side (MV:39); heights also into an R32F texture (`renderer.setGround` MV:2233) that models use (`groundAt` Renderer.cpp:112); CPU lookup `ground()` MV:2735.
- `terrainHeight` MV:2134 = level (`baseLevel` MV:2053) blended bilinearly between 4 plot centres + relief - river beds.
- Hills/peaks `reliefSample` MV:2111: 16x16 TGA tiles between 4 centres by a 4-corner mask.
- Splatting `updateCells` MV:2670 (per tile between 4 centres, up to 6 entries, into `cellTex`), `PSTerrain` MV:241, art = 16-mask atlas.
- Per-plot texture `plotTex` RGBA16 (`updatePlots` MV:2480): terrain, hill/peak, fog, flags (1 water, 2 river, 16 south river, 32 east river, decal<<8).
- Water `buildWater` MV:2241, `levelHeight` MV:2299, shore at `kShoreDepth` MV:5184.
- Grid: `abs(p-round(p))` in PSTerrain; `measureGridLine` MV:1402.
- Fog: `fadeFog` MV:2456; blend between 4 centres in three shader copies (PSTerrain/`fogAt` MV:227, `waterKnown` in PSWater, Renderer.cpp:121). `fogged()` MV:5194. City-screen darkening `cityDark` MV:2445.
- HLSL is embedded in the C++; `MslShaders.inc`, `SpirvShaders.inc` are generated (`~/Civ4-Native/tools/shader-sync.sh <worktree>`), macOS runs the generated files.

## Rivers
Data `riverSouth` = isNOfRiver, `riverEast` = isWOfRiver, flows (MC:1736-1739). `addRivers` MV:3120 (4-bit corner mask -> `RiverArt` NIF + rotation, `cornerRiver` for borders). Also: river bed in `terrainHeight`, `cutTrees` MV:3462-3570, watermill sides MV:3305-3323, `riversBy`/`leafOnRiver` MC:739-789.

## Routes
`addRoute` MV:3227 (8-neighbour mask -> NIF by `connections`, else one piece a neighbour; `addOnGround` MV:3097 takes any degree), `addBridges` MV:3262.

## Borders, marks, path
- Culture borders `updateBorders` MV:2572, shader `cultureBorder` MV:183.
- Great Wall `traceGreatWall` GreatWall.cpp:14, `greatWallPoints` MV:3618, `addGreatWall` MV:3650, main.cpp:3124.
- Marks `drawMarks` MW:2488 (`groundToScreen` MW:2285, `kEdges`, `drawHatched` MW:2314, `drawTarget` MW:2433); sources Utility.h:163-171, main.cpp:2985-2999; founding border main.cpp:2923-2926 (3x3).
- Circles `drawGroundCircles` MV:1190; rings `drawRings` MV:1135; path `drawPath` MW:2839; signs/bubbles/pins/yields MW:2546, 2749, 2652, `drawYieldSymbols` MV:4873; gamepad reticle MW:1370-1380, stepping MW:1294, 1040.

## Features, improvements, cities
`buildFeatures` MV:2856 (a NIF at each plot corner for the mask of its 4 plots), ice `iceOverLand`/`landShare` MV:2791-2854, `cutTrees` MV:3360. `buildDecor` MV:3286, farm layouts `plotLayout` MC:791. `buildCities` MV:3726, harbours `placeShoreBuildings` MV:3912.

## Units
`buildUnits` MV:4047: yaw = -direction*45 degrees (`UnitView.direction`, MC:1846). Grid differences used for facing a target (MV:4088-4093) and battles (MV:4259-4290). Walk filter `plots < 3.5` MV:4113. Numpad main.cpp:1318-1336; gamepad PadMap.h:172-190.

## Minimap, globe, camera, city screen
- Minimap: ground is a top-down render (`drawMinimapGround`, `minimapCamera` MV:6602-6658); over it a one-pixel-a-plot image (`paintMinimap` MV:2382); aspect MW:3191, 2075; camera box MW:3204-3232; `drawScreenMinimap` MW:3236.
- Globe `globeBend` (GlobeBend.h, Renderer.h:161), `globeShape` MW:2269; far ground `drawFarGround` MV:4779, `overSeam` MV:6096.
- Camera `keepOnMap` MW:536, `targetHeight` MW:578, `farthestZoom` MW:488. Host: `Interface::lookAt` Interface.cpp:1790, `Engine::TriggerEffect` Utility.cpp:174, `Interface::soundPlace` Interface.cpp:198, main.cpp:1075.
- City screen `enterCityView` MW:636; workable plots via Python `getCityIndexPlot(i)` (MC:1626-1650); clicks main.cpp:2657-2668.

## Tests
`tests/pad_map_test.cpp:96-100` pins numpad steps; `tests/path_reuse_test.cpp` FAStar on a square grid; `tests/vulkan_smoke_test.cpp` renders a 2x2 `MapSnapshot`.

## Path finder and keys (host)
- `apps/oc4core/FAStar.cpp:203-233` `createChildren`: table W, S, E, N, NW, SW, SE, NE; `range = cardinalOnly ? 4 : 8`; `nodeAt` :17-24 wraps. Ties: lowest f, then most recently added, so neighbour order decides equal routes and the checksum.
- Shown path: main.cpp `findPath` ~809-845, `missionPath` ~868-905, `window.setPath` 2875/2883.
- Keys: main.cpp:1319-1336 numpad; `src/render/KeyMap.h:54` Option+arrows; `PadMap.h:170-190`.
- Own copy of plotDistance: Interface.cpp:1203-1210.

## Test commands
```bash
CIV="$HOME/Applications/Sikarugir/Civilization4.app/Contents/SharedSupport/prefix/drive_c/Program Files (x86)/Steam/steamapps/common/Sid Meier's Civilization IV Beyond the Sword"
B=<worktree>/build/Release
# 100 turns, no window; add --mod $HOME/Civ4-Native/mods-src/HexMap for hex
OC4_DOCUMENTS=$(mktemp -d) DYLD_LIBRARY_PATH=$B/gamecore $B/bin/oc4core --civ4 "$CIV" --turns 100 --map Fractal --size STANDARD --seed 7 | grep "^ *100 "
# a picture of a new hex game, offscreen
OC4_DOCUMENTS=$(mktemp -d) DYLD_LIBRARY_PATH=$B/gamecore OC4_PLAY_LOG=1 $B/bin/oc4core --civ4 "$CIV" --mod $HOME/Civ4-Native/mods-src/HexMap --play --map Fractal --size TINY --seed 7 --view-size 1600x900 --look 20,15,12 --exec-first ~/Civ4-Native/testgames/shots/reveal.py --keys "~" --view-seconds 8 --screenshot /full/path/out.png
```
Keys: `[x,y]` left click a plot, `(x,y)` right click a plot, `<x,y>` click a pixel (tests picking; `OC4_PLAY_LOG=1` prints the plot hit), `?<x,y>` mouse move, `~` Esc, `>` end turn, `^t` plot grid. `OC4_PATH_AT=px,py` shows the path line as if the right button were held there. `--turns N` before a picture plays N turns first. Without `--screenshot`, `--play`/`--view`/`--menu` open a real window: never on the Mac.
