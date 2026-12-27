# Hex Map

A mod for OpenCiv4 that plays Civilization IV: Beyond the Sword on a map of hexes instead of
squares. Everything else is the game you know: the same units, buildings, technologies, leaders,
map scripts and scenarios.

It needs OpenCiv4 with hex map support. The original game does not know the `HEX_MAP` switch and
plays the mod as a square map.

## What changes

- **Six neighbours.** Every plot touches six others: east, west, north-east, north-west,
  south-east and south-west. There is no step straight north or south, and no diagonal step, so
  every step is the same length.
- **Moving by keys.** Numpad 4 and 6 go west and east, 7 and 9 north-west and north-east, 1 and 3
  south-west and south-east. 8 and 2 do nothing.
- **Distances and ranges** are counted in steps. A range of 2 reaches the 18 plots within two
  steps, and so on. This holds for sight, air range, paradrops, culture borders and everything
  else the game measures in plots.
- **Cities work 19 plots**: the city's own plot and the two rings around it (6 and 12 plots),
  where the square map has 21.
- **Cities grow on 90% of the food** the square map asks for. With two plots fewer to work, a city
  would otherwise end up about a tenth smaller; with this, population and production are level
  with the square game.
- **Scouts and Explorers move one plot more and see one plot further** (a Scout has 3 moves and
  sees 2 plots). A step on hexes uncovers fewer new plots than a diagonal step on squares, and
  with this the map is explored as quickly as before.
- **A nuke strikes seven plots**: its target and the six plots around it (nine on the square map).
- **Rivers run along the sides of the hexes.** A river a map script or a scenario laid for squares
  is joined up where it would otherwise break off.
- **A map that wraps north to south needs an even number of rows.** With an odd number that wrap
  is switched off.

## What stays

- The save format. Saves are the game's own; nothing is added to them.
- All rules that are not about the shape of the map.
- Multiplayer: every player needs the mod.

## The Civilopedia

The pages on Cities and on Nukes are written anew for the hex map (in English, French, German,
Italian and Spanish). Other pages may still say "square" where a plot is meant.

## Switches

`Assets/XML/GlobalDefinesAlt.xml`:

| Define | Value | Meaning |
|---|---|---|
| `HEX_MAP` | 1 | the map is a hex grid |
| `HEX_EXPLORER_MOVES` | 1 | extra moves for units whose job is exploring |
| `HEX_EXPLORER_SIGHT` | 1 | extra sight for the same units |
| `HEX_GROWTH_PERCENT` | 90 | food a city needs to grow, in percent of the usual |

A define that is missing counts as off.
