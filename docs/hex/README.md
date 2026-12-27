# The hex map

A hex grid for the main map, switched on by the mod in `docs/hex/HexMap` (`HEX_MAP = 1`). Without the
mod the game is the square game, unchanged.

- Engine: this branch (`hex/main`).
- Game core: branch `hex/gamecore` of `MortenLyhr/openciv4-dll`; this branch's `gamecore`
  submodule points there.
- Mod: `docs/hex/HexMap` (XML switch and rule defines, Civilopedia texts). Copy it to the game's
  `Mods` folder and start the game with it.
- `PLAN.md`: the design and its decisions. `survey-*.md`: what had to change. `notes-*.md`: the
  work log of the three parts (rules, drawing, interface), with what was checked and what is open.

The small part that stands on upstream master alone is the draft PR bssth/openciv4#325
(branch `feat/hex-grid-foundation`).
