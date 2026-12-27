# Hex map: the renderer's notes (worker hex-render)

Branch `hex/render` in `~/Civ4-Native/src/oc4-hex-render` (off `hex/main`). State of 2026-12-25.

## Commits

| Commit | What |
|---|---|
| `558f5e10` | The flag `MapSnapshot::hex`, `src/render/PlotGrid.h` (the one place for centre, plot at a point, corners, world size, neighbours, distance), picking, camera, marks, path line, units and their facing, the ground (height, shore, fog, textures, hills and peaks, grid), features, roads, borders, rivers as a ribbon, the hex shader variants |
| `47de0b30` | Merge of `hex/main` (hex-core's steps 1-3) |
| `24780b12` | Pad steps by row (`padDigitStep(digit, row)`), a settler's founding border of seven hexes, the minimap (world's proportions, odd rows half a plot east, clicks), distance round the seam, the Great Wall not drawn on hex |
| `502b9d3e` | Merge of `hex/main` (hex-core's steps 4-6, rivers on hex sides) |
| `5f82e014` | The rivers' sides as the core stores them (notes-core.md, "Rivers: the edge encoding") |

## Checks, as run

- `tools/fix-check.sh ~/Civ4-Native/src/oc4-hex-render build/Release 513F4000` on `558f5e10`, `24780b12` and `5f82e014`: build ok, tests ok (40 of 40 on the last two), checksum `513F4000`, no debug code, shaders in step, nothing uncommitted.
- Without the mod, one square picture (`--look 20,15,12 --keys "~^t"`) from the base build (`src/oc4-hex/build/Release`) against mine: 1,636 to 6,122 of 1,440,000 pixels differ, nearly all by one level, about 20 by more than 8. Two runs of the same build differ by 665 to 29,476 pixels (the water moves), so this is inside the noise. The generated shader files only gained entries: the existing ones are byte for byte the same.
- With the mod: a new game and a game after `--turns 60` (checksum `B0C72800` with the core of `537ef10f`) both end with a picture and no crash.
- Picking through real pixels (`OC4_PLAY_LOG=1`, `--keys "<x,y>"`), compared with the hex the picture shows at that pixel: `b-path.png` (1000,300 -> 24,23; 700,420 and 760,420 -> 23,22; 640,330 -> 22,23: even and odd rows) and `c-seam.png` at the east-west seam (plots 0,14 / 1,14 / 0,15 on both sides of the hex sides drawn). All as drawn.
- A minimap click (`j-mini.png`, `<1420,800>`): the camera goes to the place clicked, the white box stands there.

Not checked: hover help and dragging with the mouse, the pad (no pad in an offscreen run), battles and walking in motion (only still pictures), the city screen, the globe view, WorldBuilder's brush, the Vulkan and Direct3D back ends (only Metal ran), a map that wraps north-south, the Windows PC.

## Pictures (`~/Civ4-Native/testgames/shots/hex-spike/`)

- `a-mid.png` middle distance with the grid (Ctrl+T), rivers of the core's generator
- `b-path.png` the path line (`OC4_PATH_AT=1000,300`), selection ring, grid
- `c-seam.png` the east-west seam with the grid
- `d-near.png` close: settler's founding border (first seven-plot version came later, see `i-fog.png`, `h-dress.png`), yields
- `e-far.png` far
- `f-t60.png`, `g-t60-city.png` after 60 turns (cities, rivers)
- `h-dress.png` culture borders of two owners, made by `dress.py` (owners, roads, a railroad and rivers set by script)
- `i-fog.png` fog of war on
- `j-mini.png` after a minimap click
- `k-rivers.png` rivers along hex sides

## Design choices

- **One place for geometry**: `render::PlotGrid` (from `MapView::grid()`); squares and hexagons behind the same calls. "Plot units" (x + 0.5, y + 0.5 = a plot's middle) still cross `MapWindow`'s API and come from the core unchanged; on hex they are piecewise (`PlotGrid::point` / `units`: the whole part names the plot, the rest is the share across it), so the host's own point conversions (`Interface::lookAt`, `soundPlace`, `TriggerEffect`) needed no change.
- **The ground** is blended between the three nearest hex centres (axial coordinates; the largest share is the own plot; half the difference of the two largest is the distance to the side). Used for height, shore, fog, city-screen darkening and the terrain textures, in C++ and in the shaders.
- **Shaders**: all hex shader text is inside `#ifdef OC4_HEX_MAP` and built as separate variants (`model-hex.hlsl`, `terrain-hex.hlsl`, `water-hex.hlsl` = the define + the same source). The shaders of the square map are unchanged byte for byte. For this `tools/shaders/gen_msl.py` and `gen_spirv.py` got the new entries (**not in my file list: the master should look at them**).
- **Textures reused on hex**: `cellTex` holds one texel a plot (plain tile of the terrain, hill/peak overlay), `borderTex` the owner, `plotTex`'s alpha the river sides (32 east, 16 south-east, 64 south-west).
- **Rivers**: a water-coloured ribbon with a darker bank and a shallow bed along the sides, drawn by the terrain shader; `hexRiverSides()` in `MapView.cpp` is the one place that reads the encoding. No river models, no flow direction, no deltas.
- **Roads**: one single-arm piece towards each neighbour with a route, turned to its angle.
- **Forests, jungle, ice**: one full piece a plot at its middle, trees outside the own hexagon cut.
- **Borders**: a stroke and a wash along hex sides between different owners (shader).
- **Marks**: fills as hex polygons, outlines along the sides whose neighbour is not in the set; hatched marks are a faint fill.
- **Facing**: N 0, NE 30, E 90, SE 150, S 180, SW 210, W 270, NW 330 degrees; actions and battles by world vectors.
- **Minimap**: the ground is the real hex ground; the plot layer is painted two pixels a plot with odd rows a pixel east.
- **Great Wall**: not drawn on hex (its lines are traced along squares' sides in `GreatWall.cpp`).

## What still looks off (worst first)

1. Rivers are flat blue ribbons with sharp corners: no river models, banks, flow or deltas; they stop at the shore with a square end.
2. Roads are straight single arms that meet in the plot's middle with no curve pieces; the railroad the same. No bridges were seen in a picture.
3. Culture borders are a plain thick line and wash, not the original's border art; corners are sharp.
4. Forests fill the hexagon evenly and are cut hard at its sides, so wooded plots show their hex shape strongly from far.
5. Hills are round mounds and peaks single cones a plot: no ranges joined between neighbouring hill or peak plots.
6. Terrain seams: softer than a line but the hex shape of deserts and coasts is plain to see from far (`e-far.png`).
7. The Great Wall is missing on hex.
8. Hatched marks have no stripes; the city radius and WorldBuilder brush were not looked at in a picture.
9. The fog test for models (`fogged()`) still looks at the 3 x 3 square of plots: a model may show a plot early.
10. The minimap's plot layer has rows of equal height though the first and last row are taller in the world (under a pixel on this size).
11. Pictures after `--turns` show no culture borders in either mode (the same on the square map), so borders were checked only with `dress.py`.

## Round 2: from spike to the game's look (2026-12-25)

Branch `hex/render` in `src/oc4-hex-render`, on top of `hex/main` 53c1914a. Nothing pushed.

### Commits

| commit | what |
| --- | --- |
| `6ebe4460` (+ merge `b4f06855`) | rivers as ribbons with the original river art |
| `e429055b` | terrain seams: warped plot shapes, ragged wide blends |
| `f42e148c` | woods that grow together and thin at their edges, ice that joins |
| `3a348ecf` | peaks as cones in ranges with the original's mountain picture, rolling hills; the Great Wall's hex corners (for hex-ui) |
| `7c4753b9`, `0b5cfe8a` | roads and railroads in curves, junction arms |
| `c1ea4af3` | culture borders with the original's profile, rounded, along river banks |
| `2ad6545f` | fog for models by six neighbours, fields inside the hexagon, shore buildings to one side |
| `472df277` | shores with the original's beach; a peak's shade kept to the peak |

After each: `tools/fix-check.sh` (build, tests 40/40 then 41/41, 100-turn square checksum `513F4000`, no debug code, shaders in step) and a square picture (`--look 20,15,12`) against the saved base build's: 162 to 9,654 pixels differ, 17 to 24 of them by more than 8, which is what two runs of one build differ by.

### How each thing is drawn (hex only; squares untouched)

- **Rivers** (`buildHexRivers`, `drawHexRivers`): the river sides are joined into chains from source to mouth (flow from the game core's edge flags, settled where unknown), the centreline runs through the side middles and rounds each corner, and a ribbon mesh along it carries the original atlas `Art/Terrain/Routes/Rivers/AllRivers.dds`: the source tile (River00), straight tiles (River01), the delta (River05a) at the mouth, by `CIV4RiverModelInfos.xml`'s TextureIndex. The ground has a bed and a valley there. No flow animation: `River.fx` has no scroll term and OpenCiv4's square rivers do not move either.
- **Seams** (`hexWarp`, the same numbers in C++ and in the shader): the plots' shapes are bent by three octaves of noise for heights, textures, trees; each terrain reaches over a side by its own noise.
- **Shores**: where land and water plots meet, the water terrain's tile for a straight shore (mask 3 of `CoastBLEND.dds`, coast is LayerOrder 50 over the land terrains, `CIV4ArtDefines_Terrain.xml`) is laid over the land by its own alpha, its midline half way between the plots.
- **Woods**: a full tree piece on a square lattice wherever a tree feature is near; each tree stays only where the bent plot shape under it has the feature, thinned towards open land. **Ice**: each hexagon as a 2 x 2 brick of half-size cells with the original corner pieces.
- **Hills, peaks**: a cone a peak with saddle ridges to neighbouring peaks, a knoll a hill; over each the original's picture of a lone one (the four tiles with it at one corner).
- **Routes** (`bentRoute`, `branchArm`): the original N-S piece bent into a curve between two side middles (180, 120, 60 degrees); at a junction the two arms furthest apart get the curve, every other arm the one-armed piece bent to where the curve's road is half way along. One neighbour: the one-armed piece; none: the piece without connections (`CIV4RouteModelInfos.xml`).
- **Borders** (`hexBorder`): the alpha profile across a straight border of `noriverborder.dds` (line at the border, glow to nothing half a plot inside), coloured as `cultureBorder` does. Corners rounded with radius 0.2 plot: a plot's corner between two sides to other owners is cut along an arc and painted as the owner beyond when both plots beyond are one owner's. On a river side each line is 0.1 plot inside (the bank).
- **Great Wall**: `greatWallPoints` takes hex-ui's corners on the half-plot / half-radius lattice, nine points a side.
- **Plot layouts**: a field reaching more than 0.06 plot over a hexagon side is left out, a standing piece there moved in.

### Pictures

`testgames/shots/hex-look/`: `1-rivers`, `2-seams`, `3-woods`, `4-hills`, `5-roads`, `6-borders`, `7-pieces`, `8-pass`, each with before and after of one view where there was a before, and square pictures of the same scene where one could be made (`square-*.png`). Test scripts (not in the repo) in `testgames/shots/hex-spike/`: `dress.py`, `range.py`, `riverborder.py`, `improve.py`, `lakeland.py`, `grow.py`.

### What still looks off

- Rivers: no flow animation; three-way joins are ribbons laid over each other; the art's own meander crosses a border's bank line in places.
- Roads: the straight piece's own meander shows as small kinks when bent; branch arms end blunt on the through road. Railroad junctions and city entries not seen in a picture.
- Shores: the beach is uneven along a shore (broad in places, none in others); a lake with a plot not next to land has ocean terrain in its middle (the game core's rule) and is dark there.
- Peaks in a range overlap by alpha, they are not the original's two- and three-peak tiles; hex hills are a little flatter than the squares'.
- Farms lose two to four fields at the hexagon's corners.
- A resource's plants on an unrevealed plot next to revealed land are drawn at full brightness on black ground (`8-pass/fog-start.png`, top left). Not compared with squares.
- Where three owners meet, the borders' cut corners are bare.

### Not checked

Vulkan and D3D back ends and the Windows PC (the Metal shader compiler is not on this Mac either: `shader-sync.sh` checks the generators only); north-south wrap; shore buildings and fog for models in a picture; resource bubbles; borders after `--turns` (they are drawn for some owners only in both modes; seen with scripted owners).

## Round 3 (2026-12-25)

Branch `hex/render`, worktree `src/oc4-hex-render`, on top of `hex/main` bceef6a6. Pictures in
`testgames/shots/hex-look/r3-*/`, each with a square picture of the same scene.

### Commits

| Commit | What | Source of the rule or number |
|---|---|---|
| 4a2f36e9 | The beach follows the water's edge (the shore tile laid across the shore by the ground's height) | seen in OpenCiv4's square pictures: an even beach along every shore |
| 5679753c | Through roads straight, a junction's arms under the through road, hills as high as the square game's, a plot's layout at 0.8 so farms keep their field count, no bare corner where three owners meet | square pictures of the same scenes (`r3-1d-roads/square.png`); 0.8 is the hexagon's inner width against the square's, rounded down |
| 0c737740 | No streaks on the globe beyond the east-west seam: a copy of the far ground or the clouds that lies wholly beyond the globe's side is not drawn | found by drawing one copy at a time; hex-ui's pictures from D3D (`hex-pn50/out/globe-hex/globe-north.png`) |
| 62f04789 | The ground shader reads one tile where a point's three plots are of one terrain | measured: 3840x2160 on HUGE, hex 163 against square 213 frames a second before, 217 after |
| 7c10d2a2 | The map build does not ask for the land's share under ice that has no land near it; an ice piece is copied only when it reaches land | measured: `buildFeatures` 71 ms on hex against 16 on squares (HUGE), 7,228 pieces of ice |

Checks after each: build, 41/41 tests, 100-turn square checksum `513F4000`, no debug code, shaders in step,
square picture against the base (2,070 to 7,861 of 1,440,000 pixels differ, 12 to 30 of them by more than 8:
the moving things).

### Findings

- The dark area in round 2's `t200-fractal` is fog of war: plots revealed but not visible. Right.
- Rivers stay still, as the square ones are (the master's decision): no flow animation.
- A resource's plants at the fog's edge are drawn bright on black on squares too: left alone.
- Borders after `--turns`: a test run's artefact, no fault of the snapshot. AI autoplay kills the human's
  units and cities, and the human's team learns no revealed owners during the turns (counted at turn 100:
  227 owned plots, 0 with the right revealed owner for team 0, 217 for the other teams). To get them: play
  the turns headless with `--save`, then load the save and run a script that lets the team meet everybody
  and see everything (`testgames/shots/hex-spike/seen.py`) as `--exec-first`. In `--play` such a save shows
  the opening screen (the human is new again): use `--view` for the picture.
- North-south wrap: the renderer repeats the map north-south in neither mode (`r3-2-unseen/tilted-top*.png`).
- Shore buildings (harbour, lighthouse), resource bubbles, the Great Wall without the grid, fog on models:
  right, same as squares (`r3-2-unseen/`).
- Motion (`r3-3-motion/`): a chariot on a bent railroad faces along each of six legs, a caravel crosses the
  east-west seam without a jump, fights across all six sides have both sides facing each other. Seen, not the
  renderer's: the unit's flag stands at the goal while the unit still walks; a chariot on a plain road stopped
  after two steps in the scripted run.
- The globe: the hex world is 0.866 as high, so with hex-ui's radius (0.7087 of the height) the map covers
  180 degrees and two maps go once round; the copy two maps away then lay over the near one. The square
  globe also overlaps copies near its rim (left alone).

### Speed (HUGE 128x80, Fractal, offscreen, Metal)

| | hex | square |
|---|---|---|
| frames a second at 1600x900, 4 / 9 / 14 plots away | 221 / 220 / 218 | 214 / 213 / 212 |
| frames a second at 3840x2160, before 62f04789 | 163 / 159 | 213 / 212 |
| the same, after | 217 / 221 | 213 / 212 |
| map build ("built"), before 7c10d2a2 | 297 ms | 224 to 230 ms |
| the same, after | 240, 245 ms | 228 to 261 ms |

Stages of the build before the cut (ms, hex / square): atlas 46/47, terrain 57/55, water 61/46, decor 15/16,
borders 15/15, features 71/16, tree cuts 16/15, units 10/10. Water's 15 ms is left as it is.
Not measured: Vulkan and D3D (the Mac runs Metal only).

### The last pass (`r3-5-pass/`, 12 pictures: Continents, Pangaea, Archipelago at turns 0, 100, 250)

What a Civilization IV player would still find odd, worst first:
1. Late-game roads are a net of straight lines between plot middles (`pangaea-t250-14.png`); the square
   game's wander (`square-pangaea-t250-14.png`). The straightening of 5679753c went too far for plain
   roads: a little of the piece's own meander would look more like the game.
2. Rivers where three meet, and at their mouths, spread into a wide pool with sand round it
   (`archipelago-t250-5.png`, bottom left). Not done this round.
3. A border and the coast's light band step along the hexagons' sides at sea (`continents-t250-14.png`);
   the square game rounds its corners. Belongs to hexagons, but the steps are sharp at far zoom.
4. A city's wall is still a square on a six-sided plot (`pangaea-t250-5.png`). Same wall as on squares
   (`square-archipelago-t250-5.png`, loose tower pieces outside it included), so not hex's fault, but it
   shows more here.
5. Peaks in a range still overlap with seams, and ice still has brick-shaped steps at its edge. Not done.
Not odd: beaches, forests, farms, mines, fishing boats, units, flags, city bars, the minimap.

### Not done from the round's list

Three-way river joins as one mesh and river mouths; the river's meander against the border's bank lines;
peaks in a range from the original's many-peak tiles; ice at the square game's detail size with an edge
that is no brick.

## Round 4 (2026-12-25)

Branch `hex/render`, head 6cbc50f9, on top of `hex/main` 242b6dac. Pictures in
`testgames/shots/hex-look/r4-*/`.

### Commits

| Commit | What | Source of the rule or number |
|---|---|---|
| 1497a0a5 | A road keeps 0.7 of its piece's own meander (none at the piece's ends); railroads stay straight (their piece has none) | the same late game on squares (`r4-1-roads/square.png`) |
| 242b6dac | Rivers, their beds and the culture borders all follow the ground's bent plot shapes (hexWarp without its finest part); joins are one shape; inland ends run dry; bank lines 0.12 plot from the side; bridges move to the river | the pieces' texture (AllRivers.dds through each River01*.nif's own mapping): the water wanders up to 45 of 180 model units from the middle line (River01a), is 17 units wide; River01a, e, g have a loop or pool wider than 30 units and are not used |
| 6cbc50f9 | Border corners cut along an arc of 0.33 plot (was 0.2); three owners' borders meet at the corner point; a cut corner beside nobody's plot stays bare | the square game's borders: rounded at sea, lines meeting at a corner (`r4-6-corner/square.png`) |

Checks after each: build, 41/41 tests, `513F4000`, no debug code, shaders in step. The square picture against
the base: 3,028 / 30,252 / 8,382 pixels differ, 16 / 30 / 18 by more than 8. The 30,252 was one run's timing:
two more runs of the same build differ from the commit before by 515 pixels.

### What the rivers were doing wrong

The ground bends the plots' shapes (`hexWarp`: coasts and terrain seams wander up to a third of a plot), but
the ribbons, the carved beds and the borders ran along the unbent sides. So a river missed the shore at its
mouth, lay beside the seam between its two plots' terrains, and the border beside it crossed its water. Now a
ribbon's middle line is laid with the warp undone, the bed is carved at the warped point, and `PSBorder`
draws `hexBorder(hexWarpSmooth(p))`. Every culture border therefore wanders with the ground, also at sea
(the master agreed; the Great Wall, hex-ui's, still stands on the true sides).

A river's source on hexagons is the square game's source piece (River00a to d) at the same size: a plot long
and a plot wide, 180 model units a plot, which of the four by place. A short side river is mostly that piece.

### Looked at and left

- Peaks in a range (`r4-4-peaks/`): no seams between neighbours are to be seen; the ground itself rises into
  a ridge between the tops. Nothing changed.
- Ice (`r4-4-ice/`): reads as the square game's at the same view. Its pieces are half size on two by two
  cells a hexagon, so its edge steps are half a plot long and its cliffs half as high. Whole pieces need four
  cells round every corner, which a row of hexagons shifted by half does not have. Left.
- City walls: straight pieces of 4, 2 and 1 lots (`%1` in the wall's file name) with a post between and at
  the corners, laid by `buildWalls` round the rectangle of the lots in use; the lots are the layout system's
  square grid of 16 by 16. A six-sided wall would have to stand round that square block: for a full city its
  inner radius would be 0.57 plot, more than the hexagon's 0.5, with four empty wedges inside; or it would cut
  through the outer houses. Turning the square (corners north and south) lets a smaller one fit (0.71 against
  0.73 plot a side), no gain. Left as the square game's wall.

### Still odd, worst first (the twelve pictures again: `r4-7-pass/` beside `r3-5-pass/`)

1. A river's mouth at the sea is still a wide patch: the delta piece over an estuary the bed's valley cuts
   into the coast (`archipelago-t250-5.png`, bottom left), with banding in the stretched texture.
2. A city's wall and block are a square on a six-sided plot.
3. A settler's red hatched area (hex-ui's overlay) has straight sides and sharp corners while the borders
   and coasts beside it wander (`pangaea-t0-5.png`).
4. Borders no longer lie on the true sides (up to a third of a plot off): the grid, a selected plot's
   outline and the Great Wall do.
5. Ice cliffs half the square game's size.

## Round 5 (2026-12-25)

Branch `hex/render`, on top of `hex/main` 6cbc50f9. Pictures in `testgames/shots/hex-look/r5-*/`.

| Commit | What | Source of the rule or number |
|---|---|---|
| 0ab1bc9e | A river runs into the sea at its own width and fades over its last fifth of a plot: no delta piece. The valley through hills and peaks no wider than the bed (0.2 plot a side, was 0.36). The bank's line leaves the side evenly round a corner where the river ends (it stepped: a straight cut through the border's glow) | the master's decision on the mouth; pictures `r5-1-mouth/` |
| 048841d3a | A city's whole layout (lots, paving, buildings, houses, wall pieces and posts) at 0.87 of its size on hexagons | a hexagon's area against the square plot's (0.866); judged by eye beside the square game's size 3, 12 and 20 walled coastal cities (`r5-2-city/`) |
| 395caa5f0 | The Great Wall's points moved to the bent ground (`hexBent`) | seen: wall and border parted by up to a quarter plot (`r5-3-flood-wall/wall-hex-before.png`) |

- `Impl::hexBent(px, py)` in `MapView.cpp` (plot units in and out) gives where a point of the true grid lies
  on the bent ground: for anything laid along the sides as the borders are drawn.
- Flood plains along a bent river (`r5-3-flood-wall/flood-hex.png`, `flood-square.png`): right, nothing changed.
- The delta piece (River05a) is no longer used on hexagons.
- Scene scripts: `hex-spike/rivers4.py` (`OC4_OWN`, `OC4_ROADS`, `OC4_FLOOD`), `corner3.py`, `city3.py`
  (`OC4_CITY_SIZE`, `OC4_WALL`).

## Round 6 (2026-12-25)

On top of `hex/main` 72656d32d. Pictures in `testgames/shots/hex-look/r6-1-hill/` and `r6-pass/`.

| Commit | What | Source of the rule or number |
|---|---|---|
| 4c6504056 | A river beside a hill or peak lies in a flat valley: the hill wholly cut to 0.24 plot from the side, rising over the next 0.2 (was 0.05 and 0.15, 15 % of the hill left). The banks' sand is not laid on ground 0.02 to 0.07 plot over the river's own level | the ribbon is 0.3 plot to each side (`buildHexRivers`); the square game's picture of the like scene shows the hill cut back to the bank (`r6-1-hill/square.png`) |

- Scene script `hex-spike/hill3.py` (`OC4_DRESS_AT`, even y; `OC4_ROADS=0`, `OC4_MINE=0`): a hill with a mine and a river on
  three sides (squares: two), another hill across the river, roads to every plot round it.
- Left: a short river is mostly its source piece's fan; a notch where the valley cuts the ridge between two hills.

## Round 7 (2026-12-25)

On top of `hex/main` 4c6504056. Pictures in `testgames/shots/hex-look/r7-*/`.

| Commit | What | Source of the rule or number |
|---|---|---|
| 776408729 | The river's source piece at `hex::kRadius` (0.58) of its size, along and across, widening to the river's width at the straight pieces; a river of one or two sides has none and narrows to a point over 0.4 plot; the same at an inland end | a hexagon's side against a square's (0.58 to 1), so the piece takes the share of a river it takes on squares |
| 5ba017d7c | The valley and bed measured from the river as drawn (each side's nearest point taken through `hexBent`), in the ground's own lengths; a bridge's height from the ground a fifth of a plot to each side on hexagons | measured: along the line between two hills' tops one bank rose over 0.08 plot, the other over 0.18 (the warp stretches lengths by 1.5 there); the bridge took the hills' tops as its banks |

- Not hex's: the "blurred slab" city wall is the Celtic Dun (`BUILDING_CELTIC_DUN`), the same on squares
  (`r7-2-walls/hex-dun-era3-size17.png`, `square-dun-era3-size17.png`); ordinary walls of the same era look the same in both.
- Not a lake: the ringed shape in `r6-pass/pangaea-t100-9.png` is `BONUS_RICE` at 21,13 (read from the save with a script).
  A one-plot lake: `r7-4-lake/hex.png`, `square.png`.
- Flood plains like for like: `r7-5-flood/hex.png`, `square.png` (desert rows, flood plains on two of them).
- Scene scripts: `hex-spike/city3.py` (`OC4_ERA`, `OC4_CITY_OWNER`, `OC4_WALLS`), `hill3.py` (`OC4_ROADS=pair`), `lake1.py`.
- Map build, HUGE Continents: 298, 332, 412 ms on hex in three runs, 271 on squares (round 3: 240 against 228 to 261).

## Round 8: borders, grid and wall on one line (158a3d110)

- Decision (master, after hex-ui's D3D pictures `hex-pn50/out/sides/middle-grid.png`, `play3-hex/named2.png`): a border is the true hexagon outline with rounded corners, bent only so far that the plots can be counted. Round 4's full bend is withdrawn.
- One function, `hexSides` (shader, and `Impl::hexSides` with the same numbers): a ground point to its place in the true grid = `lerp(p, hexWarpSmooth(p), share)`, share 0.25 (`kSidesBend`, by eye with the grid on), 1 within 0.08 plot of a side with a river and eased to 0.25 at 0.5 plot (`hexRiverNear`: the own plot's six sides and the six that run on from its corners). So a border along a river lies on the river as it is laid (`hexBent`), elsewhere a quarter of the ground's bend.
- Users: `PSBorder` (`hexBorder(hexSides(p))`), the Ctrl+T grid in `hexTerrain` (was the unbent `hexNear(p)`), the Great Wall (`hexSidesBent`, the inverse by four fixed-point passes). Terrain seams and coasts keep the full `hexWarp`.
- For the window's marks (hex-ui): `std::pair<float, float> MapView::sidePoint(float x, float y) const` - world x, y of a point on a true side or corner to where the border and grid draw it; squares: the point itself.
- Map build, HUGE Continents, built ms after a warm-up run: hex 316, 293, 289; square 235, 228 (third run's line lost; the run before the change: 238, 266, 230). By phase (temporary timers, removed): terrain 67 hex / 56 square, water 59-63 / 40, decor 43 / 17 (was 60), features 44 / 49, cities and units 11 / 10. The valley measuring costs nothing measurable in terrain and water (switched off: 65-71) and was about 15 ms in the rivers' ribbons, which asked for ground heights at five points a row; now only beside hills and peaks (ribbons 30 -> 25 ms; 10 with it off). The rest of the gap is the hex ground, water and river ribbons themselves, from earlier rounds.
- Pictures: `testgames/shots/hex-look/r8-borders/` (`*-before`, `*-after`, `newcity-grid-square.png`).
