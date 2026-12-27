# Hex map for OpenCiv4: the plan

*Written 2026-12-25 by the master session. The master keeps this page; worker sessions report into `docs/hex/notes-<name>.md`.*

**Goal (the user, 2026-12-25):** a working OpenCiv4 game whose main map is hexes instead of squares, while the rest of the game looks and feels like Civilization IV. Pathfinding and the UI must know the best routes and how to move; the AI and any other rule that depends on the grid must be tuned so the game is playable and fun.

## 1. Decisions

| # | Decision | Why |
|---|---|---|
| D1 | **A mod switches it on.** `mods-src/HexMap/Assets/XML/GlobalDefinesAlt.xml` sets `HEX_MAP = 1`. Both the game core and the host read that one define after the XML is loaded. Without the mod nothing changes: the 100-turn checksum of the square game must stay `513F4000`. | A save names its mod, so a hex save loads as hex with no new byte in the save. Multiplayer already compares a mod's XML. |
| D2 | **One game core, one host, a runtime switch.** No separate hex dylib. | The host has its own compiled copies of the core's inline helpers (`plotDirection`, `plotDistance`, ...), so a compile-time switch would need two hosts. The host may not call new exports either (BULL's and AdvCiv's cores lack them). |
| D3 | **Pointy-top hexes in the same W x H plot array, "odd-r" offset:** odd rows stand half a plot east, rows are 0.866 plot apart. Neighbours: E, W, NE, NW, SE, SW. `DIRECTION_NORTH` and `DIRECTION_SOUTH` exist in the enum but lead nowhere. | The map stays a rectangle that wraps east-west for any width, as Civ4's maps do. Map scripts keep working on the array. Geometry: `src/core/HexGrid.h` (host), `CvHexMap.h` (game core). |
| D4 | **The save format is untouched.** Arrays keep their sizes (8 directions, 21 city plots); unused slots stay empty. | The project's rule. |
| D5 | **A city works 19 plots** (itself + two rings), in the 21 slots; two slots are always empty. | The nearest hex shape to the fat cross of 21. |
| D6 | **Distance is hex distance everywhere**: `plotDistance` and `stepDistance` are the same number on hexes. Square range loops become hex disks because `plotXY` gives no plot outside the disk. | One change turns some hundreds of range loops in rules and AI into the right shape. |
| D7 | **Rivers stay on plot edges, three a plot** (E, SE, SW). The save has two flags a plot: W-of-river is the east edge; N-of-river is the two southern edges, and the river's stored flow direction says which of them (both, SE only, SW only). | No new save data; values stay valid `CardinalDirectionTypes`. Flow direction of a single slanted edge is rebuilt from its neighbours. To be confirmed by the core session against how the flags are used. |
| D8 | **North-south map wrap is refused on hex** unless the height is even; the spike does not draw it. | Odd-r only closes with an even number of rows. |
| D9 | **Work happens on `hex/*` branches in their own worktrees, based on play (`cf99f494`). Nothing goes onto the play branch, is pushed, or becomes a PR until the user says so.** | Play is what the user plays and betas are cut from. |
| D10 | Numpad: 4/6 = W/E, 7/9 = NW/NE, 1/3 = SW/SE, 8 and 2 do nothing. | No north or south neighbour. |

Open for the user (defaults above are used until told otherwise): city size 19 (or 37 with three rings), whether hex should later become a game option in Custom Game instead of a mod.

## 2. What has to change

Sizes: S = a day of one session, M = some days, L = the big ones. Sources: three read-only surveys of 2026-12-25 (game core, renderer, host/pathfinder/Python).

### 2.1 Game core (`gamecore/CvGameCoreDLL`, about 865 places name a grid helper)

| Area | What | Size |
|---|---|---|
| Switch | `CvHexMap.h`: the flag (one copy in each binary, set after XML load), neighbour steps, distance, city plot table. | S |
| Primitives | `plotDirection`, `plotCardinalDirection`, `plotXY` (disk filter), `plotDistance`, `stepDistance`, `directionXY`, `plotCity`, `plotCityXY`, `estimateDirection`, turn-left/right tables, opposite direction, `isCardinalDirection`, `cardinalDirectionToDirection`. Cardinal loops (4) must cover all 6 neighbours on hex. | M |
| Direct arithmetic | Every `x+1`, `GC.getPlotDirectionX()[d]`, `getCityPlotX()[i]` used without the helpers. | M |
| City plots | 19 of 21; ring order and priority tables; `CvCity`, `CvCityAI` (working plots, `AI_foundValue`), start normalization. | M |
| Rivers | Edge flags to 3 edges (D7); `isRiverCrossing`, `updateRiverCrossing`, `isRiverSide`, fresh water, irrigation; river generation (`doRiver`, `addRivers`) walking hex corners. | L |
| Line of sight | `changeAdjacentSight`, `canSeeDisplacementPlot`: rings and the "blocked by what lies between" rule on hex. | M |
| Pathfinding callbacks | `pathCost` (no straight-line bonus on hex), `pathValid` (the diagonal corner rules for ships and land go away), heuristics by hex distance, area finder with all 6 neighbours for water. | S |
| Areas, coast, lakes, plot groups, trade | Follow the primitives; check each loop. | S |
| Culture, borders, city radius, blockade, air range, nukes, collateral, flanking, paradrop, recon | Follow distance and `plotXY`; check each. | S-M |
| Units | Facing (6), move-in-direction missions, numpad. | S |
| Map generation in C++ | Bonuses, goodies, lakes, starts, `normalize*`: follow the primitives; rivers above. | M |
| AI | `CvUnitAI`, `CvPlayerAI`, `CvCityAI`: 200+ uses, nearly all through the primitives; code that indexes by direction or assumes 8 must be read one by one. | M |
| Python exposure | `Cy*` wrappers give hex answers; `plotDistance`, `plotDirection`, `plotCity`. | S |
| Save | No change; verify by a save, load, checksum round trip in hex. | S |

### 2.2 Host (`apps/oc4core`)

| Area | What | Size |
|---|---|---|
| Switch | Read `HEX_MAP` once after XML; `MapSnapshot::hex`. | S |
| Path finder | `FAStar.cpp::createChildren`: 6 neighbours by row; `cardinalOnly` means all 6. Square order unchanged without the mod (checksum). | S |
| Keys | Numpad, Option+arrows, gamepad's eight sectors to six. | S |
| Points | Camera look-at, effects, sound places, battle midpoint: the core's points are on a square grid; convert in the host. | S |
| Founding border, own `plotDistance` copy, Great Wall trace | 7 hexes; hex distance; trace along hex sides. | S-M |
| Python screens of the game | WorldBuilder brush and river tool, dot map, events' 3x3 loops. | S (later) |

### 2.3 Renderer (`src/render`, mainly `MapView.cpp`, `MapWindow.cpp`)

| Area | What | Size |
|---|---|---|
| Mapping | One place for plot centre, plot at a point, corners, world size; about 35 inline `(x+0.5)*S` to replace; shaders' `world / plotSize`. | M |
| Picking | `plotAt`; minimap clicks. | S |
| Ground height, water, coast, fog | The blend between 4 plot centres becomes a blend between the 3 nearest hex centres, in C++ and in three shader copies. | L |
| Terrain textures | The original art is 16 masks round a 4-plot corner. On hex: plain tiles weighted by the 3 nearest centres, with noise at the seams. | L |
| Hills and peaks | 4-corner height tiles to a per-hex shape of the same heights. | M |
| Plot grid | Distance to the hex's sides. | S |
| Rivers | The corner models (4 arms at 90 degrees) do not fit; a ribbon along hex sides with the river texture, beds in the ground. | L |
| Roads, railroads, bridges | 6 neighbours; single-arm pieces turned to 60 degree steps first, better joints later. | M |
| Culture borders | From 4-plot corner tiles to a line along sides whose two plots have different owners. | L |
| Great Wall, overlay marks, hatched area borders, dot-map brackets, reticle | Hex outlines. | M |
| Forest, jungle, ice | Placed at 4-plot corners today; on hex one piece a plot, trees outside the hex cut. | M |
| Improvements, cities, harbours | Centre only; farm fields may spill over a corner; harbours look at 6 neighbours. | S-M |
| Units | Facing table (6 angles), targets and battles by world vectors. | S |
| Minimap | The per-plot overlay needs the half-plot shift; aspect from world size. | M |
| Globe, far ground, camera limits, city screen | Follow the world size. | S |

### 2.4 Gameplay to tune after the spike

- **City strength:** 19 plots against 21 (about 10% less land a city). Watch city size and growth; `MIN_CITY_RANGE` and the AI's city spacing.
- **Movement:** no diagonal moves. East-west distances are unchanged; a diagonal journey is up to a third longer in moves. Watch early expansion, barbarians, the AI's reach, naval speed.
- **Combat:** 6 sides to attack from instead of 8; collateral, flanking and stacks unchanged in rule.
- **Sight:** rings of 6, 12, 18 plots instead of 8, 16, 24.
- **Culture, blockade, air and nuke ranges:** hex disks are smaller than squares of the same radius (radius 2: 19 against 25; radius 5: 91 against 121).
- **Rivers:** more river sides a plot are possible; check the count of riverside plots and fresh water against square maps.
- **AI:** 100 and 300 turn games by itself, compared with square games of the same seed: cities founded, score, wars, units stuck, turns' time.
- **Map scripts:** Fractal, Continents, Pangaea, Terra, Archipelago first. Scripts that lay rivers by hand (Tectonics, Mirror, Great Plains, Oasis) come later.

## 3. Phases

| Phase | Result | Who |
|---|---|---|
| 0. Base | Worktree `src/oc4-hex` (`hex/main`), `HexGrid.h`, the mod folder, the lanes script. **Done.** | master |
| 1. Spike | Core: primitives, city plots, path, areas, simple rivers, sight. Host: path finder, keys. Renderer: positions, picking, 3-centre ground, grid, units, path line. A hex game plays 100 turns by itself and can be seen. | `hex-core`, `hex-render` in parallel |
| 2. Merge and look | Both on `hex/main`; pictures of a new game; clicks through real pixels; the path line; a list of what looks off. | master |
| 3. Whole | Rivers proper, borders, roads, forests, minimap, Great Wall, marks, hills, city screen. Core: the direct-arithmetic audit, map generation, AI read-through. | 3 to 4 sessions, one area of files each |
| 4. Tune | AI and rules against square games; Python screens; map scripts. | 1 to 2 sessions |
| 5. Look again | Picture rounds until nothing looks off; a real window on the PN50 (clicks, drag, city screen). | master + sessions |

## 4. How the work is shared

- **Master** (this session): the plan, the merges into `hex/main`, the lanes, the PN50, the final say on shared files.
- **One writer a set of files.** Each session has its own worktree and branch off `hex/main` and says which files it owns. A session that needs a change in another's file asks the master.
- **Lanes on the Mac** (24 GB, the user works on it): `tools/hex/lane.sh build <who> <command>` for builds (`ninja -j6`), `tools/hex/lane.sh game <who> <command>` for any game or picture run. One of each at a time. No real windows on the Mac; `--screenshot` or `--turns` only.
- **The PN50** runs real windows; ask the master for it.
- **Checks for every commit:** square game still `513F4000` (`tools/fix-check.sh`), hex game plays 100 turns twice with the same checksum, a hex save loads to the same checksum.
- **Clean room and save format** rules of `CLAUDE.md` hold. Hexes are our own design: nothing here needs the original's internals.

## 5. Risks

- Shader changes need the generated Metal and Vulkan files regenerated (`tools/shader-sync.sh`).
- The path finder's neighbour order decides ties; any change to the square order changes the square checksum.
- Mods with their own cores (BULL, AdvCiv) will not know hex; the hex mod uses the stock core only.
- Multiplayer: both sides need the same build and the mod; not tested in the spike.

## Decisions and corrections since this plan was written (state on 2026-12-25, evening)

Sources: the workers' notes (`notes-core.md`, `notes-render.md`, `notes-ui.md`), each with the
measurements; rules come from the SDK game core, drawing from the game's own art.

- **D6 corrected.** A cell (dx, dy) of a square loop does not lie at dx, dy on hex. `plotXY`
  maps square ring k onto hex ring k (`hexmap::xyStep`); a loop over -r..r visits the hex disk
  once. Never use dx, dy as a position.
- **The mod's corrections** (`mods-src/HexMap/Assets/XML/GlobalDefinesAlt.xml`, all read only
  on hex): `HEX_EXPLORER_SIGHT` 1 and `HEX_EXPLORER_MOVES` 1 (exploring was a quarter slower),
  `HEX_GROWTH_PERCENT` 90 (19 plots a city gave 10% less population and production). Four other
  city candidates stay in the code, switched off.
- **Counts scaled in the game core, behind `isHexMap()`**: culture strength and revolt strength
  8/6, forest growth 4/6, stolen radius plots 21/19, land target from 6 adjacent plots, feature
  health 21/19, air defenders, border danger 4/3, plot defenders, barbarians round a hut 8/6.
  The table of every counted rule, scaled or not, is in `notes-core.md` (Round 7).
- **Left as geometry**: blockade range 3, animal fights a fifth fewer, a nuke hits 7 plots,
  improvements 5-6% fewer, a ninth fewer coastal land plots, capitals start with fewer hammers.
- **Measured level with squares**: 14 pairs to turn 300 (cities, population, production, units,
  wars) and 40 pairs to the end (culture 21/21, space 17/16, diplomatic 1/1, domination 0/1,
  time 1/1).
- **Drawing**: the ground bends the plots' shapes; rivers lie in those bent beds; borders, the
  grid, the Great Wall and the window's marks all run on one line, the true sides bent a quarter
  (`hexSides`, `MapView::sidePoint`), fully only along a river's bank. A city is drawn at 0.87.
  The globe's size goes by the rows as if a plot apart.
- **Texts**: `mods-src/HexMap/Assets/XML/Text/HexMap_Text.xml` gives the nukes and cities
  Civilopedia pages anew in five languages; `mods-src/HexMap/README.md` says what the mod changes.
- **Lanes**: `build`, `game` and `turns` in `tools/hex/lane.sh`; the PN50 for real windows.
- **References**: square `513F4000`; hex with the mod `30373F00` (Fractal STANDARD seed 7,
  100 turns), the same on the Mac and on Windows.
- **Open**: advanced start is not played without a window; five scenarios need their mods;
  Vulkan never run; map build on a HUGE hex map about 60 ms slower than squares; all balance
  measures are AI against AI.
