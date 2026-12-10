# Hill shape: pictures and measurements (fix/hill-shape)

Everything here comes from the original game (plain BtS 3.19) running under Wine, and from its art files. No executable was opened or read.

## The test

`hs-setup` flattens the test map's ground field (x 75–95, y 76–84) to bare grassland and lays hill shapes on it, one flat plot apart:

| View | Shape | Plots |
|---|---|---|
| A, A2 | a lone hill | 76,83; 94,83 |
| B | two hills east–west | 78–79,83 |
| C | two hills north–south | 81,82–83 |
| D, E | two hills diagonal (NE, NW) | 83,82 + 84,83; 86,83 + 87,82 |
| F | 2×2 | 89–90, 82–83 |
| P | a lone peak | 92,83 |
| H | a row of five | 76–80, 79 |
| I | an L | 82–83,79 + 82,80 |
| K | a plus | around 86,79 |
| J | 3×3 | 89–91, 78–80 |
| Q | a peak beside a hill | 93,79 + 94,79 |

Each shape is seen at zoom 0.15 with the plot grid on (`sh-X-grid`) and off (`sh-X`), the whole field at the start zoom (`sh-field`), three shapes at zoom 0.1 (`sh-X-close-grid`), and the map's own hill fields (`nat-*`: grass/plains/desert hills, the mixed field, the field's edge).

## Measurements

- **Plot centres** (`CyPlot.getPoint().z`, `data/zlog-*.txt`, `CHECK` lines in `data/log-run1.txt`): flat 64, hill 93, peak 175, water 49.5.
- **Between the centres**: `CyCamera().JustLookAt(x, y, 0)`, then `GetLookAt` one or more game updates later. The look-at lies 30 units over the ground (a flat plot reads 94, getPoint 64). Probed every 1/16 plot (and every 1/64 on one short line) along lines through the lone hill A (158 points), the peak P (66), the 2×2 F (147) and A2 after it was flattened and laid again (66): `data/pr-*.out` (x, y in plots, look-at z, ok, updates waited).
- **First try, not usable** (`data/run1-invalid-probes/`): the same probes in one script call. The look-at doesn't move until a later game update, so every value is the camera's old look-at (94). Kept to show why the second method was needed.

## The art

The FPK archives hold `art/terrain/heightmap/hills/hill_NN_VV.tga` and `peaks/peak_NN_VV.tga` (NN 01–16, VV 01–04), `flats/flat1_1…7.tga`, `coasts/`, `coastblendmasks/`: 16×16, 8-bit, colour-mapped grey. In tile NN the corners that are high (230 hills, 237–254 peaks) are bits of NN: 1 top-left, 2 top-right, 4 bottom-right, 8 bottom-left; 15 and 16 both have all four. `flat1_N` are 62–66 around 64. `CIV4TerrainSettings.xml`: `fHillScale` 0.13, `fPeakScale` 0.44, `fZScale` 1, `iWaterHeight` 49.

## What fits

All 437 probed points match this model to the unit:

- one height every 1/16 plot, straight lines between them;
- a tile fills the square between four plot centres; its corner bits are the corners whose plot is a hill (for the hill tile) or a peak (for the peak tile): top-left = north-west;
- pixel column c lies c/16 plot east of the west centres; pixel row r (top first) lies (16 − r)/16 north of the south centres;
- height = the flat tile's pixel + floor(hill pixel × 0.13) + floor(peak pixel × 0.44); a peak plot has no hill tile;
- variant `_01` for every tile measured (the other variants fit worse, by 1–293 units summed); `hill_16` was not used (the 2×2's middle takes `hill_15`); the flat tile varies by plot (`flat1_2`, `_4`, `_5`, `_6` seen).

Scripts: `testgames/shots/hillshape/` (views, setup, probes) and `hillshape/analysis/` (FPK listing, TGA reader, `fit2.py`, `varsens.py`) in the notes.

## Attempts (all pictures kept)

| Folder | What | Result |
|---|---|---|
| `pairs-before/` | Wine \| OpenCiv4 master | round lumps, one a plot, unrelated to the original's pattern |
| `pairs-try1-sub8/` | tiles as measured, on master's mesh (8 quads a plot) | the right ridges and creases, but every other height is skipped, so the creases are soft |
| `pairs-try2-sub16/` | tiles as measured, 16 quads a plot (the fix) | the original's heights at every one of its points |
| `wine-only/` | Wine pictures with no OpenCiv4 pair: setup, probe and redo views | |

The camera in the pairs: at the same zoom OpenCiv4's shapes come out about 30% larger than Wine's, on master too (`pairs-before/sh-J-grid.jpg`). That is a camera difference, not part of this fix.
