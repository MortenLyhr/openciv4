**An unofficial build** of [OpenCiv4](https://github.com/bssth/openciv4), made by this repository's
release workflow from commit {COMMIT}. It is temporary: it comes down once the official repository
publishes builds for these systems. Report problems with it at https://github.com/{REPO}/issues,
not upstream.

**New since beta.11.** Please update: beta.11 can crash.

- Fixed: beta.11 could crash while the other civilizations took their turns, if a message about a place on
  the map was showing. Single player and network games both. Earlier betas do not have this fault.
- Units with a promotion to choose: their glow lies on the ground, under the hammers, bread and coins. It
  used to wash them out to a bright blue.
- Zoomed out, the units keep their flags and health bars, and no longer stand with their arms out.
- Zoomed all the way out on a map without a globe, the world view has the original's drifting clouds, and
  hides units and borders. On a globe the clouds show too.
- A language chosen in the options shows at once, without starting OpenCiv4 again.

The rules and saves are as in beta.11, and so is BULL's code. In a network game everyone needs the same beta.

**New in beta.11.**

- The game in your language: the Language list in the options (Game tab) works now, for English, French,
  German, Italian and Spanish. The new language shows the next time OpenCiv4 starts. Before, the list did
  nothing and the game was always in English. BUG and BULL have all five languages; another mod may lack
  some. OpenCiv4's own additions, such as the Mac keys tab, are in English only.
- A message's picture shows on the map where it happened, as in the original.
- The mouse wheel zooms by the original's steps. Page Up and Page Down zoom too.
- The ground up close is as smooth as in the original, and the shine on metals and gems turns.
- Smaller things: smokestacks smoke for as long as in the original, long pull-down lists show eight rows
  and scroll, and the Civilopedia's vine and offshore platform.

**New in beta.10.**

- Windows: a loaded game's map is built much faster, and the stop right after it is shorter. On our test PC
  a huge map at turn 320 took 1.5 s instead of 7.2.
- Installing a mod again keeps your settings: the advice to copy BUG's `UserSettings` folder first is no
  longer needed, once OpenCiv4 itself is updated. The menu's mod list says when an installed mod has an update.
- A mod's Python script that reads a city's build queue or a group's orders no longer crashes the game.
  The game's own scripts and BUG do not do this. BULL has the same fix: press Download and Install again
  in the menu's mod list.
- Gems, uranium and the nuclear explosion's cloud have the original's brighter colours.
- The ground, units and buildings are drawn about as soft as in the original; they were too sharp.
- The Civilopedia shows a unit type in your era's and people's own art, and its light on animals and
  units, its sea and coasts are closer to the original.

**New in beta.9.**

- BUG's scoreboard shows its icons again in a game started from the menu: open borders, trade,
  espionage, worst enemy and the others. They were missing in beta.7 and beta.8, and so was the icon
  beside the espionage rate.
- The Civilopedia's improvements are at work, resources look as they do when found, and coasts, torches and
  shadows are closer to the original.
- Smaller things as in the original: the minimap's camera box, unit buttons, windows' edges, open
  pull-down lists, and the help under the mouse in the options windows.
- BULL: a leader no longer demands your world map before maps can be traded (Paper). BULL 1.2 and the
  original game do. (A demand already waiting in a save still comes.) Updating OpenCiv4 does not update
  an installed BULL: choose BULL, or BUG + BULL, in the menu's mod list and press Download and Install again.

**New in beta.8.**

- The game no longer crashes when its window closes (seen on macOS). beta.7 did so after every game; with BUG's Info
  screen open on Top 5 cities, the betas before it did too.
- The Civilopedia's units, buildings and improvements stand in their landscapes, as in the original.
- Texts, the message box and edit boxes are as wide as in the original on a real Windows PC (earlier
  betas followed it under Wine). At an interface scale of 1, letters are drawn as sharp as there.
- Help boxes, tables and lists sit where the original has them; help for a trade item or in the World
  Builder opens a little further below the mouse.

**New in beta.7.** Mostly the screens and windows, compared with the original game:

- Choosing several cities in BUG's domestic advisor: a plain click chooses one, Ctrl adds or removes
  one, Shift takes the range. Shift used to empty the choice.
- Clicks that did too much or nothing: one click on the espionage advisor's "+" adds 1, not 2; the
  three small tabs by a city's build box work; the military advisor's lists stay after a click.
- The option windows, the World Builder's windows and the Event Log move by their title bar and
  resize by their edges and corner. BUG's option tabs are on one row with arrows.
- The talk with a leader and the trade table have the original's look, with the leader's religion
  and civics in the bar, and groups in the trade lists that fold.
- Advisors, the Civilopedia, popups and the options sit where the original has them, and texts are
  as wide as the original's.
- The minimap shows the land itself from above.
- A leader you meet while an advisor is open waits until you close it.

**New in beta.6.** A unit's shown route no longer goes round the plot the mouse was on just before.
The World Builder's edit window frames what a city or unit has. A burning city's embers drift. macOS:
a library that could stop the game on macOS 13 to 15 is gone (not tried on those systems: please
tell whether it starts there).

**New in beta.5.** The main menu's corner shows which version you have. macOS: the app no longer
writes files into itself, which broke its signature.

**New in beta.4.** Mostly effects and sound, compared with films of the original game:

- Guns, cannons, explosions and fireworks: their own colours, sizes and movement. Smokestacks smoke.
- Burning units and cities: flames in the smoke, and gone when their time is up.
- The nuclear explosion's stalk stands out of its dust. The light over a great person's birth has its
  beams.
- Sounds are as loud as the original's, also by distance and zoom.
- A unit's shadow follows the ground on a hill.
- Messages on the screen wait while a popup or a window is open, and show while the Event Log is open.

**Reporting a problem.** Say which beta (the main menu's corner), which Windows, macOS or Linux, which graphics
card, and whether the game is from Steam, GOG or disc. A picture helps. **A log:** The installed game writes no log by itself. Start it from a command
line like this, play until the problem shows, quit, then zip the `oc4logs` folder and attach it to
the issue with an autosave from just before (`Documents\My Games\Beyond the Sword\Saves\single\auto`,
or `Documents\My Games\openciv4\Saves\auto`):

- Windows (cmd): `mkdir "%USERPROFILE%\Desktop\oc4logs"`, then
  `"%LOCALAPPDATA%\OpenCiv4\current\oc4core.exe" --log-dir "%USERPROFILE%\Desktop\oc4logs" > "%USERPROFILE%\Desktop\oc4logs\openciv4.log" 2>&1`
  (portable zip: the `current\oc4core.exe` in its folder)
- macOS (Terminal): `mkdir -p ~/Desktop/oc4logs`, then
  `/Applications/OpenCiv4.app/Contents/MacOS/oc4core --log-dir ~/Desktop/oc4logs > ~/Desktop/oc4logs/openciv4.log 2>&1`
- Linux: `mkdir -p ~/oc4logs`, then
  `./OpenCiv4-linux-beta.AppImage --log-dir ~/oc4logs > ~/oc4logs/openciv4.log 2>&1`

You need Civilization IV: Beyond the Sword (3.19) installed: these builds carry no game files.

**Which file to download** (under Assets):

| System | Install (updates itself) | Or unpack and run |
| --- | --- | --- |
| Windows 10/11, 64-bit | `OpenCiv4-win-beta-Setup.exe` | `OpenCiv4-win-beta-Portable.zip` |
| macOS 13.3+, Apple Silicon | `OpenCiv4-osx-beta-Setup.pkg` | `OpenCiv4-osx-beta-Portable.zip` |
| Linux x86-64 (glibc 2.39+, Vulkan) | — | `OpenCiv4-linux-beta.AppImage` (make it executable) |

The other files (`.nupkg`, `releases.*.json`, `bull-x64-*.zip`) are what installed copies update
from: no need to download them.

**Not signed.** Windows SmartScreen warns ("More info", then "Run anyway"). macOS says it cannot
check the app: open it once with right-click → Open, or System Settings → Privacy & Security →
"Open Anyway". The Mac installer does not start the game: start it from Applications or
Launchpad.

**Finding the game.** It is found by itself on all three systems: a Steam install (its libraries,
the Windows files on macOS and Linux: see the guide), a GOG install (its registry key on Windows; on
macOS and Linux a copy unpacked with innoextract in ~/Games or ~/GOG Games), or the CD's registry key.
Otherwise start it with the game's folder, the one with `Assets`, `Warlords` and `Beyond the Sword`:

    /Applications/OpenCiv4.app/Contents/MacOS/oc4core --civ4 "<Beyond the Sword folder>" --menu
    ./OpenCiv4.AppImage --civ4 "<Beyond the Sword folder>" --menu

or set `OC4_CIV4_DIR` to it.

**What is in it.** OpenCiv4's master plus open pull requests that are not merged yet: those of
MortenLyhr, and #181, #159, #160, #162, #163, #196, #197, #53, #55 and #40 of others (as on the
branch this was built from: https://github.com/{REPO}/tree/beta). Saves keep the original game's
format, and the original game's saves load in OpenCiv4 (not yet a map with signs on it). The
original game does not load OpenCiv4's saves: it checks a checksum OpenCiv4 cannot write. To move
a game from OpenCiv4 to the original, save it as a WorldBuilder save; the original loads those.

**Updates.** An installed copy's main menu says when a newer release is out, with Update and Restart. (`oc4core --update` does the same from the command line.)
On macOS the first update after the installer asks for an administrator's permission: the installer
puts the app there as the system's.

**Mods.** BUG 4.4 and BULL-x64's game core (built here from https://github.com/MortenLyhr/BULL-x64,
GPL-2.0, its source at that link) install from the menu's "Load a Mod" page in builds that have it.
BUG itself is downloaded from its own site when you ask, not carried here.

**Known gaps.**
- Earlier betas were played on macOS (Apple Silicon) and Windows (from the zip, with Steam and GOG
  copies); beta.2 for Linux ran on a VM without a GPU, not played. On macOS the updates from beta.2 to
  beta.4, beta.5 and beta.6 were tried, and beta.5 was played on macOS 26.6.2 and 27.2. This release
  passed the tests; its packages were not played by hand before they came out.
- The new talk window was not tried on small screens.
- BULL-x64 has been played on macOS only.
- beta.2's macOS package needs macOS 27.2, whatever its notes say: take this one.
- Left out: the Custom Game layout (#161) and the PitBoss server draft (#29).

Version {VERSION}.
