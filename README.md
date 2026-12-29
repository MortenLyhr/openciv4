This is MortenLyhr's unofficial fork of OpenCiv4, which runs openciv4.org. The official project is https://github.com/bssth/openciv4.

# OpenCiv4

[![build](https://github.com/bssth/openciv4/actions/workflows/build.yml/badge.svg)](https://github.com/bssth/openciv4/actions/workflows/build.yml)
[![Status](https://img.shields.io/badge/status-alpha-orange)]()
![MIU](https://img.shields.io/badge/made_in-Ukraine-ffd700?labelColor=0057b7)

An experimental, clean-room, 64-bit engine for *Sid Meier's Civilization IV: Beyond the Sword*
that runs on the original game's assets. Nothing from the game is included in this
repository: you need your own installed copy (3.19, Steam, GOG or disc). It is written without
looking inside the original's executables, from the SDK, the game's own data files and what the
running game shows; see [Clean room](CONTRIBUTING.md#clean-room).

The game's own game core (`CvGameCoreDLL`, from the SDK Firaxis released, rebuilt as 64-bit)
and its Python scripts run as they are; openciv4 does the rest: the map, the interface, the
leaders, sound and music. Mods run too, including mods with a game core of their own once it
is rebuilt for x64.

[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/V7V51ZQ1RH)

Discussion: [CivFanatics thread](https://forums.civfanatics.com/threads/openciv4-clean-room-x64-engine-reimplementation.705223/).

[Headless Linux setup and validation](docs/linux-headless.md) provides a dependency
bootstrap, a Clang/Ninja preset and asset-free CI checks alongside the Linux runtime work.

## Playing

Download the zip of the latest [release](https://github.com/bssth/openciv4/releases), unpack it
anywhere and start `Play Beyond the Sword.bat`; `README.txt` inside says the rest. Windows 10
or 11, 64-bit, with a Direct3D 12 graphics card.

**In the browser** (experimental): [bssth.github.io/openciv4](https://bssth.github.io/openciv4/),
in a recent Chrome or Edge on a computer. The page asks for the folder the game is installed in and
copies what it needs of it (about 2.5 GB, with the movies) into the browser's storage, once; nothing is sent anywhere. Saved games
stay in the browser too: clearing the site's data removes them. No mods or multiplayer there yet.

Packages for Windows, macOS and Linux that update themselves (`oc4core --update`) are made by
`.github/workflows/release.yml` with [Velopack](https://velopack.io): see
[tools/package/README.md](tools/package/README.md).

**Every game is locked in.** A game in a window is started by `oc4start` (`apps/oc4start`), beside the
engine: the game reads its own files and Beyond the Sword's, writes its saves and settings, and has no
network and no way to start programs, so that a harmful mod, save or player cannot reach the rest of the
computer. What it needs beyond that, `oc4start` asks the player for. `oc4core` started by itself hands
over to it. On Linux there is no lock yet, and `oc4start` says so.

**Mods.** `Play Mod.bat` takes a mod's folder (drop it onto the file). Mods that change only
XML, Python and art run on the vanilla game core. A mod with a game core of its own runs when
its `Assets` folder has the 64-bit build, `CvGameCoreDLL-x64.dll`, next to the 32-bit
`CvGameCoreDLL.dll` the original game loads: one copy of the mod serves both games. How to
port a mod's game core: [openciv4-dll/docs/PORTING.md](https://github.com/bssth/openciv4-dll/blob/main/docs/PORTING.md).
On macOS and Linux the same rule holds for `libCvGameCoreDLL-arm64.dylib` / `libCvGameCoreDLL-x64.so`:
the engine starts again with the mod's `Assets` first in the library path.

In multiplayer everyone needs the same version of the mod: its game core, scripts and XML are compared as a
player joins, and one with another copy is told what differs. A game core differs from system to system, so a
mod says which version it is in `Assets/CvGameCoreDLL.mark`; `tools/core-mark.cmake` writes it as a core is
packed, and mods from the list get it as they are installed.

Mods live in OpenCiv4's own folder, `Documents/My Games/openciv4/Mods`, next to its saves; it never
writes into the game's own `Mods` folder. The menu's **Load a Mod** page lists every mod folder
there and in the game's `Mods` folder (a folder put there is listed at once), and starts the one
chosen for that run only: OpenCiv4 starts without a mod unless given `--mod <name or folder>`.
A mod with only the original's 32-bit `CvGameCoreDLL.dll` is marked: it plays on the game's own core.
The page shows where each mod is from, whether its files are still the ones the player allowed, and
what it may do.

Mods are installed by OpenCiv4's starter (`apps/oc4start`), which starts the game locked in; a game
started without it only lists and loads them. The page's **Install a Mod** has two ways:

- **Download and Install**, from a list (`apps/oc4core/mods.ini`, or a `mods.ini` beside the
  program): BUG 4.4 from its official download, BULL-x64 (BULL's 64-bit game core, alone) from
  release builds, and BUG + BULL, made from those two. Each download must match the SHA-256 the
  list gives.
- **Choose a Zip File:** a mod's zip from anywhere, unpacked into that folder.

## What works

* **Playing a game**, new or loaded (saves of the original game load too): the game's own
  interface (`CvMainInterface.py` and the mod's screens, drawn with the game's interface
  theme), the advisors and the Civilopedia, the city screen, diplomacy with the leaders, the
  game's popups, hotkeys, sounds and music, movies (FFmpeg), autosaves.
* **The map** read through the DLL's exports as the original engine reads it: terrain blended
  from the terrain art, rivers, roads, features, improvements and resources, cities laid out
  by the city LSystem with their walls and wonders, units with their formations and
  animations, combat, borders, fog of war, city bars and unit flags.
* **AI autoplay**, headless or watched, deterministic per seed; saves in the original format
  that continue exactly as if never stopped.
* **Mods**: Rise of Mankind: A New Dawn 2 and Chronicles of Mankind play with their own
  game cores ported to x64. BUG 4.4 runs as it is; with BULL 1.2, its game core, ported
  ([BULL-x64](https://github.com/MortenLyhr/BULL-x64), so far built and played on macOS only).
* **Multiplayer** over the network (`--host`, `--join`), early.

Not yet: the original's main menu (a simpler one stands in), the minimap's modes, the globe
view, some animations.

## Building (Windows, x64)

Visual Studio 2022 or 2026 with **Desktop development with C++** (CMake and Ninja come with
it). The game core is the `gamecore` submodule
([openciv4-dll](https://github.com/bssth/openciv4-dll)): clone with `git clone --recursive`, or
run `git submodule update --init`.

Third-party packages go under `external\` (not committed; `.github/workflows/build.yml`
fetches the same ones):

| Package | Folder | Used for |
|---|---|---|
| Python 2.7.18 x64, extracted: `msiexec /a python-2.7.18.amd64.msi /qn TARGETDIR=%CD%\external\python27` | `python27` | the game's scripts |
| pybind11 2.9.2 (the last series for Python 2.7), source archive | `pybind11-2.9.2` | the game core's Python bindings |
| zlib 1.3.1, source archive | `zlib-1.3.1` | saves |
| SDL3 3.4.18, `SDL3-3.4.18.zip` | `SDL3-3.4.18` | window, input, sound, GPU |
| `dr_mp3.h` from mackron/dr_libs | `dr_libs` | music |
| optional: FreeType 2.13.3, source archive | `freetype-2.13.3` | text off Windows (on Windows its test only) |
| optional: FFmpeg 8.1 LGPL shared build (BtbN's `ffmpeg-n8.1-latest-win64-lgpl-shared-8.1.zip`) | `ffmpeg-8.1` | movies; without it the wonders show their model |

Other locations: `-DOC4_PYTHON27_DIR=...`, `-DOC4_PYBIND11_DIR=...`, `-DOC4_ZLIB_DIR=...`,
`-DOC4_SDL3_DIR=...`, `-DOC4_DR_LIBS_DIR=...`, `-DOC4_FREETYPE_DIR=...`, `-DOC4_FFMPEG_DIR=...`.

```bat
build.cmd release
ctest --test-dir build\Release
```

Binaries end up in `build\Release\bin`; `tools\make-demo.ps1 -Mod vanilla` packs them into a
zip as the releases are. In Visual Studio open the repository folder (it uses
`CMakePresets.json`), or `generate-sln.cmd` writes a solution into `build\vs2026`.

Mods' game cores ported to x64 are built along when their sources are there
(`-DOC4_AND2_SOURCE_DIR=...`, `-DOC4_COM_SOURCE_DIR=...`), into `build\Release\mods\<name>`.

Profile-guided optimisation of the game core (optional, about 20 minutes, needs the game):
`tools\pgo.cmd "<Civ4>"`, another 5-10% off late-game turns with identical game results.

## Building (macOS, Apple Silicon)

A native arm64 build (no Rosetta or Wine): the same engine and game core, built by Apple clang,
rendering through SDL3's Metal backend. Xcode or the Command Line Tools, and from Homebrew
`cmake ninja pyenv go`, plus `ffmpeg` for movies (optional).

* Python 2.7.18 as a shared library (there is no Homebrew formula):
  `PYTHON_CONFIGURE_OPTS=--enable-shared pyenv install 2.7.18`.
* Under `external/`, as on Windows: pybind11 2.9.2, zlib 1.3.1, SDL3 3.4.18 (source), dr_libs,
  FreeType 2.13.3 (the text off Windows: required here), and DirectXMath (microsoft/DirectXMath,
  header only; part of the Windows SDK on Windows) in `DirectXMath`.

```sh
cmake -S . -B build/macos -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DOC4_PYTHON27_DIR=$HOME/.pyenv/versions/2.7.18 -DOC4_FFMPEG_DIR=$(brew --prefix ffmpeg)
cmake --build build/macos
ctest --test-dir build/macos
build/macos/bin/oc4core --civ4 "<Civ4>" --menu
```

`<Civ4>` is a Beyond the Sword install's root (copied from a Windows install or the GOG
or Steam download). Saves and settings go to `~/Documents/My Games` as on Windows
(`OC4_DOCUMENTS=<folder>` puts them elsewhere). The shaders' Metal versions are generated from
the HLSL and checked in (`src/render/MslShaders.inc`); after changing a shader, run
`python3 tools/shaders/gen_msl.py` (needs `glslang` and `spirv-cross` from Homebrew). CI runs
it, `gen_spirv.py` and `gen_wgsl.py` with `--check`, which fails when a checked-in file is out
of date.

The macOS game core plays the same games as the Windows x64 one: AI games from the same seed
give the same sync checksums turn by turn.

## Building (Linux, x86-64)

A native build with clang, rendering through SDL3's Vulkan backend (the SPIR-V shaders, so
`-DOC4_SPIRV_SHADERS=ON`). Built and played on Arch Linux with Mesa's Intel driver.
`cmake ninja clang go`, a Vulkan driver, the X11 or Wayland development files SDL3 builds against,
and OpenSSL (libcrypto: the saves' MD5). The game core's flags are clang's, so use clang.

* Python 2.7.18 as a shared library (distributions no longer ship it): from python.org's
  sources, `./configure --enable-shared --enable-unicode=ucs4 --prefix=<prefix>` (`ucs4`:
  `wchar_t` is 32 bits here), `make`, `make install`.
* Under `external/`, as on macOS: pybind11 2.9.2, zlib 1.3.1, SDL3 3.4.18 (source), dr_libs,
  FreeType 2.13.3 and DirectXMath.

```sh
CC=clang CXX=clang++ cmake -S . -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DOC4_SPIRV_SHADERS=ON -DOC4_PYTHON27_DIR=<prefix>
cmake --build build/linux
ctest --test-dir build/linux
build/linux/bin/oc4core --civ4 "<Civ4>" --menu
```

`<Civ4>` is a Beyond the Sword install's root; Steam's (the Windows version, installed for
Proton) is at `~/.local/share/Steam/steamapps/common/Sid Meier's Civilization IV Beyond the Sword`.
Files are found whatever case the game asks for them in. Saves and settings go to
`~/Documents/My Games` (`OC4_DOCUMENTS=<folder>` puts them elsewhere).

The Linux build plays the same games as the Windows x64 one: AI games from the same seed give
the same sync checksums turn by turn, and saves load on either.

Configure with `-DOC4_VULKAN_TEST=ON` to include the asset-free graphics smoke test. Run
`ctest --test-dir build/linux -R vulkan_smoke --output-on-failure` with a display and a
Vulkan driver. For a software-only run, use `xvfb-run -a` with Mesa lavapipe selected
through `VK_ICD_FILENAMES`. Install the Khronos validation layer to check Vulkan API usage
alongside the pixel checks.

## Building (WebAssembly)

The game for the browser, drawing through WebGPU, with [Emscripten](https://emscripten.org) 6.0.13
(its environment set: `source emsdk_env.sh`), CMake and Ninja. On Linux:

```sh
python3 tools/setup_linux.py --sources-only
tools/wasm/build-ffmpeg.sh external/ffmpeg-8.0 external/ffmpeg-wasm
emcmake cmake -S . -B build/wasm -G Ninja -DCMAKE_BUILD_TYPE=Release -DOC4_LTO=OFF \
  -DOC4_FFMPEG_DIR=$PWD/external/ffmpeg-wasm \
  -DOC4_CPYTHON27_SOURCE_DIR=$PWD/external/Python-2.7.18
cmake --build build/wasm --target openciv4
python3 tools/wasm/serve.py build/wasm/bin 8700
```

The FFmpeg lines are for the movies, and can be left out. The page is then
`http://localhost:8700/`. `.github/workflows/web.yml` builds it the
same way and puts master's on GitHub Pages. After changing a shader run
`python3 tools/shaders/gen_wgsl.py` (needs `glslang` and `naga`).

## Command line

`oc4core` hands a game in a window over to `oc4start`, which takes the same options. Building it needs Go
(`-DOC4_GO=<go>` when it is not in the path); `-DOC4_TAILSCALE=ON` adds the helper for playing with friends
over Tailscale (`apps/oc4link`), whose libraries Go fetches. `OC4_UNLOCKED=1` opens the window without it, for tests.

`<Civ4>` is the install folder with `Assets`, `Warlords` and `Beyond the Sword`; without
`--civ4` the engine finds it from the registry or Steam.

```bat
rem the menu: a new game or a saved one
oc4core.exe --menu

rem play a new game, or continue a save; a mod by its folder in Beyond the Sword\Mods or its full path
oc4core.exe --play --map Continents --size SMALL
oc4core.exe --play --load game.CivBeyondSwordSave --mod "Mods\My Mod"

rem the AI plays 100 turns, one line per turn with the sync checksum; save at turn 50
oc4core.exe --turns 100 --map Fractal --size STANDARD --seed 7 --save-at 50 --save game50.CivBeyondSwordSave

rem where the turns go
oc4core.exe --load game50.CivBeyondSwordSave --turns 10 --profile

rem watch the AI play (Space plays, N one turn), or render the map into a PNG
oc4core.exe --load game50.CivBeyondSwordSave --view
oc4core.exe --turns 50 --screenshot map.png --look 40,30,12 --view-size 1920x1080
```

The interface has a scale of its own: the Screen Resolution choice on the options' Graphics tab
(Auto follows the window's pixel density), or `--ui-scale PERCENT` for one run. The map keeps
all the window's pixels.

With a menu, a popup or a screen up, Tab (Shift+Tab back) starts choosing its controls with the
keys: then the arrow keys move between them instead of the map, and Return or Space uses the one
chosen (a ring marks it; moving the mouse ends it). Until then the arrows pan the map under it, as
in the original; in the main menu, with no map behind, they choose at once.

Ctrl+Shift+F shows the frame rate and the longest frame of the last half second (`--show-fps`
from the start).

W A S D can pan the map as the arrows do, an option that is off by default: "Pan the map with
W A S D" on the options' OpenCiv4 tab turns it on and off, and while it is on Ctrl+Shift+W turns it off
too (a note at the top says so; with the option off, Ctrl+Shift+W is the game's own); it is kept in profile.ini as `wasdPan`, and `--wasd-pan` turns it on for one run. Only
the letters pressed alone pan, so while it is on their own hotkeys (S Sentry, A Automate, W the
next unit, D destroy) need the unit's buttons; with Shift, Ctrl or Alt they are still the game's
(Ctrl+S saves, Shift+D is diplomacy), and with a menu, a popup or a screen up they are letters
there. The arrows are unchanged. The routing is `src/render/WasdPan.h`, tested by
`tests/wasd_pan_test.cpp`.

Idle turns can end by themselves, an option that is off by default. The game ends a turn alone
only when a unit moved in it (and "Wait at End of Turn" is off); with this on, a turn waiting at
"press Enter" also ends after 2 seconds, so with automated cities and workers the game keeps
going until something needs you. A popup, a talk, a screen or the city screen pauses it, and a
key or click while it waits keeps that turn; hot seat and by-email games never use it. Ctrl+Shift+E
turns it on and off (with a note at the top), and so does "End idle turns automatically" on the
options' OpenCiv4 tab; it is kept in profile.ini as `autoEndTurn`, and `--auto-end-turn` turns it on
for one run. `OC4_PLAY_LOG=1` prints "idle, ended by itself" for each such turn. Decisions: it is
in the engine (`apps/oc4core/AutoEndTurn.h`, called from the play loop), not the game core, so the
game's rules, AI and saves are untouched; it sends the same end-turn control as Enter. Tested by
`tests/auto_end_turn_test.cpp`.

The AI can play for you while you watch, in a single player game. Ctrl+Shift+X in your own turn asks
for how many turns (0: until you take over) and hands your civilization to the AI; it comes back at
the start of the turn after the last one, or at once with Ctrl+Shift+X again. With "AI" in the Custom
Game's first slot (`--slot 0=ai` with `--play`) every player is an AI and you watch from turn 0; such
a game starts paused. While you watch, the End Turn button (or Enter) plays one turn, and three round
buttons stand on its left: Pause, Play, and an eye that opens the window "Watching the AI". That one
plays as fast as it can (else a turn takes at least a second), shows the whole map, takes over, and has
"See the game as": the map, research, cities, advisors and scoreboard as that civilization's own player
sees them. What the buttons do is written over them as the watching begins, until the first turn. A double click on a city opens
its screen (what it builds, its Great People, its culture). All of it is read only: orders given
there go nowhere. The game waits while a city, an advisor or the game's menu is up; popups, movies and
pages the game would open by itself are left out. A save made meanwhile is an ordinary save of your
civilization in the original's format: that you were watching is not in it. If your civilization is
destroyed, the one you look at then takes its place. A victory ends the watching with the original's
last screens. The turns are counted in `apps/oc4core/Watch.h` (tested by `tests/watch_test.cpp`), the
player's slot and the view are `Utility::startWatching` and `viewAs`, the buttons and the
window are `apps/oc4core/python/oc4watch.py`.

The mouse at the window's edge scrolls the map, as in the original; "Scroll the map at the screen
edge" on the options' OpenCiv4 tab turns it off (on by default). It is kept in profile.ini as
`edgeScroll`, and `--no-edge-scroll` turns it off for one run (scripted runs with `--view-seconds`
never edge scroll). The rule is `src/render/EdgeScroll.h`, tested by `tests/edge_scroll_test.cpp`.

Your cities on the map open as in the original: a double click on the city or its name bar opens
its screen, one click on the bar selects the city (what it builds in the bottom panel), and one click
on its plot is any plot's (the units there). "Open a city with a single click" on the options'
OpenCiv4 tab opens the screen with one click instead (off by default; `cityOneClick` in profile.ini).
A double click is as forgiving as the original's: up to 500 ms between the presses (their own times,
not a frame's), a few points apart, and its second click counts on what the first was on; a click on
your own city (its plot, bar or a unit's figure in it) leaves the camera where it is, as the
original's, so the city stays under the mouse. The rule is `src/render/DoubleClick.h`, tested by
`tests/double_click_test.cpp`.

The player options (Options → Game: Wait at End of Turn, Quick Combat, …) are kept in the player's
profile, as the original keeps them in its own (`Profiles\<name>.pfl`): a choice is written at
once to the profile's file (`Profiles/<name>.ini` beside profile.ini, `player.N=`), and every game, new or loaded, starts with the profile's, which
the game core sends to the active player (a save's own options are overwritten, as in the original).
OpenCiv4's own options (W A S D, idle turns, edge scrolling, one click on a city) are on a tab of their own, OpenCiv4,
after the original's four. Tested by `tests/player_options_test.py`.

The globe view's colour layers (Culture, Trade, Religion) are drawn on the globe itself.

Tools for the game's files, in `build\Release\bin`:

* `nifview` browses the models and their animations (`--filter art/units/`), or renders one
  frame into a PNG (`--screenshot knight.png --anim strikea --time 0.3 art/units/knight/knight.nif`);
* `nifscan` (parse coverage of every model), `nifdump` (the blocks and scene graph of one),
  `animscan` (every animation bound and sampled), `themedump` (the interface theme's styles),
  `soundscan` (every sound decoded).

## Repository

| Folder | What |
|---|---|
| `src/core`, `src/nif`, `src/gfx`, `src/scene`, `src/anim` | FPK archives and asset lookup, NIF/KFM readers, DDS/TGA, the scene graph, animation |
| `src/render` | the renderer (SDL GPU), map view, interface theme, 2D overlay and text |
| `src/audio`, `src/media` | sound mixer, WAV/MP3; movies through FFmpeg |
| `apps/oc4core` | the engine: the SDK's engine interfaces, Python host, saves, the game's screens |
| `apps/nifview`, `tools` | the viewer and the tools above |
| `gamecore` | the x64 game core and the guide to porting a mod's ([openciv4-dll](https://github.com/bssth/openciv4-dll)) |

See [CONTRIBUTING.md](CONTRIBUTING.md) before sending a change.

## Legal

This is an independent fan project, not affiliated with Firaxis, 2K or Gamebase. It
implements file formats and interfaces from public documentation and the officially released
Civ4 SDK headers, and loads assets from the user's own installation.

openciv4 is under the MIT License ([LICENSE](LICENSE)). The game core in `gamecore` is the
Firaxis SDK's code under its own terms. The release packages carry Python 2.7 (PSF License),
FFmpeg (LGPL) and the Visual C++ runtime, with their licenses. The browser version carries Python 2.7
and FFmpeg 8.0 (LGPL 2.1, https://ffmpeg.org/releases/ffmpeg-8.0.tar.xz, built by
`tools/wasm/build-ffmpeg.sh`) too; its licenses are in the site's `licenses/`.
