# Hex map: the game core and the path search (worker `hex-core`)

*Kept by the `hex-core` session. Worktree `~/Civ4-Native/src/oc4-hex-core` (branch `hex/core`), submodule `gamecore` (branch `hex/core-gc`). Nothing pushed, no PR, nothing on play.*

## Commits

| Step | Worktree `hex/core` | Submodule `hex/core-gc` | What |
|---|---|---|---|
| 1-3 | `785157776` | `45bc7ca` | The switch, the primitives, the path search, the keys, `hex_path_test` |
| 4 | `bdec80f7` | `d2a0503` | Areas, culture, city plot counts, side rules, wrap |
| 5-6 | `537ef10f` | `08ede5e` | Line of sight; rivers on hex sides and their generation |
| R2 A | `7f2cd290` | `8595d34` | A test build that logs failed asserts (`-DOC4_GAMECORE_ASSERTS=ON`) |
| R2 F | `b9b4d470` | `507b190` | `plotXY`: a range loop covers the whole hex disk (it left holes before) |
| R2 E | `1fa0f19d` | `15b0544` | Mends the rivers a map script lays side by side |

## What the other sessions need to know

- **The flag:** `gamecore/CvGameCoreDLL/CvHexMap.h`, `isHexMap()` / `setHexMap()`. The header stands alone (no game types). The core sets its copy in `CvGlobals::cacheGlobals`; the host sets its own in `main.cpp` right after the `SetGlobalDefines` stage (`setHexMap(GC.getDefineINT("HEX_MAP") != 0)`), and `render::setHexKeys()` (KeyMap.h) with it. A missing define reads 0.
- **`FAStar::hex`** is read from the flag at `Initialize` (every map setup).
- **`GC.getNUM_CITY_PLOTS()` gives 19 on hex** (Python's and the host's loops over a city's plots); `getCityIndexPlot(19)` and `(20)` are no plots.
- **The table getters** (`getPlotDirectionX/Y`, `getCityPlotX/Y`, `getXYCityPlot`, `getXYDirection`) still hold the square tables: they cannot know the row. Use `plotDirection`, `plotCity`, `plotCityXY(city, plot)`, `directionXY(from, to)`.
- **`padDigitStep(digit)` (PadMap.h) cannot know the row.** There is a new `padDigitStep(digit, row)`; `MapWindow.cpp` 1265 and 1293 (the renderer's file) should pass the row of the plot they step from. `padEightWay` gives six ways on hex by itself.
- **`HexGrid.h`'s `distance(dx, dy, y)`** takes a difference that is already wrapped. With east-west wrap the short way round is not always the one with the smaller |dx| (odd rows stand half a plot east): the core's `hexPlotDistance` (CvGameCoreUtils.h) tries both when `2|dx| + 1 >= width`.
- **Plot points** (`CvPlot::getPoint`, `plotXToPointX`) are still the square grid's; the host converts (plan 2.2).

## Rivers: the edge encoding (for the renderer too)

A river runs along the sides of the hexes, from corner to corner; three sides meet at a corner. **A plot owns three of its sides: east (E), south-east (SE), south-west (SW).** Its other three sides are its neighbours': W is the west plot's E side, NE is the north-east plot's SW side, NW is the north-west plot's SE side.

The save's two flags and two flow fields carry them, with valid `CardinalDirectionTypes` values only (plan D7, confirmed: in the game core only a debug text reads the flow fields; `CvWBDesc.py` writes and reads them as numbers, so WorldBuilder saves keep them):

| Read through | Meaning on hex |
|---|---|
| `isWOfRiver()` | river on the plot's **E side** |
| `getRiverNSDirection()` | flow along the E side: `CARDINALDIRECTION_NORTH` or `_SOUTH` (`NO_CARDINALDIRECTION` = not known) |
| `isNOfRiver()` | river on the plot's **southern sides**; which of them: |
| `getRiverWEDirection()` = `CARDINALDIRECTION_EAST` (1) | **both** SW and SE, flowing eastwards (down the SW side to the bottom corner, up the SE side) |
| ... = `CARDINALDIRECTION_WEST` (3) | **both**, flowing westwards |
| ... = `NO_CARDINALDIRECTION` (-1) | **both**, flow not known (what a script's `setNOfRiver(True, -1)` gives) |
| ... = `CARDINALDIRECTION_SOUTH` (2) | **SE side only** |
| ... = `CARDINALDIRECTION_NORTH` (0) | **SW side only** |

- **The flow along a single slanted side is not stored.** Rebuild it from the course: every river the generator lays ends at a corner that touches water (or another river), so a flood fill over the river's sides from those corners gives each side its downstream end. With both southern sides set and two rivers meeting at the bottom corner, the stored east/west is the later river's and may be wrong for the other side: the flood fill is right there too.
- **Corners.** Of a hex's six corners two are its own: the bottom one (shared with the SE and SW neighbours) and the lower right one (shared with the E and SE neighbours). In `HexGrid.h`'s `corners()` these are index 3 and index 2. The plot's E side runs from its lower right corner (2) up to its upper right corner (1); its SE side from the bottom corner (3) to the lower right corner (2); its SW side from the bottom corner (3) to the lower left corner (4).
- **In the core:** `CvPlot::isHexRiverEdge(side)` answers for any of the six sides from the flags (not exported: the host reads the flags as above); `setHexRiverEdge(own side, on, forward)`; `isRiverCrossing(direction)` is true for a side with a river whose two plots are both land (as on the square map, a river along the coast is no crossing); never true for north or south. `isRiver()` = a river along at least one of the six sides (a river that only touches a corner does not count; on the square map a corner does). `isRiverConnection(d)` = a river along one of the two sides next to side d.
- **A square map's river data read as hex** (a script that sets flags by hand, an old WorldBuilder save): `isNOfRiver` with east/west flow becomes a V under the plot, so a river along a row stays one zigzag line; `isWOfRiver` stretches up a column are single sides half a plot apart (not joined). Scripts that lay their own rivers (Tectonics, Mirror, Great Plains, Oasis) need their own look later.
- **Generation** (`CvMapGenerator::doHexRiver`): from a source corner the cheapest way to the nearest corner touching water, the map's edge or a river (corner cost 10 + 12 for each hill, 24 for each peak round it + 0..9 by place), laid only when found. Sources as on the square map (`addRivers`' four passes) but the "no fresh water within" range is 2 less. Checked by script on Fractal and Continents (seed 7): every river reaches water, no side lies along water, crossings = 2 x sides. River plots / fresh water plots: Fractal 236 / 282 (square 229 / 315), Continents 316 / 344 (square 333 / 376).
- `CyMapGenerator.doRiver(plot, ...)` on hex starts a river at the plot's lower right corner and ignores the directions. `getRiverAltitude` and `getRiverStartCardinalDirection` (map script hooks) are not asked on hex.

## Line of sight

Rings by hex distance (the outer ring is the plots exactly range + 1 away). `canSeeHexPlot` works in axial steps: a plot is seen if a neighbour one step nearer the viewer is seen (one such neighbour on a straight row, else two; of two the one nearer the straight line, both when equal) and the heights allow it: the square map's rules unchanged (from >= through; the first too-tall plot is seen; the outer ring needs to look over the plot before it). The facing cone (units with line of sight; none in the stock XML) is 60 degrees, 120 for the neighbours so the three ahead are in it.

## Rules decided

- **City plots:** index 0 the city, 1-6 the first ring clockwise from the north-east (NE, E, SE, SW, W, NW), 7-18 the second ring clockwise from two steps north-east, 19 and 20 never plots. Priority: city 0, first ring 1, second ring's plots between two of the first 2, its six points 3 (they are further from the centre).
- **Loops over a city's plots** run to `numCityPlots()` (19 on hex, 21 on square). Arrays, their initialisation and the save keep `NUM_CITY_PLOTS` (21); slots 19 and 20 stay false / empty.
- **Distance:** `plotDistance` = `stepDistance` = hex steps. `plotDistanceXY(row, dx, dy)` / `stepDistanceXY` replace `plotDistance(0, 0, dx, dy)` where a loop has only the difference.
- **`plotXY(x, y, dx, dy)`, round 2 (replaces "no plot when further than max(|dx|, |dy|)", which left holes: 17 of 19 plots at radius 2, 59 of 91 at radius 5).** The game's range loops run (dx, dy) over the square -r..r. The square ring k has 8k cells, the hex ring k has 6k plots: each cell of the square ring stands for one plot of the hex ring or for none (`hexmap::xyStep` in CvHexMap.h). The ring's top and bottom rows (|dy| = k) are the plots that many columns and rows away when those are k steps away, else none; its left and right columns (|dx| = k > |dy|) are the west and east ends of the hex ring in that row. So a loop over -r..r visits the hex disk of radius r, each plot once, and the plot for (dx, dy) is max(|dx|, |dy|) steps away (`plotDistanceXY`, `stepDistanceXY`, `CvCity::cultureDistance`). For the neighbours and along the row (dy = 0) the cell is the plot that many columns and rows away; elsewhere the column can differ by up to |dy| / 2, so **code that uses dx, dy as a real position after `plotXY` must take the plot's own coordinates** (the sight loop in `CvPlot::changeAdjacentSight` does it with `xyStep`). Python's `plotXY` is the same function.
- **Delta-only forms** (`directionXY(dx, dy)`, `estimateDirection(dx, dy)`, `plotCityXY(dx, dy)`, exposed to Python) take the first plot to be in an even row on hex. All C++ callers use the plot forms.
- **"Cardinal" rules:** `isCardinalDirection` is true for all six sides on hex. `plotCardinalDirection` gives a plot only east and west. Rules about "plots that share a side" loop `numSideDirections()` / `sideDirection(i)` / `plotSide()`.
- **Facing:** never north or south (a new unit faces south-east; turning goes round the six sides; `directionAngle` is 30, 90, 150, 210, 270, 330 degrees).
- **Path:** no straight-line penalty in `pathCost`, no ship corner rule in `pathValid` on hex. Neighbour order in the search on hex: W, E, NW, SW, SE, NE.
- **Keys:** numpad 4/6 W/E, 7/9 NW/NE, 1/3 SW/SE, 8 and 2 nothing. Option+Left/Right W/E; Option+Up NE, Option+Down SE, with Shift NW and SW. Gamepad stick: six sectors of 60 degrees.

## Checks (as run, 2026-12-25, build `build/Release` of the worktree)

- `tools/fix-check.sh` on the worktree after every step: build ok, 40 tests ok (with the new `hex_path`), square checksum `513F4000`, no debug code, shaders in step.
- Hex game, `--mod mods-src/HexMap --turns 100 --map Fractal --size STANDARD --seed 7`: checksum `F6963688` twice; the same after `--save-at 50` and `--load` + 50 turns. (Earlier steps had other checksums: `253CB400` after step 3 with no rivers, `5FB2DD80` after step 4.)
- Continents `34BD3280`, Pangaea `5CDD03A0` (100 turns, STANDARD, seed 7, once each).
- The AI on hex against square, turn 100, same script and seed (cities / population / units): Fractal 27 / 88 / 94 against 26 / 81 / 92; Continents 24 / 81 / 105 against 27 / 96 / 104; Pangaea 25 / 93 / 99 against 24 / 87 / 107. All 7 AI players alive and founding cities.
- Longer and other maps, hex, once each, no crash: Fractal STANDARD seed 7 to turn 250 (`4372B640`; 57 cities, 549 population, 436 units against the square game's 52 / 544 / 401), Archipelago SMALL seed 3 to turn 150 (`96076698`), Terra LARGE seed 11 to turn 150 (`05C91180`).
- Rivers by script (`--exec`): every river reaches water, no side along water, crossings match the flags, also in a loaded save.
- **Not checked:** asserts. This build has `FAssert` compiled out (no `FASSERT_ENABLE`; the non-Windows form of the macro would not compile), so "no assert" cannot be shown, only "no crash". Multiplayer. A real window. Map scripts other than those named. North-south wrapping maps.

## Left

- **Host/renderer side of what changed here** (not my files): `MapWindow.cpp`'s two `padDigitStep` calls (row); the snapshot must carry `getRiverWEDirection` to tell the SE side from the SW side; plot points; the founding border (main.cpp ~2923, 3x3) and the widget's city radius.
- **Python:** the game's screens and events that loop 3x3 or use the delta-only forms (`directionXY(dx, dy)`, `plotCityXY(dx, dy)`, `CyCity.cultureDistance` is right); WorldBuilder's river tool; map scripts that lay rivers by hand or answer `getRiverAltitude` / `getRiverStartCardinalDirection`.
- **Tuning:** none made in round 2; the measurements (below) gave no reason. Feature growth is scaled 4/6 already (round 1).
- **Flow of single slanted river sides** is not stored (see above); a helper in the host could rebuild it once a map.

## Round 2 (2026-12-25)

### A. Asserts
- `FAssert` was compiled out everywhere, and its non-Windows form could not work (`#define FAssert(expr) FAssert(expr)`). New: the CMake option `OC4_GAMECORE_ASSERTS` (gamecore/CMakeLists.txt) defines `OC4_FASSERT_LOG` for the game core only; `FAssert.h` then writes each failed assert to stderr as `FASSERT file:line: expression - message`, once for each place, and the game goes on. The default build is unchanged.
- Build folder: `build/Assert` in the worktree (the usual cmake line plus `-DOC4_GAMECORE_ASSERTS=ON`), built with `lane.sh build hex-core ninja -j6 -C build/Assert oc4core`. Its checksums differ from the Release build's (some assert expressions do work, e.g. path searches), so it is for assert hunting only.
- Shown to work: a Python `plot.getYield(YieldTypes(7))` logs `CvPlot.cpp:6021: eIndex < NUM_YIELD_TYPES`.
- Runs (STANDARD, seed 7, 150 turns), square then hex, Fractal / Continents / Pangaea / Archipelago: **0 asserts on square, 0 on hex**, before and after the `plotXY` and river mending changes. Hex, SMALL, 30 turns, Oasis, Great Plains, Mirror, Highlands, Terra, Tilted Axis, Fantasy Realm: 0. Tectonics: 1 (`CvPlayer.cpp:1156 python findStartingPlot() returned an invalid plot index`), the same one on square (the script's own).

### B. The AI read-through
Read one by one (2026-12-25, after the new `plotXY` rule): every `plotXY` loop, direction loop, distance and adjacency use in CvUnitAI (33 + 13 + 12 + 16), CvPlayerAI (15 + 3 + 28 + 9), CvCityAI (1 + 2 + 2), CvTeamAI (1 + 3), CvSelectionGroup (1 + 2) and CvUnit (5 + 9 + 11), and every use of a loop's dx, dy outside `plotXY` in the whole core.
- **Right as is, through the primitives** (a range loop is now the exact hex disk; a direction loop tests NULL; distances are hex steps): CvUnitAI `AI_groupMergeRange`, `AI_paradrop` (both loops), `AI_defend`, `AI_safety`, `AI_hide`, `AI_goody`, `AI_exploreRange`, `AI_explore`, `AI_patrol`, `AI_cityAttack`, `AI_anyAttack`, `AI_stackAttackCity` (with `bFollow` the range is 1: now exactly the six neighbours, so `canMoveInto` alone is enough), `AI_rangeAttack`, `AI_leaveAttack`, `AI_pirateBlockade` (both), `AI_seaBombardRange`, `AI_pillageRange`, `AI_foundRange`, `AI_carrierSeaTransport`, `AI_assaultSeaTransport`, `AI_improveLocalPlot`, `AI_betterPlotBuild`, `AI_airStrike`, `AI_airBombPlots`, `AI_airBombDefenses`, `AI_nukeRange` (both), `AI_nukeValue`, `AI_reconSpy`, `AI_bonusOffenseSpy`, `AI_airAttackDamagedSkip`, `AI_moveIntoCity`, `AI_poach`, `AI_choke`, `AI_followBombard`, `AI_pillageValue`, `AI_targetCity`, `AI_targetBarbCity`, `AI_workerSeaMove`. CvPlayerAI `AI_foundValue` (both loops; its counts against the number of city plots use `numCityPlots()`), `AI_countPlotDanger`, `AI_getUnitDanger`, `AI_getWaterDanger`, `AI_isPlotThreatened` (`DANGER_RANGE` 4 is a number of steps and stays), `AI_adjacentPotentialAttackers` (counts units, not plots: the same stacks stand on six plots as on eight), `AI_countDeadlockedBonuses`, `AI_getOurPlotStrength`, `AI_getEnemyPlotStrength`, the advanced start loops, `AI_recalculateFoundValues`, `AI_getPlotAirbaseValue`, `AI_getPlotCanalValue`. CvCityAI `AI_bestPlotBuild`, `AI_updateRouteToCity`, `AI_cachePlayerCloseness`. CvTeamAI all. CvSelectionGroup `sentryAlert`, `groupAttack`, `groupAmphibMove` (adjacent = one step). CvUnit `willRevealByMove`, `jumpToNearestValidPlot`, `healRate`, `isNukeVictim`, the range tests, `bombardTarget`, `updatePlunder`, the spy odds, `bestInterceptor`, `bestSeaPillageInterceptor`, `setXY`, `collectBlockadeGold`.
- **Right as is, with a count that is now over fewer plots** (not tuned: no measured reason): `CvUnitAI::AI_getPlotDefendersNeeded` (foreign or coastal plots within 2 steps, "fewer than 4" out of 19 instead of 25), `CvCityAI::AI_neededAirDefenders` (foreign plots within 5 steps, 91 instead of 121, and the result is capped at 2 or 4), `AI_explore*` (unseen neighbours, six instead of eight, against the same other terms), `CvUnitAI::AI_exploreRange`'s direction liking (uses the loop's dx, dy for "east or west, north or south and far": the sign is right for the cell's plot).
- **Fixed in round 1 or 2:** the delta distances (`plotDistanceXY`, `stepDistanceXY`: CvPlayerAI three places, CvUnitAI `AI_reconSpy`, `CvCity::cultureDistance`); the sight loop (takes the plot's own columns and rows from the cell); `getNearestLandPlotInternal`'s ring.
- **Tuned:** nothing.

### C. Behaviour, hex against square
Script `behave.py` (scratch, hooks `CvEventInterface.onEvent` through `--exec-first`; plays nothing), STANDARD, 300 turns, Fractal / Continents / Archipelago, seeds 7 and 21, the same script and seed on square and hex (12 games, build of `1fa0f19d`). The six games in the order Fractal 7, Continents 7, Archipelago 7, Fractal 21, Continents 21, Archipelago 21:

| At turn 300 | Square | Hex |
|---|---|---|
| Cities | 64, 63, 79, 61, 71, 58 | 60, 63, 82, 63, 72, 78 |
| Population | 748, 745, 641, 740, 824, 545 | 746, 664, 653, 676, 835, 600 |
| Units | 510, 527, 591, 562, 575, 479 | 589, 600, 617, 651, 666, 510 |
| Nearest city on the same land, average steps | 3.80, 3.95, 4.17, 3.91, 4.02, 4.69 | 3.93, 3.92, 4.26, 3.68, 3.91, 4.18 |
| City plots that two or more cities share | 15%, 13%, 9%, 15%, 15%, 6% | 10%, 10%, 7%, 14%, 14%, 6% |
| Plots for each city (of 21 / 19) | 18.0, 18.4, 19.1, 18.0, 18.1, 19.6 | 17.1, 17.1, 17.6, 16.5, 16.5, 17.7 |
| Settlers: turns from built to gone, average | 19.8, 11.3, 18.8, 10.5, 10.5, 17.6 | 12.2, 14.6, 22.5, 13.1, 11.5, 20.3 |
| Wars declared / cities conquered | 2/11, 8/16, 6/3, 8/14, 3/9, 1/2 | 6/15, 3/10, 2/2, 14/18, 1/6, 0/0 |
| Turns of units with cargo, summed over the game | 452, 149, 2447, 183, 154, 2466 | 345, 392, 2235, 206, 154, 1745 |
| Barbarian units killed / units killed by barbarians | 94/22, 96/16, 31/3, 96/28, 108/27, 29/2 | 64/9, 74/20, 17/0, 71/25, 95/23, 16/1 |
| Units 10 turns on one plot outside a city, awake, no mission (all workers but a few ships) | 33, 40, 41, 41, 43, 37 | 46, 57, 27, 29, 44, 38 |
| A mission 20 turns on one plot (not build, sleep, fortify) | 0, 0, 0, 0, 1, 0 | 0, 1, 0, 0, 1, 0 |
| Score, lowest to highest player (turn 299) | 1246-3766, 1196-2869, 1475-1986, 1269-3079, 1258-2676, 1339-2092 | 1023-2733, 1235-2421, 1425-1962, 1060-3171, 1308-2902, 1584-2201 |
| Seconds for 300 turns | 13, 14, 11, 17, 13, 9 | 13, 12, 9, 17, 13, 8 |

Map seen by a player, average over the players, percent of all plots: turn 25 square 3-5, hex 2-3; turn 50 square 4-8 (average 6.5), hex 3-6 (4.7); turn 100 square 9-17 (11.8), hex 6-14 (10.0); turn 200 square 19-33 (22), hex 11-39 (19.5). Improvements / routes are the same within a few percent at every mark (turn 100: square 58-74 / 101-138, hex 55-68 / 85-143).

What it says:
- **Nothing is stuck on hex that is not stuck on square.** Workers standing still without a mission and the one worker mission that never ends are the square game's too.
- **Settlers, city spacing, workers, wars, conquests, ships with cargo, score spread, time a turn:** the same within the spread between seeds. The hex AI keeps 6 to 16 percent more units in five of the six games (not looked into; barbarians kill fewer of them). A city has 16.5-17.7 of its 19 plots to itself (square 18-19.6 of 21): the same share.
- **Exploring is slower:** about three quarters of the square game's seen map at turn 50, five sixths at turn 100, level by turn 200. A step shows 3 new plots on hex and 3 or 5 on squares, and a look round shows 7 instead of 9. Geometry, not a fault in the explorer's AI; not tuned (it would need a rule change such as wider sight).
- **Barbarians kill and are killed about a quarter less** (six neighbours to meet on instead of eight). Their numbers and cities are the same. Not tuned.
- So **no tuning was made**: `MIN_CITY_RANGE`, the search and danger ranges, the defender counts and `AI_adjacentPotentialAttackers` stay as they are.
- Not looked at: single fights, what a human sees of a stack's moves, the late game after turn 300, air units and nukes (the AI had few by turn 300), multiplayer.

### D. A plot that touches a river only at a corner
**It stays no river plot** (the round 1 rule). The square game's rule is the same (a river plot has a river along one of its sides), and along a river every plot at a bend has a river side anyway: only the one plot ahead of a river's source touches it at a corner alone. Numbers (STANDARD, seed 7): river plots Fractal 236 against the square map's 229, Continents 316 against 333; fresh water land plots 282 against 315 and 344 against 376. Fresh water is a tenth lower because a lake has six shore plots round each of its plots instead of eight; river plots are level.

### E. Map scripts on hex
All 34 stock scripts (the game's three PublicMaps folders, newest copy of each), SMALL, seed 7, 30 turns with the Hex Map mod: **every one runs, gives land, a start for every player and cities**. The scripts' Python is untouched.

| Result | Scripts |
|---|---|
| Fine (every river reaches water or another river, no river side along water) | Arboria, Archipelago, Balanced, Big_and_Small, Boreal, Continents, Custom_Continents, Donut, Earth2, Fractal, Global_Highlands, Great_Plains (after the mending), Hemispheres, Highlands, Hub, Ice_Age, Inland_Sea, Islands, Lakes, Maze, Medium_and_Small, Pangaea, Rainforest, RandomScriptMap, Ring, Shuffle, Team_Battleground, Terra, Tilted_Axis, Wheel |
| Rivers laid by the script itself with `setWOfRiver` / `setNOfRiver`: loose pieces on hex, mended in C++ (`mendHexRivers`, CvMapGenerator.cpp: a river that reaches no water gets the one missing side to the next river) | Oasis 70 of 74 pieces dry before, 1 of 4 after; Tectonics 17 of 39 before, 0 after; Great_Plains 14 of 31 before, 0; Mirror 7 of 21 before, 2 of 16 after |
| Still not clean, needs the script's own fix | Oasis (1 river ends in the open), Mirror (2: its mirrored half copies the flags plot by plot), Tectonics and Fantasy_Realm (4 and 5 river sides run along water) |

- North-south wrap: Tilted_Axis (52 x 52) and Fantasy_Realm (40 x 24) wrap north-south with an even height and run. A map with an odd height gets its north-south wrap switched off on hex (`CvMap::reset`, round 1); no stock size is odd, so that line has not been run.
- Asserts on hex for Oasis, Great_Plains, Mirror, Highlands, Terra, Tilted_Axis, Fantasy_Realm: none; Tectonics: the one it has on square too.

### F. Python
`pyhex.py` (scratch, `--exec`), hex Fractal STANDARD: `plotDirection` for all 8 directions at 9 places (rows of both kinds, the seam, the poles: north and south give no plot), the events' 3x3 `plotXY` loop (CvRandomEventInterface.py 746-786) hits exactly the six neighbours, `plotDistance` / `stepDistance` 1 to each, `directionXYFromPlot` gives the side, `plotXY` loops of radius 1, 2, 3, 5 give the same plots as `plotDistance <= r` (7, 19, 37, 91), `plotCity` 0-18 at the right distances and 19, 20 no plot, `getNUM_CITY_PLOTS()` 19: **281 checks, 0 wrong** (12 wrong before the `plotXY` fix: the disks).
Left in Python: WorldBuilder's river tool (CvWorldBuilderScreen.py 1084-1206 sets the flags for squares); the delta-only forms `directionXY(dx, dy)` / `plotCityXY(dx, dy)` (no stock Python calls them).

### Checks in round 2
After every commit: `tools/fix-check.sh` build ok, 40 tests ok, square `513F4000`. Hex Fractal STANDARD seed 7, 100 turns: `D3D572B0` twice and the same after `--save-at 50` + `--load` (after `b9b4d470` and after `1fa0f19d`; it was `F6963688` before the `plotXY` fix).

## Round 3 (2026-12-25)

Commits (worktree `hex/core`; the submodule's `hex/core-gc` moves with each): `07ebdf43` explorer defines, `24463017` scenario rivers mended, `301773d6` revolt strength and the explorers' moves in the unit info, `068032c0` (submodule `f9353e3`) the city candidates, all off. fix-check after the last: build ok, 40 tests, square `513F4000`, nothing uncommitted.

**New hex reference checksum:** with the mod's `HEX_EXPLORER_SIGHT` and `HEX_EXPLORER_MOVES` at 1 (the master's change), Fractal STANDARD seed 7, 100 turns: `A5ECE000` (twice, and after save at 50 + load). Before the defines: `D3D572B0`.
A thing about the host to know when comparing checksums: a run with `--turns 505` gives other checksums at turn 100 than a run with `--turns 100` or `--turns 300`, on square as well (the "alive" column reads 7 instead of 8). Not looked into; compare runs of the same `--turns` only.

### 1. The three open findings, over 14 game pairs
(Fractal and Continents with seeds 3, 7, 11, 21, 33, 45, Archipelago with 7 and 21; STANDARD, 300 turns, `behave.py`; averages a game.)

| | Square | Hex |
|---|---|---|
| Units, turn 299 | 569.8 | 569.7 |
| Units built / units of the players killed, to turn 299 | 1102.7 / 218.1 | 1083.7 / 209.4 |
| Fights between players, all 14 games / turns of war | 2802 / 1606 | 2673 / 1595 |
| Fights with barbarians (not animals) | 1060 | 1013 |
| Fights with animals | 345 | 273 |
| Population, turn 100 / 200 / 299 | 80.6 / 390.1 / 734.6 | 77.5 / 365.5 / 663.9 |
| Production a turn, turn 299 | 1224 | 1105 |
| Cities, turn 100 / 299 | 23.1 / 65.1 | 21.4 / 65.6 |
| Land owned, turn 100 | 40.9% | 34.9% |
| Map seen by a player, turn 25 / 50 / 100 | 3.9 / 6.8 / 12.0% | 2.6 / 4.9 / 9.9% |
| Huts taken by turn 25 / 50 / 100 | 15.1 / 18.0 / 20.5 | 11.9 / 16.3 / 19.3 |
| First contacts by turn 25 / 50 / 100 | 7.4 / 11.3 / 14.7 | 5.9 / 9.4 / 14.3 |

- **(a) "6-16% more units" was the spread between six games.** Over 14 pairs the unit counts are the same, and so are units built and killed. Nothing to correct.
- **(b) Barbarians:** fights with barbarian units are level (4% fewer). Only fights with animals are a fifth fewer: animals attack what stands next to them, and there are six plots next to a unit, not eight. Geometry; left.
- **(c) Exploring** costs about a tenth of the huts and a sixth of the first contacts at turn 50, and is level by turn 100. Corrections, each measured alone on the 14 hex games (turn 50: map seen / huts / contacts): nothing 4.9% / 16.3 / 9.4; Scout and Explorer sight +1: 5.6% / 17.1 / 10.6; their moves +1: 5.2% / 17.2 / 10.6; both: 6.5% / 18.4 / 11.3 (square: 6.8% / 18.0 / 11.3). **Both together bring the first 50 turns level**; one alone goes half the way. In the code as two defines, `HEX_EXPLORER_SIGHT` and `HEX_EXPLORER_MOVES` (0 when missing; units whose default unit AI is `UNITAI_EXPLORE`); the master set both to 1 in the mod. The moves are added in `CvUnitInfo::getMoves`, so the unit, its help, the Civilopedia (its Python reads `getMoves`) and the AI's unit values all show 3 for the Scout; the sight is added in `CvUnit::visibilityRange`.
- **Seen on the way, by the 19 city plots:** population and production a tenth lower at turn 299, land owned at turn 100 a seventh lower (a new city's first border is 7 plots, not 9). See "City candidates" below.

### 3. Multiplayer
`OC4_KIT_MOD=~/Civ4-Native/mods-src/HexMap ~/Civ4-Native/tools/mp/mp.py play --bug --turns 50 --map Continents --size SMALL --seed 7 --wt ~/Civ4-Native/src/oc4-hex-core --name hex-core-mp50`, through the game lane (`--bug` takes the mod folder from `OC4_KIT_MOD`; the tool makes the save first and then hosts it): **PASSED, in sync to turn 50, 101 checks**; the host itself compared 877 checksums. All three copies ran `Mods\HexMap\` (their logs; the join side's `multiplayer-return.txt`). Run folder `testgames/mp-runs/hex-core-mp50`. Nothing in the tool or the multiplayer code had to change. Run at `24463017`, before the explorer defines were set in the mod. Not run: `--hard`, `--break`, against the PN50.

### 4. WorldBuilder saves and scenarios
- A hex game (Fractal STANDARD seed 7, turn 60) written as a WorldBuilder save with the game's own `CvWBInterface.writeDesc`, loaded with the mod and written again: all 4368 plots have the same plot type, terrain, feature, resource, improvement, route, `isNOfRiver`, `isWOfRiver`, both flow directions, river crossing count and fresh water; the same 11 cities; `wbdiff.py` of the first and the second written file: "the same". So the three-side encoding survives: the file's `RiverNSDirection` / `RiverWEDirection` lines carry it. (Scripts `wbw.py` in the scratchpad; OpenCiv4 side only, the original was not run.)
- **Earth18Civs with the mod:** its rivers are laid for squares; 297 pieces came out, 207 reaching no water. The mender now also runs at the start of `CvGame::assignStartingPlots` (after a scenario's map is applied): 108 pieces, 18 reaching no water; river plots 1221 (square 1362), fresh water plots 1272 (1443); 33 river sides run along water (the map's own coast rivers). It starts and plays 40 turns with all 18 players. The picture of it was not looked at.
- Host, not mine: `--map <WorldBuilder save> --turns 0 --exec ...` loads no map (the script sees a 0 x 0 map) and crashed once with a segmentation fault; with `--turns 1` it is fine. The same on square was not tried.

### 6. Odd height with north-south wrap
The WorldBuilder save above cut to 84 x 51 with `wrap Y=1`: on hex the map comes up with the wrap switched off (north and south neighbours of the top row are no plots, distance from the top row to the bottom row is 50) and plays 30 turns; on square it wraps. Cut to 84 x 50 it wraps on hex too, and the seam is right: from (10,49), an odd row, north-east is (11,0) and north-west (10,0).

### 5. Texts that are untrue on hex
Looked at: every English text of the game's three `XML/Text` folders (10008 keys, newest copy of each) for north, south, diagonal, square, adjacent counts and the city radius; and `CvGameTextMgr.cpp` for direction words.
- `CvGameTextMgr.cpp` builds no text with a direction or a count of neighbours, but for the debug line of a river's flow (2254-2270, cheat mode only). The moves in a unit's help come from `CvUnitInfo::getMoves` (right on hex, see above).
- **`TXT_KEY_CONCEPT_NUKES_PEDIA`**: says a nuke also damages "the eight squares that are adjacent" (six on hex).
- **`TXT_KEY_CONCEPT_CITIES_PEDIA`**: the city radius "consists of the city's square and the nine adjacent squares" and then "expands one space in each direction, except the direct diagonal spaces", a "fat cross" (on hex: six neighbours, then two rings, 19 plots); "cannot be constructed within two spaces of another city" stays true.
- The word "square(s)" for a plot: `TXT_KEY_HINT_INTERFACE_11`, `TXT_KEY_HINT_INTERFACE_36`, and the concept pages Air Units, Borders, Cities, City Network, Combat, Exploration, Food, Movement, Production, Terrain ("the world is made up of land and water 'squares'"), Transport, War. Wording only.
- Nothing found that says "diagonal move", "north of" or a number of directions in unit help, promotions, missions or hints.
- A fix would have to give these pages other text. They are named by key from the game's concept XML, so new keys of our own need a changed copy of that XML, and the same keys with our wording would replace the game's texts: both are the master's call. Not done.

### City candidates (the master's addition; nothing is switched on)
Population and production are a tenth lower on hex late in the game: a city has 19 plots, shares about as many, and so has 16.5-17.7 to itself against 18-19.6. Five defines, read only on hex, 0 = off when missing (`CvHexMap.h`, `CvGlobals::cacheGlobals`): `HEX_CITY_PLOT_FOOD`, `HEX_CITY_PLOT_PRODUCTION` (extra yield of the city's own plot, `CvPlot::calculateYield`), `HEX_GROWTH_PERCENT` (the food a city needs to grow, in percent, `CvCity::growthThreshold`), `HEX_CITY_HEALTH` (`CvCity::goodHealth`), `HEX_CITY_HAPPY` (`CvCity::happyLevel`). Nothing is stored in a save. Each alone on the 14 hex games (300 turns, the mod's explorer defines on), averages a game:

| | Population turn 100 / 200 / 299 | Production a turn 100 / 200 / 299 | Units 299 |
|---|---|---|---|
| Square | 80.6 / 390.1 / 734.6 | 134 / 491 / 1224 | 570 |
| Hex, nothing | 77.0 / 352.2 / 685.0 | 125 / 443 / 1099 | 561 |
| `HEX_CITY_PLOT_FOOD` 1 | 81.5 / 379.2 / 703.4 | 134 / 449 / 1198 | 584 |
| `HEX_GROWTH_PERCENT` 90 | 81.3 / 385.7 / 703.4 | 130 / 472 / 1222 | 587 |
| `HEX_CITY_HEALTH` 1 | 76.1 / 349.7 / 681.1 | 125 / 422 / 1067 | 554 |
| `HEX_CITY_HAPPY` 1 | 81.6 / 374.8 / 699.9 | 132 / 451 / 1123 | 593 |
| `HEX_CITY_PLOT_PRODUCTION` 1 | 82.0 / 380.3 / 721.0 | 150 / 481 / 1293 | 604 |

**Recommendation: `HEX_GROWTH_PERCENT` 90** (a city needs a tenth less food to grow). It is the one that is level at all three marks without overshooting: population within 1% to turn 200 and 4% low at 299, production within 4% and level at 299. Extra production on the city plot overshoots early (12% more production at turn 100) and gives more units; health does nothing; happy and food help population but leave production 2-8% low. One set of 14 games each: differences of a few percent between the candidates are inside the spread.

### 2. The whole game
- **Games to the end** (STANDARD, normal speed, `--turns 505`, seeds 7 and 21, Fractal / Continents / Archipelago). Release build, before the explorer defines: 6 of 6 hex games end with a winner, no crash (culture turn 381, 416, 437, 450; time at turn 500 twice). Square, the same six: culture 408 and 478, space race 448 and 496, time twice. Assert build (`build/Assert`, with the explorer defines and the revolt change): 6 of 6 hex games end with a winner (culture 437, 440, 471; diplomatic 467; time twice), **0 asserts**, no crash.
- Hex games end by culture more often (4 of 6 and 3 of 6 against 2 of 6 on square) and never by space race in these twelve. Not looked into; six games a side is few.
- **Time a turn, turns 250-350, Release:** hex 89, 90, 80, 140, 106, 70 ms; square 101, 99, 121, 127, 125, 68 ms (Fractal 7, Continents 7, Archipelago 7, then seed 21). Level.
- **Late-game rules**, script `rules.py` (scratch; Pangaea SMALL seed 7 after 5 turns, units placed by script) on square and hex, and the code read:

| Rule | Square | Hex | |
|---|---|---|---|
| Recon, air strike, air bomb, interception, range strike: `plotDistance <= airRange` | Fighter (6): 120 plots | 126 plots, none further than 6 | the hex disk; about the same size (r 3: 37 / 37, r 4: 61 / 61, r 8: 205 / 217) |
| Paradrop (range 5) | 53 land plots, none further than 5 | 51 | level |
| Tactical nuke (range 4) | 52 targets | 54 | level |
| Nuke blast (`nukeExplosion` range 1), a unit on every plot within 2 | 1 + 8 hit, ring two 0 of 12 | 1 + 6 hit, ring two 0 of 12 | one ring of six |
| Revolt strength, all neighbours the other player's (pop 1, era 0) | 21 | 21 (17 before the correction) | level now; none 5 / 5, half 13 / 13 |
| River crossing from both sides | 384, all agree | 252, all agree; never north or south | |
| Blockade (`SHIP_BLOCKADE_RANGE` 3: water of the ship's area in the range loop) | 49 cells | 37 | **a quarter fewer plots on hex**; not changed (range 4 would be 61) |
| Sight / moves: Warrior, Scout, Explorer | 1, 1, 1 / 1, 2, 2 | 1, 2, 2 / 1, 3, 3 (unit info says 3) | the explorer defines |

  Read, no script: fallout and nuke victims (`isNukeVictim`: the range loop), collateral and flanking (units in the attacked plot, no geometry), withdrawal and great generals (no geometry), amphibious attack (attacker on water, defender on land: no geometry) and river attack (`isRiverCrossing(directionXY(from, to))`, the plot form), spies (cost by `plotDistance` to the capital over `maxPlotDistance`: a ratio), distance maintenance (the same ratio), religion spread (`plotDistance`), plot danger (range loops), forts and canals (a ship passes a city or fort; no corner rule on hex), ocean crossing (terrain), circumnavigation (`CvTeam::testCircumnavigated`: every column or every row has a revealed plot; columns are the offset columns). All right as they are.
- **Trade and the state of cities, turn 200, six games summed** (`conn.py`): cities connected to their capital 310 of 313 on hex, 302 of 304 on square; trade routes 693 / 677, of them foreign 346 / 442; commerce from trade 1388 / 1498; coastal cities 215 / 200; cities on fresh water 104 / 98; distance maintenance 568 / 578; angry cities 0 / 5, unhealthy 18 / 15. The network works; a fifth fewer foreign routes on hex was not looked into.
- Not done from the list: scenes for air rebase, bombard and collateral numbers, a blockade laid by a ship in play, culture flips over many turns (only the strength was compared).

## Seen in the AI's play

- Nothing that looks broken in the counts: the hex AI expands about as fast as on squares (numbers above). Not looked at: single units' moves, stuck units, wars, naval play. That needs pictures or a longer log.

## Round 4 (2026-12-25)

Mod as it is: `HEX_MAP` 1, `HEX_EXPLORER_SIGHT` 1, `HEX_EXPLORER_MOVES` 1, `HEX_GROWTH_PERCENT` 90.
Commits: worktree `e68d504e`, game core `db663df` (a comment only). Scripts: `tools/hex/r4/`.

### Reference
Hex Fractal STANDARD seed 7, 100 turns: `30373F00`, twice and after save@50/load. Square `513F4000`.

### 1. The 14 pairs, 300 turns (square / hex)
| turn | cities | population | units | production | kills |
|---|---|---|---|---|---|
| 100 | 23.1 / 22.1 | 80.6 / 81.3 | 97.7 / 98.4 | 134 / 130 | 6.8 / 5.6 |
| 200 | 53.5 / 53.0 | 390.1 / 385.7 | 317 / 325 | 491 / 472 | 69.5 / 53.7 |
| 299 | 65.1 / 65.9 | 734.6 / 703.4 | 570 / 587 | 1224 / 1222 | 218 / 216 |

Scores at 299, lowest-highest: 1275-2835 / 1097-2718; leader's lead over the second 320 / 234.
Wars 4.9 / 4.6, cities conquered 9.4 / 9.1.

### 1. How games end, 12 a side (Fractal, Continents, Archipelago x seeds 7, 21, 3, 11; `--turns 505`)
| | space | culture | time |
|---|---|---|---|
| square | 5 (422, 435, 448, 481, 496) | 3 (398, 408, 478) | 4 |
| hex | 0 | 7 (388, 419, 431, 445, 450, 465, 477) | 5 |

What was measured to find why (source: our own runs; rules from the SDK source):
- Economy on 8 pairs (Fractal, Continents x 4 seeds) at turn 350, square / hex: techs known by all
  394 / 401, the leader's techs 73 / 73, research 4453 / 4645, production 2112 / 2220, commerce
  3178 / 3226, culture a turn 3197 / 3597 (turn 300: 1726 / 2061), third city's share of legendary
  27% / 27%. Level but for the culture, 12-19% higher on hex from turn 300.
- Three pairs traced to the end (`late2.py`): the hex AIs build the Apollo Program and the parts and
  launch (Continents 3: launches at 480 and after, three ships under way at 499), so no rule stops a
  spaceship. In these three hex games the leader has all 91 techs at 480 or not by 499; on square at
  400-480. The culture victories on hex fall at 388-477, before the ships are done.
- Not found: one rule that makes it so. Wars and conquests are level; the leader's lead is a little
  smaller on hex. With 12 games a side, 0 against 5 is unlikely to be chance alone (about 1 in 25),
  7 against 3 culture wins could be.
Recommendation: no change now. If space victories should be as frequent, look next at why the
culture rate is higher after turn 300 (the slider: the AI's culture strategy) with more games.

### 2a. Foreign trade routes: level
14 pairs at turn 200 (`trade2.py`), square / hex: route slots 1698 / 1691, routes 1684 / 1677,
foreign 782 / 844, open borders pairs 132 / 146, foreign cities in reach of the capital 960 / 1160.
The "fifth fewer" of round 3 came from 6 games and was chance. Nothing to correct.

### 2b. Blockade: keep range 3
`SHIP_BLOCKADE_RANGE` 3 (the game's GlobalDefines.xml) covers 49 cells on square, 37 plots on hex;
4 would cover 61. A privateer laid at every coastal city of six games at turn 150 (`blk.py`),
a blockade, square / hex 3 / hex 4: cities within the reach for plunder 1.53 / 1.24 / 1.82, gold
2.21 / 1.75 / 2.62, water plots closed (games where the script's mission was carried out) 15.9 /
12.5 / 18.3. Range 3 is a fifth under square, range 4 a sixth over. Recommendation: keep 3: the
same number of steps as on square, and no change. If wanted, it is the game's own define in the
mod's GlobalDefinesAlt.xml, no code.
Not explained: in 4 square and 2 hex games the pushed plunder mission closed no plot at all.

### 3. Scenes (`scenes.py`, `flip.py`)
- Air rebase: no range rule in the SDK (a fighter of range 6 can move to an own city 30-44 plots
  away on both maps, not to the plot beside it).
- Bombard: a catapult can bombard from every land neighbour of the city (6 on hex, 7-8 on square),
  from none of the plots two away (0 of 12 on both). Rate and collateral numbers (rate 8, damage
  100, limit 50, 6 units) are the unit's own and are applied inside one plot (CvUnit.cpp): no
  geometry. The script's pushed bombard and attack missions were not carried out in a run without a
  window, so the drop itself was not seen.
- Culture flip: a city of 3 between two cities of another player 3 plots west and east, which get
  30 or 100 culture a turn, 4 seeds x 2 rates. First revolt after (median) 25 turns on square, 28
  on hex; flipped after 45 / 40 (square: 31-66 and one not by 200; hex: 7-175). Level; the spread
  is the AI's garrison.

### 4. Multiplayer
`mp.py play --bug --hard --turns 50 --map Continents --size SMALL --seed 7`, `OC4_KIT_MOD` the mod:
PASSED, in sync to turn 50, 113 checks. `--break 20 --turns 30`: noticed, as it has to be.

### 5. Texts
`mods-src/HexMap/Assets/XML/Text/HexMap_Text.xml`: our own text for `TXT_KEY_CONCEPT_NUKES_PEDIA`
and `TXT_KEY_CONCEPT_CITIES_PEDIA` in five languages. `textchk.py`: with the mod the game shows
ours (1014 and 1556 characters, 4 and 3 links, all known types, tags closed), without it the
game's own (3874 and 10038); the Borders page is the same in both. `mods-src/HexMap/README.md`.

### 6. Review of the whole diff
Game core against ba7c37f and host files against cf99f494, read hunk by hunk: every changed line
is behind `isHexMap()` or gives the same value on square (`plotDistanceXY`, `stepDistanceXY`,
`numCityPlots()`, `numSideDirections()`); streams and arrays keep `NUM_CITY_PLOTS`; the hex defines
are read once in `cacheGlobals()`; no debug output but the assert build's. One comment moved.

## Round 5 (2026-12-26): why hex games ended by culture and not by space

Result: chance in the first seeds. Over 40 pairs the endings are level. No rule was changed, no
commit. Scripts and traces: `tools/hex/r5/` (`diag40/` the 80 traces, `city/`, `start/`).
All numbers are from our own runs; the rules are read in the SDK source (CvPlayerAI.cpp,
CvTeamAI.cpp, CvCity.cpp).

### The count that settles it
Fractal and Continents, STANDARD, to the end (`--turns 505`, `diag.py`), endings read by `ends.py`:

| seeds | map | culture | space | time | other |
|---|---|---|---|---|---|
| 7, 21, 3, 11, 33, 45, 51, 62, 77, 88 | square | 7 | 12 | 1 | 0 |
| | hex | 14 | 5 | 1 | 0 |
| 101-110 | square | 14 | 6 | 0 | 0 |
| | hex | 6 | 10 | 0 | 4 |
| all 40 | square | 21 | 18 | 1 | 0 |
| | hex | 20 | 15 | 1 | 4 |

The first twenty seeds lean one way and the next twenty the other. ("other": a winner before 500
that has neither three legendary cities nor a spaceship.)

### Why single games differ: the AI's culture choice
`CvPlayerAI::AI_getCultureVictoryStage` adds the leader's traits, holy cities, favourite civic and
"nonsense" = the capital's x + y modulo 7; from 10 the AI goes for culture, and at stage 3 (a late
era and three religions a city or three high-culture cities) it puts the slider on culture. It reads
no plot count, city-plot count or distance. Start plots differ between the maps for the same seed,
so other AIs go for culture in the hex game than in the square one.
- 50 starts a side (`start.py`): players at 10 or more from traits and capital alone 80 of 350 on
  square, 73 on hex.
- 40 pairs traced (`stage.py`): players at 10 by turn 350: 69 / 61; players that put the slider at
  50% or more: 72 / 60, in 38 / 36 games; first slider turn (median) 320 / 330.

### What else was measured and is level (40 pairs, square / hex)
- Religions a city at 350: 2.0 / 1.9; holy cities 7.0 / 7.0. The religion hypothesis is wrong.
- Techs at 350: average 66.2 / 66.2, leader 72.6 / 72.4; at 400 74.2 / 74.9 and 82.0 / 81.5.
- First player at 85 techs: median turn 420 / 420; at all 91: 450 / 450; first spaceship part 400 / 400.
- Leader's share of research at 400: 34% / 33%; of population 30% / 30%. Pairs at war 1.2 / 1.2.
- Culture runners 80 turns after the slider (`runners.py`): third city at 69% / 71% of legendary,
  culture a turn 2287 / 2410.
- Top three cities of runners at turn 420, 12 pairs (`city.py`): culture 45958 / 47320, population
  15.4 / 15.5, plots worked 13.3 / 12.5, specialists 2.2 / 3.3. These cities are far below 19 plots
  worked, so 19 against 21 plots does not reach them.

### The defines are not involved
The 12 games of round 4 on hex with growth off, explorer defines off, all three off: culture 5-7,
space 0-2 of 12 in every variant (same start plots, so the same AIs go for culture).

### Rules that do read plot counts, noted and left alone
- `AI_isLandTarget`: 8 or more of the other team's land plots next to ours (`isAdjacentTeam`, six
  neighbours on hex, eight on square).
- `AI_getCloseBordersAttitude`: 3% for every plot of the other player inside our cities' radius (19
  plots a city on hex), at most 60.
Wars and conquests are level over 14 and 40 pairs, so nothing was changed.

### Left open
- Four of the 40 hex games ended before 500 by something other than culture, space or time, none
  on square; the hex variants of round 4 had 4 such endings (diplomatic, domination) in 36 games.
  Rerun with `endchk.py`: three diplomatic (Fractal 108 and 110, Continents 107), one domination
  (Continents 109). With round 4's variants that is 6 diplomatic and 2 domination endings in 88 hex
  games against none in 52 square games: too few to call (about 1 in 12 by chance for the
  diplomatic ones), not traced to a rule. Worth a count if it shows up in play.

## Round 6 (2026-12-27): early diplomatic and domination endings; the AI's border measures

Commits: worktree `cc06ba24`, game core `1089dc2` (and `5885df3e` / `6b72dc2` before it).
Checks: fix-check PASS, square `513F4000`; hex `30373F00` twice and after save@50/load (the
100-turn game does not change: no pair is a land target that early). Traces: `tools/hex/r6/`.
All numbers from our own runs; rules read in the SDK source (CvTeamAI.cpp, CvPlayerAI.cpp,
CvPlayer.cpp).

### The early endings: not a difference after all
Round 5 read the kind of ending from the trace and could take a diplomatic win for a space win.
Read from the game itself (`getVictory`), the 40 pairs before any change:

| | culture | space | time | diplomatic | domination |
|---|---|---|---|---|---|
| square | 21 | 17 | 1 | 1 | 0 |
| hex | 20 | 14 | 2 | 3 | 1 |

(The 17 games round 5 called space were played again: all 12 square ones are space; of the hex five
one, Continents 45, is time.) Square has a diplomatic win too (Continents 107, turn 440), so it is
4 against 1 in 40, and with round 4's 12-game sets 8 in 88 against 1 in 52: can be chance.

The four hex games: Fractal 108 (turn 320) and Fractal 110 (turn 360) are Apostolic Palace votes
(threshold 75% of the religion's population, both before the United Nations exists); Continents 107
(turn 420) is the United Nations, the winner holding 290 of 870 votes itself; Continents 109 is
domination at 430 (land 42% at 400 with three vassals, 66% at 450). Votes count population, or
cities with the religion: no geometry (`CvPlayer::getVotes`).

### Measures over 40 pairs, turns 200 / 300 / 400 (square | hex before)
- Land owned: 86.5 / 97.5 / 99.2% | 84.7 / 97.0 / 99.4% (turn 100: 41.0 | 39.1).
- Top team's land share: 22.6 / 29.0 / 31.1 | 21.9 / 28.6 / 30.9; population share 23.4 / 28.3 /
  32.3 | 24.8 / 28.9 / 32.8.
- Average attitude between AIs (0 furious .. 4 friendly): 2.4 / 2.3 / 2.2 | 2.4 / 2.2 / 2.2;
  friendly 18.5 / 11.2 / 13.8% | 18.1 / 11.9 / 14.8%.
- Vassals a game: 0.2 / 0.7 / 1.4 | 0.2 / 0.9 / 1.4. Defensive pacts 0.0-0.4 both; no permanent
  alliances. Pairs at war 0.6 / 0.5 / 1.2 | 0.7 / 0.5 / 1.2.
- Culture ranges: a city claims 7, 19, 37, 61, 91 plots at ranges 1-5 on hex, 9, 21, 37, 61, 89 on
  square (counted from `plotDistance`).

### What was off by geometry, and corrected
Two plot counts feed attitude, war and vassal rules:
- `AI_calculateStolenCityRadiusPlots` (plots of the other player inside our cities' radius; 19
  plots a city on hex): 35.5 / 50.8 / 69.4 | 31.9 / 41.0 / 56.7.
- `AI_calculateAdjacentLandPlots` (their land plots next to ours; six neighbours on hex): 143 / 173
  / 179 | 115 / 138 / 139; pairs at 8 or more (`AI_isLandTarget`): 8.1 / 8.8 / 9.2 | 7.0 / 7.8 / 7.8.
- The close-borders percent they make (`AI_getCloseBordersAttitude`: 3 a stolen plot up to 60, plus
  40 for a land target), summed over pairs: 428 / 498 / 553 | 377 / 431 / 474, 12-14% lower.
Change, behind `isHexMap()`: stolen plots count 21/19; a land target from 6 adjacent land plots
(8 on squares). A first try with 7 left the 40 hex games 4-9% short of square in land targets.
With 6, seeds 101-110 to turn 400 (square | hex before | hex now), turns 200 / 300 / 400:
land-target pairs 8.0 / 8.4 / 8.8 | 6.8 / 7.5 / 7.5 | 8.2 / 8.3 / 8.7; close-borders percent
428 / 484 / 540 | 363 / 412 / 449 | 423 / 449 / 502.
`AI_isLandTarget` is also read by the surrender rule, the war plans and the demand threshold.

### Endings after the change
With the threshold at 7 the 40 hex games ended: culture 18, space 18, diplomatic 2, domination 1,
time 1. With 6 the games were played to turn 400 only (20 of them), not to the end.

## Round 7 (2026-12-25): the rules that count neighbours or city plots, one by one

Source for every rule here: the SDK game core (`gamecore/CvGameCoreDLL`). Plot counts: a city's
radius is 21 plots on square, 19 on hex; neighbours 8 / 6; within n steps of a square loop
(`plotXY`, -n..n) 9, 25, 49, 81, 121 on square and 7, 19, 37, 61, 91 on hex. A loop that also asks
`plotDistance <= n` has 9, 21, 37, 61, 89 on square, so from range 3 the two maps agree there.
The lists were made with `tools/hex/r7/loops.py` (loops over directions and city plots, with their
counters and the numbers after them) and `range.py` (range loops), then read by hand.

### Endings, 40 games a side, played to the end
| | culture | space | diplomatic | domination | time |
|---|---|---|---|---|---|
| square | 21 | 17 | 1 | 0 | 1 |
| hex before round 6 | 20 | 14 | 3 | 1 | 2 |
| hex, land target from 7 | 18 | 18 | 2 | 1 | 1 |
| hex, land target from 6 (final) | 21 | 16 | 1 | 1 | 1 |
Traces of the last row: `tools/hex/r7/hex-6-end/`. Mean end turn 440.

### The table (S = scaled behind `isHexMap()`, R = a ratio or already relative, N = left as it is)
| file:function | what it counts | against | | why |
|---|---|---|---|---|
| CvCity::updateFeatureHealth | health percent of features over the city's plots | /100, whole health points | S (round 7) | 19 plots for 21: x21/19 before the division |
| CvCity::updateFeatureHappiness | happiness of features and improvements over the city's plots | whole points | N | whole points a plot that the player counts; 21/19 would only show from 10 such plots |
| CvCity::getAdditional.. / line 4323 (free specialists by improved plots), CvCityAI 3350 | improved plots in the radius | whole specialists | N | same reason |
| CvCity::cultureStrength | neighbours of the plot we own | x era | S (round 3) | x8/6 |
| CvCity::canApplyEvent / applyEvent | improvements in the radius | the event's minimum (data) | N | small minimums; 18 plots are enough |
| CvCity::countNumWaterPlots, countNumRiverPlots, countNumImprovedPlots | plots in the radius | building values, `numCityPlots()/2` | R | values beside other values, or already a share |
| CvCity::alterSpecialistCount, doTurn, verifyWorkingPlots, getBestYieldAvailable | plots worked | population | R | bounded by population, not by plots |
| CvCityAI::AI_neededAirDefenders | foreign-owned plots within 5 steps (square loop) | (n+2)/8, cap 2 or 4 | S (round 7) | 91 plots for 121: x121/91 |
| CvCityAI::AI_calculateCulturePressure | 1 an unowned or lost plot; (100 - our %) x4 / plots a contested one; bonus values | 0, 50, 90, 100 | N | the contested part already divides by the plot count; the rest is 9.5% lower |
| CvCityAI::AI_countGoodTiles, AI_countGoodSpecialists | good plots | population | R | |
| CvCityAI::AI_updateBestBuild (good tile, food plot, worker counts) | plots | population, health, happy | R | |
| CvCityAI::AI_updateWorkersNeededHere | unimproved plots that are worked | workers there | R | bounded by population; workers level in the games |
| CvCityAI::AI_doHurry | food surplus over the plots | < 3 means "wait" | N | 9.5% lower sum against a small fixed number; not seen in the measures |
| CvCityAI::AI_doEmphasize | high-food and high-hammer plots | population, < 2 | N | same |
| CvCityAI::AI_chooseProduction line 978 | land bonuses in the radius | > 1 (or population > 3) | N | same |
| CvCityAI::AI_countNumBonuses (other uses), AI_buildingSpecialYieldChangeValue, AI_totalBestBuildValue, AI_countBestBuilds | plots | > 0, or a value | R | |
| CvCityAI::AI_bestPlotBuild | irrigation carried to neighbours | any | R | |
| CvPlayerAI::AI_foundValue: owned, bad, taken, water, other-area plots | plots in the radius | `numCityPlots()` /2, /3, /4, x2/3 | R (round 1) | |
| CvPlayerAI::AI_foundValue: the value itself | 1000 + a value a plot + fixed additions | AI_getMinFoundValue (600 x cost factor) | N | plot part 9.5% lower; cities are level in the games (below) |
| CvPlayerAI::AI_foundValue: greater bad tiles | plots within 5 by `plotDistance` | > 12 | R | 89 on square, 91 on hex |
| CvPlayerAI::AI_countDeadlockedBonuses | bonuses a city here would block | divides the value | R | |
| CvPlayerAI::AI_targetCityValue | bonus, owned, adjacent plots in the target's radius | added to the value | R | compared between cities |
| CvPlayerAI::AI_cityTradeVal, AI_doDiplo (11235) | plots in the radius | value; half of possible | R | |
| CvPlayerAI::AI_countPlotDanger, AI_getUnitDanger | enemy-owned plots beside (and roaded ones at two steps) added to the unit count | defenders, > 0 | S (round 7) | 6 and 12 for 8 and 16: x4/3 rounded |
| CvPlayerAI::AI_adjacentPotentialAttackers | our units beside a plot | 0, 1, divisors | N | counts units, which stack; not a plot count |
| CvPlayerAI::AI_getOurPlotStrength, AI_getEnemyPlotStrength, AI_getWaterDanger | unit strength within a range | each other | R | units within n moves is the real quantity |
| CvPlayerAI::AI_getPlotAirbaseValue, AI_getPlotCanalValue | foreign cities within 4; water areas beside | value | R | |
| CvPlayerAI::AI_getCloseBordersAttitude | stolen radius plots | 3% a plot up to 60 | S (round 6) | x21/19 |
| CvPlayerAI::AI_civicValue (9395), AI_techValue (3539) via CvPlayer::countCityFeatures | features in all city radii | x5, x25 in a value | N | 9.5% lower inside a larger value |
| CvPlayerAI advanced start functions | plots in the radius | values | R | not played in the test games |
| CvTeamAI::AI_isLandTarget | their land plots beside ours | 8 | S (round 6) | 6 |
| CvTeamAI, CvSelectionGroupAI otherwise | no loop over neighbours or city plots | | | |
| CvUnitAI::AI_getPlotDefendersNeeded | foreign or coastal plots within 2 (square loop), enemy ones x5 | < 4 | S (round 7) | 19 plots for 25: x25/19 |
| CvUnitAI::AI_patrol, AI_explore, AI_exploreRange, AI_pillageValue, AI_targetCity, AI_targetBarbCity, AI_nukeValue, AI_nukeRange, AI_choke, AI_airBombPlots, AI_paradrop, AI_reconSpy, AI_poach, AI_carrierSeaTransport, AI_pirateBlockade | points for neighbours or plots in range | the best of the candidates | R | every candidate is scored alike |
| CvUnitAI::AI_bestCityBuild, AI_workerMove, AI_improveLocalPlot | plots to improve | the best | R | |
| CvUnit::healRate, bombardTarget, sabotageProb, destroyProb, stealPlansProb | units or a city on a neighbour | best, any, counter-spies | R | unit counts |
| CvPlayer::receiveGoody | barbarians, one chance a neighbour | the data's chance | S (round 7) | chance x8/6 (at most 100) |
| CvPlayer::canFound, CvPlayer::addFreeUnit, initTriggeredData | distance, any plot | | R | |
| CvPlot::doFeature | forest growing from side neighbours | chance | S (round 2) | x4/6 |
| CvPlot: isCoastalLand, isAdjacentToLand, isAdjacentOwned, isAdjacentTeam, isAdjacentPlayer, isIrrigationAvailable, isRiverSide, updatePlotGroup, setPlotType | any neighbour | yes or no | N | geometry itself: a plot that touches water only by a corner is not coastal on hex |
| CvPlot::calculateCulturalOwner | side neighbours | any | R | |
| CvGame::normalizeAddFoodBonuses, normalizeAddGoodTerrain, normalizeAddExtras | food bonuses, good plots, hills in the start's radius | 3 (5), 4, 3, and others | N | the start gets the same goods in 19 plots as on square in 21 |
| CvGame::normalizeAddExtras (land bias) | water plots | `numCityPlots()/2` | R | |
| CvMapGenerator::canPlaceBonusAt, getRiverValueAtPlot | neighbours | none of another bonus; best | R | |

### Changed in round 7 (game core `8be8057`, worktree `72a25361a`), all behind `isHexMap()`
Feature health x21/19; air defenders' plot count x121/91; border danger x4/3; fort and bonus
guards' plot count x25/19; hut barbarians' chance x8/6. None touches the save layout (feature
health is the same stored field, set again by the same function).

Measure, 14 pairs to turn 300 (square | hex before | hex now), `tools/hex/r7/r7-*.out`:
- turn 100: cities 23.1 | 22.1 | 22.1; population 80.6 | 81.3 | 81.8; workers 15.9 | 16.1 | 15.7;
  improvements 65.9 | 61.3 | 61.5.
- turn 200: cities 53.5 | 53.0 | 51.6; population 390 | 386 | 387; production 491 | 472 | 496.
- turn 299: cities 65.1 | 65.9 | 65.6; population 735 | 703 | 708; units 570 | 587 | 583; workers
  86.5 | 84.3 | 80.8; improvements 592 | 556 | 560; production 1224 | 1222 | 1223; pairs at war
  4.9 | 4.6 | 5.6; cities conquered 9.4 | 9.1 | 9.9.
Nothing moved beyond what 14 games scatter. The found value's fixed minimum does not show: cities
are level throughout. Improvements stay 5-6% lower, which is the 18 workable plots for 20.
Checks: fix-check passes (square `513F4000`, 40 tests); hex Fractal STANDARD seed 7, 100 turns
`30373F00` twice and after save at 50 and load (the same value as before: this game does not meet
the changed rules in 100 turns; the 14 games do differ from before).

### Still unchecked on hex (plain list)
- Rules by range in moves (plot danger range 4, closeness 7, air and nuke ranges, the minimum city
  distance, blockade range): the same number of moves covers about a quarter fewer plots on hex and
  no free diagonal. Left as geometry; only the games' totals were measured, not each rule.
- The absolute counts left unscaled in the table (N rows): feature and improvement happiness, free
  specialists by improved plots, AI_doHurry's food surplus, AI_doEmphasize, the "more than one
  land bonus" worker rule, culture pressure's whole-plot part, civic and tech values from city
  features, the found value against its minimum. Each is 9.5% low; none was measured alone.
- Coastal by corner: fewer plots and cities count as coastal on hex. Not counted how many, nor
  what it does to harbours, lighthouses and sea trade (trade routes were level in round 4).
- The start normalizer gives the same goods in 19 plots as in 21: capitals may be a little richer
  a plot. Not measured.
- Advanced start, events with plot conditions, espionage missions by adjacency, air units,
  nukes, paradrops, pirates: the code was read, no game was played for them.
- Files outside the list read this round (CvTeam, CvArea, CvMap, CvDeal, CvSelectionGroup,
  CvGameTextMgr's help texts that name plot counts, the Python map scripts and CvGameUtils): only
  searched for loops over directions and city plots, not read rule by rule. Map scripts still
  place land, rivers and bonuses with square assumptions apart from the river mending.
- Human play: every measure is AI against AI, headless. Scripted missions are still not carried
  out reliably in headless runs, so bombard, plunder and attack orders were seen in scenes only.
- Game speeds other than normal, map sizes other than STANDARD, Archipelago beyond 3 seeds, team
  games and the scenarios: not run.

## Round 8 (2026-12-25): breadth

No code changed; worktree `72a25361a`, game core `8be8057`. Scripts and traces: `tools/hex/r8/`.

### Why the reference checksum stayed `30373F00`
The reference game is nearly untouched and the checksum does not read what was touched. `ref.py`
on the hex reference game (Fractal STANDARD seed 7, 100 turns): of 1230 city-turns, 10 have a
feature health that 21/19 moves over a whole point, all one city (Karakorum, 550%: 5 becomes 6,
turns 75-84, and the game does report 6); 21 huts were opened, none gave barbarians (experience 1,
gold 8, map 5, technology 3, warrior 4). The checksum (`CvGame::calculateSyncChecksum`) adds the
random seeds, cities, population, deals, owned plots, areas and per player score, population,
land, gold, assets, power, cities, units, groups and yields; a health point in a city that is not
short of health changes none of these. The other three changes are AI counts for air defenders,
fort guards and border danger in war, which a 100-turn game without war or aircraft does not use.

### Breadth: one game each, Fractal seed 7, hex with the mod against its square twin
Release and assert build give the same totals in every pair. Cities / population / units / pairs
at war at the end, square | hex:
| game | turns | square | hex | asserts (hex) |
|---|---|---|---|---|
| DUEL | 150 | 7 / 52 / 30 / 0 | 8 / 62 / 33 / 0 | 0 |
| TINY | 150 | 15 / 67 / 58 / 0 | 16 / 103 / 61 / 0 | 0 |
| LARGE | 150 | 57 / 322 / 307 / 3 | 53 / 266 / 274 / 2 | 0 |
| HUGE | 150 | 81 / 360 / 359 / 0 | 82 / 421 / 379 / 0 | 0 |
| Quick | 100 | 38 / 209 / 191 / 0 | 44 / 226 / 195 / 0 | 0 |
| Epic | 225 | 45 / 235 / 209 / 1 | 48 / 259 / 218 / 0 | 0 |
| Marathon | 450 | 48 / 301 / 235 / 0 | 42 / 241 / 244 / 2 | 1 (gold, below) |
| two teams of three | 150 | 49 / 311 / 212 / 0 | 38 / 241 / 184 / 0 | 0 |
| Advanced Start | - | stalls at turn 0 | stalls at turn 0 | 0 |
| No Barbarians | 150 | 43 / 231 / 191 / 0 | 47 / 261 / 240 / 0 | 0 |
| Raging Barbarians | 150 | 37 / 184 / 168 / 0 | 40 / 190 / 192 / 0 | 0 |
| Always War | 150 | 40 / 217 / 190 / 1 | 49 / 244 / 220 / 0 | 0 |
| One City Challenge | 150 | 37 / 206 / 202 / 1 | 39 / 223 / 211 / 1 | 0 |
| Permanent Alliances | 300 | 63 / 744 / 506 / 0 | 64 / 706 / 530 / 0 | 0 |
One game a row, so the differences are single-game scatter (hex higher in 9 rows, lower in 4).
Speeds: the host has no speed option, so the test mods in the scratchpad swap the speed's values
under the name of Normal (a copy of the game's speed file, not kept). Always War and One City
Challenge bind the human only, who has no cities in these runs, so they test little.
Advanced Start: the game does not leave turn 0 on either map ("turn 0 does not end; active player
0"): the headless human never ends its advanced start. Not a hex matter; not played.
The one assert, `CvPlayer.cpp:12599` (an AI's gold would go below zero in `doGold`), also shows on
the square map in three scenarios below; it is the SDK's own and the game goes on with a strike.

### Scenarios (WorldBuilder saves outside mods): 38 of the base game, 4 of Beyond the Sword
Load and play 40 turns on both maps, hex on both builds, no crash (the files of the base game):
Africa, Earth, Earth18Civs, Earth1000AD, Earth_IceAge, East Asia, Eastern United States, Europe,
GreekWorld, Planet, South America, Battle, Battle of the Bobs, the twelve AllGrass maps, the four
a_Benchmark maps, a_EarthBenchmark, a_AnimationTest, a_CivSpecificUnits, a_DebugAllG,
a_DebugImprovements, a_Egypt, a_Genghis, a_RailroadChecker, a_RoadChecker; of Beyond the Sword:
Earth1000AD, Earth_IceAge, Europe (a_CivSpecificUnits there has the base file's name and was run
once). Totals are close in every pair (for example Earth18Civs 18 / 65 / 90 | 19 / 65 / 86).
Do not load, on either map: American Revolution, Battle for East Asia, Crusades, DesertWar,
WWIEurope: "the scenario needs its mod" (their civilizations and technologies are the mods').
Asserts on hex, each compared with the square twin on the assert build (`r8/asserts.txt`):
- no starting plot found (`CvPlayer.cpp:1221/1224`): AllGrass small, standard, tiny maps, the two
  checker maps, GreekWorld; the same on square (square also on AllGrass_Large_82x82).
- the gold assert: Battle of the Bobs, a_Genghis, GreekWorld on both maps; a_CivSpecificUnits on
  hex only.
- data asserts of the files themselves (a leader, a civic or a building not in the game): the
  same on both maps.
- square has one that hex has not: the river direction assert `CvPlot.cpp:4389` (GreekWorld,
  a_EarthBenchmark).
Nothing asserts on hex alone except the gold assert in one file.

### Events and espionage, forced through Python (`evesp.py`, Fractal seeds 7, 21, 3 after 220 turns)
Every trigger was fired for every player, and every espionage mission tried by every player in
and beside every foreign city, three of each carried out. No crash and no assert on either map.
- Triggers with plot conditions (59 in the data: a picked plot or a number of plots): fired 432
  of 1062 tries on square, 405 on hex; 45 and 43 of the 59 fired at least once. The others: 1122
  of 2484 on both.
- Missions possible, square | hex, of about 1540 tries: poison water 576 | 593, revolt 571 | 595,
  destroy building 599 | 586, destroy improvement 554 | 494 (the script looks at the six
  neighbours for an improved plot instead of eight), steal treasury 605 | 542, buy technology
  369 | 486, switch civic 429 | 355; mean costs within 5% except destroy production.
The games behind the two columns are different games, so this shows that the rules work, not a
rate.

### Coastal by corner (14 pairs, turn 300, `coast.py`)
| | square | hex |
|---|---|---|
| land plots that are coastal | 44.8% | 39.9% |
| cities that are coastal | 66.2% | 65.4% |
| harbours a game (per coastal city) | 26.5 (0.62) | 24.9 (0.58) |
| lighthouses a game (per coastal city) | 37.0 (0.86) | 36.9 (0.86) |
By map: Fractal 43.3 | 37.7% of land, 66.9 | 64.8% of cities; Continents 33.0 | 28.5 and 54.8 |
53.1; Archipelago 93.9 | 89.7 and 100 | 100. A ninth fewer land plots are coastal, but cities are
as often coastal: the AI's site value pays for the coast and finds it. No rule to change.

### The start normalizer (108 capitals a side: Fractal and Continents x 9 seeds, turn 3, `cap.py`)
The plots around the capital without its own: 20 on square, 18 on hex.
| | square | hex | per plot, square | per plot, hex |
|---|---|---|---|---|
| food | 30.4 | 27.6 | 1.52 | 1.53 (+1%) |
| hammers | 20.2 | 16.7 | 1.01 | 0.93 (-8%) |
| commerce | 9.4 | 8.7 | 0.47 | 0.48 (+3%) |
| bonuses | 4.37 | 4.34 | 0.219 | 0.241 (+10%) |
| hills | 4.08 | 3.35 | 0.204 | 0.186 (-9%) |
| water plots | 2.83 | 3.24 | 0.14 | 0.18 |
A hex capital has the same number of bonuses in fewer plots, level food a plot, and fewer hammers
a plot: hills are 3.35 against 4.08 where the share of plots would give 3.67. In all a hex
capital starts with 9% less food and 17% fewer hammers in its radius than a square one. Not
corrected: `HEX_GROWTH_PERCENT` 90 already brings population and production level over the game.
