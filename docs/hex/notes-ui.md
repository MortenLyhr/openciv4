# Hex map: what the player touches (hex-ui)

Branch `hex/ui`, worktree `~/Civ4-Native/src/oc4-hex-ui`, last commit `16b18eba`. Nothing pushed, nothing on the play checkout.
Kit: `~/Civ4-Native/testgames/shots/hex-ui/` (pictures and logs in `out/`). State: 2026-12-25.

## Commits

| Commit | What |
|---|---|
| `97eed4d6` | Tooling in `main.cpp`: `=[x,y]` in `--keys` (a plot's pixel), `` `N `` numpad digit, play-log lines for the way shown, the mouse's plot; `MapWindow::plotPixel` |
| `c187922d` | Hatched area borders, bracket marks and the Great Wall's trace on hexagons; founding border by directions |
| `8ce05b7d` | Plot under the cursor on the drawn land, the core's points among hexagons (`HexPoints.h`, test `hex_points`), minimap rows, WorldBuilder brush and river tool (`oc4wb.py`), outline gaps at inward corners closed |
| `16b18eba` | Territory music weights by the distance to the hexagons' middles |
| `7cfa027e`, `23e8c703` | Merges of `hex/main` (619f3d50, 879ad938) |

## Checks as run

- Without the mod: `tools/fix-check.sh ~/Civ4-Native/src/oc4-hex-ui build/Release 513F4000` on the tree of `8ce05b7d` and of `16b18eba`: build ok, 41 tests ok, checksum `513F4000`, no debug code, shaders in step. Not run for `97eed4d6` and `c187922d` by themselves.
- With the mod (kit scripts, all on the build of `8ce05b7d`; `1-play` and `7-wall` again on `16b18eba`):

| Script | Result | What it proves |
|---|---|---|
| `1-play.py` | 30 of 30 | Pixel clicks select units (even and odd rows); right button held shows the way; the warrior's way round the lake is 10 steps = the shortest (hex distance 8), turn numbers 1..10; the scout's way over hills and forest takes the least turns and it arrives then; numpad 4 6 7 9 1 3 step W E NW NE SW SE, 8 and 2 do nothing; B founds the city; turns end |
| `2-hover.py` | 26 of 26 | The mouse on each plot's middle and on 18 points in and round a hexagon gives the plot drawn there: even row, odd row, both sides of the east-west seam, top row, bottom row; middles beside a hill and a peak |
| `3-marks.py` | pictures | `out/3-script-hex.png` against `3-script-square.png`, `3-found-*`, `3-radius-*` |
| `4-city.py` | 9 of 9 | 19 city plots, all within two steps, rings of 6 and 12; double click opens the city screen; a click on a second-ring plot's pixel works it, a click on the city gives the governor back |
| `5-minimap.py` | 15 of 15 | DUEL, TINY, STANDARD: six clicks on the minimap put the camera where one map picture in the hex world's proportions says (within half a plot); a drag ends where it is let go |
| `6-globe.py` | pictures only | far zoom, far zoom over the seam, F11's view, culture layer |
| `7-wall.py` | 5 of 5 | The wall's chains go along hex sides, between own and not-own land, territory on the right, all 23 land sides of the test land walled; `out/7-wall.png` |
| `9-wb.py` | 7 of 7 | WorldBuilder: 3x3 brush paints 7 plots, 5x5 paints 19; the river tool lays a river on each of the six sides, the crossing seen from both plots, no other side touched |

## Pictures to look at

- `out/4-city-work.png` (hex) against `out/4-city-square.png`: the city screen, two full rings, the land outside darkened along hex sides, worked circles and yields on the plots.
- `out/3-script-hex.png` against `out/3-script-square.png`: hatched borders with stripes and rounded corners, six-corner brackets, dots.
- `out/7-wall.png`: the Great Wall along hex sides (rather close view).
- `out/9-wb-brush5.png`, `out/9-wb-river.png`: the 19-plot brush; a river ring round one plot.
- `out/5-minimap-STANDARD-crop.png`: the minimap, odd rows half a plot east, camera box.
- `out/6-culture-hex.png`: F11's view with the culture layer on hexagons. `out/6-far-seam-hex.png`: no seam at far zoom.

## Choices

- **Picking (hex only).** The plot under the cursor is where the cursor's ray meets the land as drawn (`MapWindow::surfaceAt`: hills, peaks, the water's level). On a flat plane the upper part of a hexagon behind raised land gave the plot behind it (5 of the 2-hover points). The square game keeps its picking.
- **Hatched borders.** The square `drawHatched` numbers (measured earlier from the original's `AreaBorder.dds`, 128 texels a plot: inset 2, corner radius 30, glow 6, stripes every 18.5; alphas 0.10 / 0.28 / 0.20 / 0.35 / 0.82) on hex outlines; stripes stay at 45 degrees across the whole area.
- **Great Wall.** Traced along the sides between the city's territory and other land of the city's area; corners handed to the renderer on the lattice written in `GreatWall.h`. Rebuilt from the game state; nothing stored (save format untouched).
- **The core's points.** `CvPlot::getPoint` is worked out on the square grid. `hexPlotUnits` (`apps/oc4core/HexPoints.h`) takes such a point to where it lies among the hexagons (between the four plot middles round it). Used for the camera's look, a battle's middle, effects and sounds. Source: the open game core's `CvMap::plotXToPointX` / `CvPlot::getPoint`.
- **WorldBuilder.** The game's `CvWorldBuilderScreen.py` (read in the game's Python data) paints a rectangle by x±i, y±j and sets river flags for the square's sides. `oc4wb.py` replaces six methods on the screen's instance when `isHexMap`; the game's file is not changed. Brush "NxN" on hex = the plots up to N/2 steps away (`plotDistance`). River tool on hex: click a plot to pick it, click a neighbour to lay the river on the side between them (again to nothing more; the picked plot stays picked, click it again to let go). It writes the hex game core's own encoding (`notes-core.md`: `isWOfRiver` the east side, `isNOfRiver` the southern sides with the WE direction telling which). So a host-side fix was possible.
- **Minimap.** Rows drawn 0.866 of a plot apart, odd rows half a plot east; clicks and the camera box use the same shape.

## Still off or not checked

- **Bent globe not seen.** `--look` at any distance gives the flat far view (alike on hex and square, the hex strip 0.866 as tall); the sphere needs the mouse wheel. `globeShape()` takes the world's height, so the hex globe is built from the lower world; whether it closes at the poles as on square has not been seen.
- **Minimap flashes and the advisors' minimaps** (code changed in `8ce05b7d` for hex rows) have not been seen in a picture; no test.
- **Gamepad reticle**: the code draws the hovered plot's six sides on hex (read in `MapWindow.cpp`); it cannot be tested offscreen and has not been seen.
- **City radius layer** in `3-radius-*`: the layer did not show on hex or on square in that scene (only the culture and founding borders); not looked into.
- **Go-to and route-to modes, signs, recon / airlift / nuke range marks**: no host code of their own was found with square arithmetic (ranges come from the game core as plot lists); no pictures were taken.
- **WorldBuilder's big brush outline**: with a 3x3 or 5x5 brush only one plot is outlined under the mouse, on square too (`out/9-wb-outline-hex.png`, `-square.png`); it paints all plots. Not a hex matter; not fixed.
- **Minimap camera box at the seam** shows only the part on one side, on square too (`out/6-far-seam-square-crop.png`).
- **Scripted games**: an unexpected popup is answered after 1.5 s with its first button; `land.py` queues research at the city's founding so the kit's turns go on.

## Needs a real window on the Windows PC

Mouse wheel into the globe; edge scrolling and dragging on hex; the gamepad reticle; hover feel over hills while the camera moves; the minimap's flashes; a WorldBuilder session by hand (brush sizes, river tool). Nothing of this was run there.

## Round 2: the real window on the Windows PC (PN50), 2026-12-25

Kit: `testgames/shots/hex-pn50/` (`hexpc.sh` send / build / test / turns / run, `scene.sh`, `steps/*.ps1`, `helpers.ps1`); the build lives in `D:\oc4-hex` on the PC (1.9 GB), nothing else there was touched except one added line in the shared kit's `job.ps1` (`if ($job.script) { & $job.script $job; exit }`, also in `D:\oc4-original\kit\job.ps1`). The game is started with `OC4_UNLOCKED=1` (no `oc4start.exe` there: Go is not installed). Pictures and films: `testgames/shots/hex-pn50/out/<scene>/`.

Checks as run (hex/ui `314561d7` = hex/main `bbb47168` + the commits below):
- Windows, MSVC: build ok (no errors), ctest 37 of 37. 100 turns Fractal STANDARD seed 7: square `513F4000`, hex `30373F00` on Windows and on the Mac (for `68266ede` earlier: hex `A5ECE000` on Windows and on the Mac).
- Mac: `fix-check.sh` all six points ok, `513F4000`, 41 tests.

Commits of this round: `183dfb50` (battle view's middle on hex; the camera's plot at the seam), `8333143c` (the globe's size by the rows of plots).

Seen in the D3D window with the mod:
- **Views** (`views/`, `fog/`, `city/`): near, middle, far, the grid (Ctrl+T) as hexagons, fog (`REVEAL=known`), the city screen by a double click, a worked plot changed by a click, the military advisor's minimap. Same as the Mac's offscreen pictures of those views (`hex-ui/out/cmp-*.png`).
- **Globe** (`globe-hex/`, `globe-square/`, `globe-hex-vs-square.png`): after `8333143c` and hex-render's `0c737740` the hex globe has the square globe's shape, closes at the poles, no streaks west of the seam, culture layer on hexagons. (The square globe shows a few streaks at its western limb in `globe-square/globe-north.png`; older than this work.)
- **Play** (`play/`): hover over even and odd rows, the right-button path line with turn numbers, edge scroll, both-button drag, minimap click and drag.
- **Go-to over turns** (`goto-hex/`, `goto-square/`, `road-hex/`, `road-square/`): right click and Enter keys; the warrior walks 10 turns round the lake on hex (8 on square); a chariot on a nine-plot road goes four plots at the click and the other four after one Enter, on hex and on square alike. In the walk scene the warrior stopped after 4 steps on hex and 2 on square: it had come next to a barbarian (the game's own rule, both modes).
- **A unit's flag while walking** (`goto-*/step.strip.png`): the flag goes with the group in both modes; no difference between hex and square was seen in the films.
- **Battles** (`walk/battle0..5.mp4`, `walk-square/`): six sides, the units face each other. The fight stands right of the view's middle on square too (more than on hex after `183dfb50`), so the rest is not a hex matter.
- **Boat, worker's road** (`walk/boat.mp4`, `road.mp4`, `sheet.png`).
- **City-radius layer** (`radius-hex/`, `radius-square/`): it did not show offscreen because `GRAPHICOPTION_CITY_RADIUS` is off in a fresh profile, on hex and square; with the option on it shows as a hatched outline along hex sides. Recon, air strike, rebase, air bomb and nuke modes: the range as a yellow outline along hex sides, the hovered plot a hexagon.
- **The red hatched area with a thick red edge round a selected settler** is the host's founding border (`main.cpp`, `AREA_BORDER_LAYER_FOUNDING_BORDER`): the plots a city founded there would claim, in the player's colour (Japan: red); seven hexagons on hex, nine squares on square.
- **WorldBuilder by hand** (`wb/`, `wb-square/`): 5x5 and 3x3 brushes paint 19 and 7 hexagons, the river tool rings a plot, reveal mode opens. The outline under the mouse is one plot whatever the brush, on square too.

Not seen or not settled: go-to mode (G), route-to mode (Alt+R) and a sign (Alt+S) by keys: the pictures (`walk/goto-mode.png`, `routeto-mode.png`, `sign.png`) do not show the mode or the sign (a civics popup stood open; not looked into). Minimap flashes: filmed (`city/advisor-flash.mp4`), the film not looked at. Arrow keys on the globe turned it about 1/0.866 faster on hex before `8333143c`; not measured again. The gamepad reticle.

## Round 3: the real window on the Windows PC, hex/main `72656d32d` (2026-12-25)

No code of mine changed in this round. Checks on `72656d32d` (hex/ui = hex/main): Mac `fix-check.sh` six points ok (`513F4000`, 41 tests), hex 100 turns `30373F00`; Windows build ok, ctest 37 of 37. Pictures: `testgames/shots/hex-pn50/out/<scene>/`.

- **New rivers, roads, borders on D3D** (`views/near-pc-over-mac.png`: the PC's window over the Mac's offscreen picture of the same view; `views/middle.png`, `far.png`; `sides/sheet.png`: a walled city, a river mouth, the Great Wall): they draw as on the Mac. Rivers lie in bent beds, the road meanders, the wall follows the border.
- **Marks on the true sides beside the bent borders** (`sides/middle-grid.png`, `near-marks.png`, `near-founding-grid.png`): the Ctrl+T grid is the one that reads wrong. The border (and the wall on it) cuts across the grid's zigzag as a smooth line, so grid hexagons lie half inside and half outside the red line and one cannot tell from the picture which plots are owned. The bracket marks (TARGET, DOT_TARGET) and a script's hatched outline stand a little off the border where they touch it, a quarter of a plot at most; not disturbing. The range outline was only seen far out, where no border is drawn. The founding border (seven crisp hexagons before founding, `play2-hex/centred.png`) turns into a rounded patch with no hexagon shape once the city stands (`play3-hex/named2.png`): the preview and the result do not look alike. Nothing changed, as asked.
- At the far zoom of `sides/far-grid.png` (wheel 10 notches out) neither the grid nor the culture border is drawn; at 6 notches both are (`city/grid-far.png`). Not looked into (square not compared).
- **Go-to mode (G)**: the mode shows (cursor, the way with turn rings under the mouse), the click sends the unit there along hexagons (`modes/`, `py.log`). **Route-to (Alt+R)** with a worker: the mode shows (green ring), the worker built the road on 9,12, 9,11, 10,11. In both the way shown (via 10,12) and the way taken (via 9,13 and 9,11) were two different ways of the same length: the interface's pathfinder and the group's own break the tie differently. The plain right-click go-to of round 2 walked exactly the way shown.
- **A sign (Alt+S)** does nothing, on square too: `playableControl` in `main.cpp` leaves `CONTROL_SIGN` (and ping) out, so the key finds no action. Not a hex matter; signs put by Python were seen in round 1.
- **Minimap flashes** (`city/advisor-flash.strip.png`): the military advisor's minimap blinks the unit's dot on the right plot. F4 and F8 have no minimap (`city/f4f8.png`).
- **Arrow keys on the globe** after `8333143c`: 6 s east passed 354 columns on hex and 347 on square (84 wide, about four turns round in both): the same speed now.
- **Six facings** (`facing/six-moving.png`, frames from `facing.mp4` in the middle of each step; `py.log`): stepping NE, SW, E, W, SE, NW the warriors run that way each time, and the game core's facing is the step's direction (1, 5, 2, 6, 3, 7). The flag stands at the goal plot while the men still run.
- **A played stretch by real clicks** (`play20-hex/`, `play20-square/`: `play.mp4`, `turn1..20.png`, `py.log`; steps `steps/play20.ps1`): a new game without any setup, Found City by its button, the name popup's OK, Worker chosen in the build popup, research chosen in its popup, the warrior (later the worker too) sent to a neighbour by a right click each turn, Enter. 20 rounds reached turn 15 in both modes (popups took some Enter keys). Each round the mouse went over all the unit's neighbours and the plot the game picked was written beside the plot meant.
  - Hex: 114 of 114 picks right (58 of them hills, coast or water), 17 of 19 clicks moved the unit to the hexagon meant; the two others were a click taken by the research popup arriving and a click onto water.
  - Square: 157 of 160 picks right, 15 of 20 clicks moved the unit; the three wrong picks and the five clicks without a move were all a popup arriving or water.
  - So no click picked a wrong hexagon near a hill or coast, and the help text named the hovered plot in the pictures looked at (`turn1.png`, `turn12.png`). What felt off is in both modes: while a popup or screen is up the mouse-over plot goes stale on the part of the map it covers, and Enter with the research popup up takes its first line ("the Big Picture", the Technology Advisor: `play20-hex-stuck/turn3.png`).
- Windows 100 turns on `72656d32d`: square `513F4000`, hex `30373F00`, as on the Mac.

Not seen in round 3: the range outline next to a culture border near; the far zoom's missing grid and border on square; the gamepad reticle; the hex play past turn 15.

## Round 4: the marks on the borders' line, picking by it, the shown way (2026-12-25)

hex/ui = hex/main `e73d50ac6` merged (`e7ee211c4`) plus three commits of mine:

- `9d63b179f` **The window's marks on the line the borders and the grid are drawn on** (`MapWindow.cpp`): the founding border and every hatched area border (`hexOutline`, `drawHatchedHex`), plain area borders (range outlines, the city-radius layer, a script's), filled plots, the bracket marks (`drawTarget`) and the gamepad's plot outline go through `MapView::sidePoint`, each side in three pieces so that it follows the bend. Squares: `sidePoint` returns the point itself.
- `1a74f6999` **A click picks the plot by the sides as they are drawn** (`MapWindow::plotByDrawnSides`): the cursor's ground point is taken back to the true grid (`sidePoint` undone by five passes) before `plotAt`. Measured offscreen with a test loop that is not in the code (points a tenth of a plot to each side of every drawn side of a 40x25 map, three per side): by the true grid 93 of 27000 fell in the plot beyond the drawn line, all at sides bent 0.1 plot or more (rivers; the most bent 0.236 plot), none on flat land; by the drawn line 3 of 27000.
- `959999533` **The shown way is searched anew each time** on hex (`main.cpp` `findPath`, `missionPath`: `bReuse` false with the mod). Cause, from reading `FAStar.cpp` (not changed): a reused search for a new goal keeps its closed plots and their parents, so of two ways of the same length the one shown depended on where the cursor had been; the group walks by a fresh search each step (`CvSelectionGroup::generatePath`, `bReuse` false). Squares keep the reused search.

Checks on `e7ee211c4`: Windows MSVC build ok, ctest 37 of 37, 100 turns square `513F4000`, hex `30373F00`. Mac: fix-check and hex checksum, see the report (run on `959999533` before the merge: six points ok, `513F4000`, hex `30373F00`).

Seen on the PC (D3D, `testgames/shots/hex-pn50/out/`):

- `r4/near-grid.png`, `near-marks-grid.png`, `wall-near-grid.png`, `wall-middle-grid.png`: border, grid, Great Wall and the marks lie on one line.
- `r4/founding-before(-grid).png`, `founding-after(-grid).png`: a settler's founding border round seven plots, then the city put there by script (`initCity`): the border lies where the founding border lay; the border's outer corners are rounder than the founding border's.
- `r4/range-near(-grid).png`, `range-edge-grid.png`: the recon range outline of a fighter runs along the grid's lines beside the border.
- `r4/river-hill-bridge(-grid,-close).png`: the river in a flat valley between hills, two bridges at the river; `short-river.png`: a one-plot river ending in points; `river-mouth.png`.
- `far-hex/n04..n14.png`, `far-square/`: grid and border are drawn to 9 wheel notches out and not at 10 in both modes (the far view with the clouds): not a hex matter, nothing changed.
- `ways/` (`oc4.log` "the way shown", `py.log`): go-to mode with the cursor led over other plots first; 9,12 to 17,12 walked six steps and 14,10 back to 9,12 six steps, every step on the way shown.
- `play20-hex/`: to turn 20 by real clicks: 191 of 191 picks right, 28 of 32 right clicks moved the unit to the hexagon meant; one of the four was water, in the other three rounds the Enter key did not end the turn either and the next round answered a research popup (no picture of that moment was looked at).

Kit added: `hex-pn50/r4pc.py`, `steps/r4.ps1`, `far.ps1`, `ways.ps1`; `hex-ui/r4.py`. A script's `pushMission(..., None, None)` crashes the game (the binding takes the plot and unit pointers as they are, as the SDK's `CySelectionGroup::pushMission` does): a test's mistake, `initCity` used instead.

Not seen: the city-radius layer with the graphic option on; the gamepad's plot outline on a pad; route-to mode's shown way against the walked one after `959999533` (go-to mode only); the shown way on square (unchanged code).
