**An unofficial build** of [OpenCiv4](https://github.com/bssth/openciv4), made by this repository's
release workflow from commit {COMMIT}. It is temporary: it comes down once the official repository
publishes builds for these systems. Report problems with it at https://github.com/{REPO}/issues,
not upstream.

**New in beta.22.** The AdvCiv mod, Advanced Start, and a first turn for everyone in network games.

- **AdvCiv 1.13** (Advanced Civ) installs from the Mods page. AdvCiv is by f1rpo, who has no objection to this; its
  manual covers the work it builds on. We are not its author, and this is not an official version. OpenCiv4 downloads
  the mod's files from f1rpo's own repository (about 22 MB), and a 64-bit rules file from
  https://github.com/MortenLyhr/AdvCiv-x64 (up to 5 MB). Say yes when OpenCiv4 asks whether the mod may write its
  files: its settings are kept there. Settings you made in the original game's AdvCiv are not taken over. Saves from the original
  game's AdvCiv have not been tried.
- **Advanced Start works.** With that option in a custom game you now get the original's buying screen: cities,
  population, culture, buildings, units, roads, improvements, sight and technologies for your points. The left button
  buys, the right button takes back. Automate lets the game choose, and Begin! starts the game. Before, the whole World
  Builder opened, with no way to buy anything.
- **Network games: everyone plays the first turn.** Only the host did, so the friends and the computer players could found
  their cities a turn later. The same goes for a single player's game that you host later on. Everyone in a network
  game needs this same beta.
- **BUG, and BUG + BULL, newly installed:** no more "BugConfig - failure parsing" in the first game, and the autolog and
  the reminders work.
- **Mods on Mac and Linux:** a mod's own look for buttons and windows is found. It was missing, and buttons showed letters.
- **The game's own scenario maps start:** 37 of the 42; the other five say which mod they need. All but one of them
  crashed before. The menu does not list them yet: start OpenCiv4 with `--map` and the file.
- Two functions that the game's scripts and some mods ask for were missing, and gave errors.

**New in beta.21.** Blue Marble, switched on and off while you play, and fixes from players' reports.

- **Blue Marble 4.50** installs from the Mods page. Options then has a Blue Marble tab with a switch for each part:
  ground and sea; rivers and oases; trees, farms, resources and railroads; clouds; backgrounds; leaders; mouse pointer;
  fonts and colours. All are off at first, change during a game, and work with BUG and BULL too. They change pictures
  only, never the rules or a save. Blue Marble is ColdFever's (Kai Fiebach's) work. We are NOT its author or owner; it is offered here with
  ColdFever's blessing. The pictures are not in these packages: OpenCiv4 downloads them from
  https://github.com/MortenLyhr/blue-marble-civ4 when you ask (about 55 MB).
- **Events:** a greyed-out choice (too little gold, say) can no longer be chosen. It closed the event without its cost.
- **City screen on very wide screens** (32:9): all five rows of the city's plots are in sight. The top and bottom ones
  lay under the panels. This is our own choice; up to 21:9 the view is the original's.
- **Windows: questions and file windows open in front of the game.** They could open behind it, so that it seemed to
  hang.
- The World Builder has its minimap again. It was missing since beta.15.
- **Closer to the original:** the city screen darkens the land the city cannot work. Land you have explored but do not
  see now is as dark as in the original, on the minimap too. It fades there, and back, instead of changing at once.
- A mod with only a 32-bit rules file (`CvGameCoreDLL.dll`), which OpenCiv4 cannot use, now says so in a window before it
  starts, and asks. It plays on the game's own rules, which its files were not made for. Before, only a line on the
  Load a Mod page said it.
- **Windows 10:** a player whose map was black sees it normally now, with beta.19's fix. If yours is still black, please
  tell us.

**New in beta.20.** Two fixes for BUG on Windows.

- **BUG's own saves work on Windows.** Beta 19 said they were made, but on Windows they were not: BUG said "Could not
  find Saves directory". They are off until you turn them on in BUG's options (Start Save, End Save, Exit Save). Then BUG saves when you exit,
  when the game ends, and at the start of a map you made again with Regenerate Map.
- **No more rows of "BugOptions - failed writing INI file".** They filled the first game with a copy of BUG, or BUG and
  BULL, that OpenCiv4 had not installed itself. The question "Play with it?" now also covers the folder where a mod
  keeps its settings, so they are saved from the first game on. You can close that folder on the Mods page; the mod then
  says once that it cannot save there.

**New in beta.19.**

- **Tailscale is no longer in the packages.** It is only for playing with friends over the internet. When you first use
  it, OpenCiv4 asks, and then downloads its helper (about 10 MB) from this release. It is used only if it is exactly
  the file this beta was made with. You need a free Tailscale account, as before; the Multiplayer page says so now.
  Playing alone, at home or over your own private network needs none of it.
- The Windows programs show their name, maker and version in their properties.
- Five old installer programs that came with Python are no longer in the packages; the game never used them. Windows
  Defender has stopped the Windows installer for a tester as `Wacatac.B!ml`, a guess by machine learning. We believe it
  is a false alarm, and do not know what it reacts to. Please do not turn Defender off; tell us if you see it.
- **BUG's own saves are made**, if its options ask for them (on Windows from beta.20). They were never written. BUG also no longer says it cannot find the saves' folder or `CivilizationIV.ini` when the original game has
  never run on this computer, or on a Mac.
- When you let a mod write its files, that counts from the next game you load or from the main menu. OpenCiv4 starts
  again once to do it, so you no longer have to quit first.
- Windows 10: a fix for the black map and the missing letters some players saw. We have no Windows 10 PC to try it on:
  please tell us if it helped. If the graphics card's driver refuses a frame, the log now says so.
- The globe view has stars round it, ice over its poles and the original's shape. Far out, the ground is one still
  picture, as in the original, and rivers end where they flow to.
- The globe gets darker towards its rim, as the original's, and the cities' bars show on it.
- The sun on the map's models is the original's: warmer, with a bluer shade.
- The World Builder's edit window can be made as small as the original's.
- The Great Wall's border no longer runs on off the map when a civilization's border goes all the way round the world.

**New in beta.18.** Fixes for playing together, found in bssth's review. Everyone in a network game needs this same beta.

- **Someone leaves while the game is still being loaded:** with three or more players the computer now takes over for
  them. The turn could wait for them forever.
- **The host leaves while you are still loading:** you are told, and the game goes on as after any lost host. You waited
  for good.
- **Saves are read more strictly**, with BUG above all: a save made to do harm could still start code through one of BUG's
  scripts. Only load saves from people you trust, as before.
- Two more kinds of broken orders from another player's game are refused; one of them could freeze everyone's game.
- Mods with their own rules library, such as A New Dawn 2 and Caveman2Cosmos: honest trades between players are no longer
  refused. Not tried with those mods.

**New in beta.17.** Autosaves, and a tester's second list of what differed from the original.

- **Autosaves:** OpenCiv4 deletes only the autosaves it wrote itself. The betas before this one could delete the original
  game's when they cleared old ones away, as both games share one folder. Autosaves of earlier betas are no longer
  cleared away by themselves: delete them when you like.
- The map is dragged with both mouse buttons held, as in the original. On a trackpad, or if you liked the left button
  alone: Options, OpenCiv4, "Drag the map with the left mouse button".
- No globe before Calendar or Stonehenge: until then the map stays flat, zoomed all the way out.
- The unit view of the world has the original's round unit pictures. They were tiny.
- What another civilization's city builds shows only when your spies can see into it.
- Ctrl+V no longer shows the whole map. Ctrl+B hides units and city bars, and no longer rivers. G a second time leaves
  go-to. Ctrl+Tab closes the Event Log too.
- Clicks on techs, civics, religions, the victory and info screens' tabs and a city's build list have the original's
  sounds.

**New in beta.16.** More from the same new player's list, and messages that got lost.

- A declaration of war that you are in shows at once, in red, also over popups, advisors and talks. It used to wait
  behind other messages, or never showed. Wars between others wait their turn, as in the original.
- With BUG, a city's alert (its borders will expand, say) no longer leaves a red "!" standing on the map.
- City bars are as wide as the original's. With BUG or BULL, whose bar is about a third wider, they were cut off. Growth
  and production fill the bar as they should, and the text has the original's size.
- **Cheat mode**, as the original has with `CheatCode = chipotle`: Options, OpenCiv4, at the bottom. Off until you choose
  it, and never in a network game. Ctrl+Z shows the whole map, Ctrl+D opens the Debug Menu, and Ctrl+U then opens the
  Unit Debug Menu, which plays a selected unit's animations. Boxes that belong to the original's own engine are grey.

**New in beta.15.** What a new player found different from the original in their first hour:

- Texts showed as `TXT_KEY_...` on a Windows set to Japanese, Chinese or Korean for programs without Unicode, with
  errors when the game started. Those five text files are read now.
- A city's name bar glows when the mouse is on it and pulses while the city is selected. Resting on it shows the
  city's growth, production and buildings. A click selects the city; with Ctrl all your cities on the continent, with
  Alt all of them, with Shift one more. A click elsewhere on the map lets them go.
- Selecting a unit with a click no longer moves the camera.
- Ctrl+I makes the interface small and Alt+I hides it. Ctrl+E opens the espionage screen and no longer turns the map.
  Ctrl+I and Ctrl+U used to hide improvements and units.
- In a talk with a leader Space chooses the highlighted answer, and the arrow keys no longer scroll the map.
- The log begins with the version and the system.

**New in beta.14: a fix for beta.13 on the Mac.** A save played with a mod (BUG + BULL, say) would not load from
the menu: "This save needs a mod that you did not allow." It happened where the saves folder is spelled
"beyond the sword" on the disk. Your mods were never gone, and nothing needs to be installed again.

**New in beta.13: an early multiplayer, and it needs testers.** Copies of the game have played each other on a
Mac and a Windows PC in one home, also through dropped and bad connections. Real people in different homes have not
played it yet. Please try a few turns with a friend and tell us how it went: see "Playing together" and "Reporting a
problem" below.

- **Multiplayer.** Host a new or saved game from the main menu, send your friends the address, and they join. 2 to
  8 players; Windows, Mac and Linux together; with BUG, BULL or both.
- **Friends over the internet without opening ports**, with Tailscale built in. Not tried with real accounts in two
  homes yet: this is what we most want to hear about.
- **Someone drops out:** the game waits with a countdown, and the others can vote to let the computer play for them.
  They come back from the menu and get their civilization back. **The host drops out:** another player's computer
  takes over. **The games no longer the same:** they are put right by themselves, without loading.
- A box with everyone's connection and who is waited for, a pause for everyone, a turn timer, and a save of every
  turn on every player's computer.
- **Every game runs locked in**, also when you play alone: the game can use its own files, draw and play sound, but
  has no way to your other files, other programs or the network. A small program outside it (`oc4start`) does that
  part and asks you. A mod is asked about once, and again when its files change. **On Linux this is not done yet:**
  the program says so and asks whether to go on.
- **Report a Problem** on the menu's Multiplayer page makes one zip of the logs for you to send. Started by a
  click, the game now keeps its last five logs by itself.

The rules and saves are as in beta.12, and so is BULL's code. Playing alone should be as before; if it is not, please
tell us. In a network game everyone needs the same beta.

**New in beta.12.**

- Fixed: beta.11 could crash while the other civilizations took their turns, if a message about a place on
  the map was showing. Single player and network games both. Earlier betas do not have this fault.
- Units with a promotion to choose: their glow lies on the ground, under the hammers, bread and coins. It
  used to wash them out to a bright blue.
- Zoomed out, the units keep their flags and health bars, and no longer stand with their arms out.
- Zoomed all the way out on a map without a globe, the world view has the original's drifting clouds, and
  hides units and borders. On a globe the clouds show too.
- A language chosen in the options shows at once, without starting OpenCiv4 again.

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

**Playing together.** Everyone needs this same beta (the main menu's corner shows it) and the same mod, if you
use one.

- **The host:** main menu → Multiplayer. Choose how many people play, how long to wait for someone who drops out, how
  many votes let the computer play for them sooner, and a time limit for turns if you want one. Then Host a New Game
  or Host a Saved Game, say yes when OpenCiv4 asks whether others may join, and send the others the address it shows.
- **The others:** main menu → Multiplayer, paste the address, Join.
- **In one home** it works as it is. Windows may ask whether OpenCiv4 may be reached: allow it for private networks.
- **Over the internet, with Tailscale:** each player needs a free [Tailscale](https://tailscale.com) account. Turn on
  "Friends over the Internet (Tailscale)" before you host. The first time, OpenCiv4 downloads a helper for it (about
  10 MB) from this release when you say yes, and each player signs in once in the browser. Then
  the host shares the game with the others, also once: on Tailscale's
  [Machines page](https://login.tailscale.com/admin/machines) find the one whose name begins with `civ4-`, choose
  Share, and send the link to your friends.
- **Over the internet, another way:** a private network you already use (the Tailscale app, ZeroTier and others)
  works as if you were in one home. Opening a port on your router (TCP 2056) works too, but then anybody can knock:
  we advise against it.
- It does not play together with the original game. The other players' computers know the whole map, as each runs
  the whole game: it is meant for friends.

**Reporting a problem.** Choose main menu → Multiplayer → **Report a Problem** after it happened, also for a
problem playing alone. It makes one zip and opens its folder. **Nothing is sent.** Attach the zip to
[an issue]({ISSUES}) and say what happened and what you expected, which beta (the main menu's corner), which
Windows, macOS or Linux, which graphics card, and whether the game is from Steam, GOG or disc. A picture helps. For a
shared game also: how many played, who hosted, how you were connected, and about which turn. In the zip are the
game's logs, what differed if the games were no longer the same, and your last multiplayer save. Your own folder's
name and the players' addresses are taken out of the texts, but the save has the players' names. An issue is
public: look through the zip first. If the menu does not come up at all, the logs are in `%APPDATA%\OpenCiv4\Logs`
(Windows), `~/Library/Application Support/OpenCiv4/Logs` (macOS) or `~/.config/OpenCiv4/Logs` (Linux). **It helps
just as much to hear that a shared game worked:** how many you were, which systems, how many turns.

You need Civilization IV: Beyond the Sword (3.19) installed: these builds carry no game files.

**Which file to download** (under Assets):

| System | Install (updates itself) | Or unpack and run |
| --- | --- | --- |
| Windows 10/11, 64-bit | `OpenCiv4-win-beta-Setup.exe` | `OpenCiv4-win-beta-Portable.zip` |
| macOS 13.3+, Apple Silicon | `OpenCiv4-osx-beta-Setup.pkg` | `OpenCiv4-osx-beta-Portable.zip` |
| Linux x86-64 (glibc 2.39+, Vulkan) | — | `OpenCiv4-linux-beta.AppImage` (make it executable) |

The other files (`.nupkg`, `releases.*.json`) are what installed copies update from, and `OpenCiv4-tailscale-*.zip` is
what OpenCiv4 fetches itself for friends over the internet: no need to download them.

**Not signed.** Windows SmartScreen warns ("More info", then "Run anyway"). macOS says it cannot
check the app: open it once with right-click → Open, or System Settings → Privacy & Security →
"Open Anyway". The Mac installer does not start the game: start it from Applications or
Launchpad.

**Finding the game.** It is found by itself on all three systems: a Steam install (its libraries,
the Windows files on macOS and Linux: see the guide), a GOG install (its registry key on Windows; on
macOS and Linux a copy unpacked with innoextract in ~/Games or ~/GOG Games), or the CD's registry key.
Otherwise start it with the game's folder, the one with `Assets`, `Warlords` and `Beyond the Sword`:

    /Applications/OpenCiv4.app/Contents/MacOS/oc4start --civ4 "<Beyond the Sword folder>" --menu
    ./OpenCiv4.AppImage --civ4 "<Beyond the Sword folder>" --menu

or set `OC4_CIV4_DIR` to it.

**What is in it.** OpenCiv4's master plus open pull requests that are not merged yet: those of
MortenLyhr, and #181, #159, #160, #162, #163, #196, #197, #53, #55 and #40 of others. The multiplayer stands on
bssth's base and on mickmik's work on top of it (vibecodeur33 is an author on part of that) (as on the
branch this was built from: https://github.com/{REPO}/tree/beta). Saves keep the original game's
format, and the original game's saves load in OpenCiv4 (not yet a map with signs on it). The
original game does not load OpenCiv4's saves: it checks a checksum OpenCiv4 cannot write. To move
a game from OpenCiv4 to the original, save it as a WorldBuilder save; the original loads those.

**Updates.** An installed copy's main menu says when a newer release is out, with Update and Restart. On macOS the first update after the installer asks for an administrator's permission: the installer
puts the app there as the system's.

**Mods.** BUG 4.4 and BULL-x64 (its own release at https://github.com/MortenLyhr/BULL-x64, GPL-2.0, its source
at that link) install from the menu's "Load a Mod" page.
BUG itself is downloaded from its own site when you ask, not carried here.
Blue Marble's pictures are downloaded from https://github.com/MortenLyhr/blue-marble-civ4 when you ask.

**Known gaps.**
- Multiplayer: not played by real people in different homes, not with real Tailscale accounts, not on Linux, and not
  with more than four players for long.
- This beta's packages ran their tests and a 100-turn game on the Mac, but were not installed and played by hand.
  beta.13's Mac and Windows packages were.
- The new talk window was not tried on small screens.
- BULL-x64 has been played on macOS only.
- beta.2's macOS package needs macOS 27.2, whatever its notes say: take this one.
- Left out: the Custom Game layout (#161) and the PitBoss server draft (#29).

Version {VERSION}.
