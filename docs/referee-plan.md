# The referee: only the host knows the whole game

Plan and spike, 2026-12-27. Branch `spike/referee` (local, from `fork/trial/server` at `144b4d05c`).

## What works today, without the spike

A host without a seat works, for one player or more. It is an option in the menu ("Only a referee may host").

* Tried here: one player and a referee, two players and a referee, and the real lobby server with the real referee program. The referee hosted a new game in 2 seconds. Stopped and started again, it went on from the server's save.
* Not tried here: browser players with a referee. Another session did that on 2026-12-26.

What is missing:

* The referee keeps nothing secret. Every player's program plays the whole game itself with the same random numbers. So each player's memory, save and autosaves hold the whole map, all units and the coming dice. WorldBuilder is refused in multiplayer, but a player can save, open the save alone and look.
* Starting a referee means running a command line with Node, `oc4core.js` and the game's folder.
* The web page cannot start a new multiplayer game from an old save.

## The user's answers (2026-12-27)

* **What must stay secret:** everything a player can't see. What the game itself shows, such as scores, stays.
* **Waiting:** a short wait for the host's word is fine.
* **Saves:** players get none. If the referee is gone, the game waits for it or for another one.
* **Where it runs:** the referee should be just the engine. An ordinary player's computer may be one, but it comes and goes. People could host referees, maybe as Docker images.

## Three ways compared

| | A. The host sends each player only what they may know | B. Lockstep with stand-ins for what is hidden | C. Only the dice move to the host |
|---|---|---|---|
| Hides map, units, cities, gold, plans | yes | partly: every order still has to work out the same everywhere, so the stand-ins must be true enough to leak | no |
| Hides the dice | yes | only if they move too | yes |
| WorldBuilder and the player's save | show only what the player knows | show the stand-ins, and what they give away | show everything |
| Traffic | about 5 KB a turn and player on a small map, 50 KB on a huge one | small | small |
| Wait after an order | one trip to the host and back | one trip | one trip for each dice roll |
| Checksums and repairs | not needed: the players calculate nothing | break: the games differ on purpose | go on as now |
| Computer players' turns | only on the host | must run on the host, results sent | everywhere, waiting for dice |
| Mods with their own game core | need their own check of the layout | need changes in the game core | need changes in the game core |

**Recommended: A.** It is the only one that does what was asked. The spike shows that the riskiest part works.

## What the spike does

It is on when `OC4_REFEREE_HIDES=1` is set in every program of the game. Without it nothing changes.

* The host alone plays the game. After its frames it builds, for each player, the state that player may know (`apps/oc4core/PlayerView.cpp`). It starts from empty objects and adds only what is allowed, so something forgotten is missing, not leaked.
* The state has exactly the layout of the original's save. Nothing is added to the format.
* Land never seen is made up from the nearest known land.
* Only the changes are sent. The player's program takes them, draws, and sends orders. It never runs a turn itself.

### Proven

* **It plays.** All live runs were on this Mac, without windows, with scripted players:

  | Game | Turns in the run | Result |
  |---|---|---|
  | Small map, 1 player and referee | 22 | no crash, no lost link |
  | Small map, 2 players | 22 | the same |
  | Small map, 2 players, one frozen for 11 seconds | 19 | the link broke, the player came back and went on |
  | Huge map from turn 320, 3 players | 18 | no crash, no lost link |

* **Units move by the host's word.** Median time from order to shown: 65 ms on a small map, 105 to 166 ms on the huge one. All programs were on one computer, so a real network adds its own delay.
* **Nothing hidden gets out, as far as tested.** `tools/spike/secrets.sh` changes one kind of secret in the host's game and compares what the player is given, byte by byte. There are 16 kinds: dice, gold, research, plans, attitudes, espionage, damage, terrain, hills, roads, forts, culture, moved units, hidden resources, grown cities, new cities. Three players at turn 100: 47 of 48 checks were the same.
  The other one: a hidden railway joined two of the player's own trade networks. The player sees that in their cities in the original too. Three counter-tests change something the player does see, and the result changed every time.
* **WorldBuilder and saves.** At turn 22, WorldBuilder on the host's game shows both continents. On the player's copy it shows the known land and made-up land. The player's save held 0 cities, units, resources, roads or rivers on land they had not seen. The host's save held 4 cities and 18 units there.
* **Every view loads again**, 16 out of 16 (turns 7, 100 and 320), in OpenCiv4.

### Size and time

| | Small map, turn 100 | Huge map, turn 320 |
|---|---|---|
| Whole game, packed | 82 KB | 873 KB |
| One player's state, packed | 12 to 28 KB | 34 to 197 KB |
| Host's work for one player | 4 to 5 ms | 20 to 27 ms, and 5 ms packing |
| Player's work to take a change | 1 to 3 ms | 5 to 14 ms |
| Usual change / largest | 0.3 KB / 15 KB | 5 KB / 177 KB |

### Not proven

* Loading a player's save in the original game. It has the same layout, but was only opened in OpenCiv4.
* The browser version, the lobby server and a real network with hiding on.
* Mods with their own game core.
* A long game, war between people, trade, espionage, religion and votes in a hidden game.
* Whether it feels right to a person: nobody has played it by hand.

## Which game files a referee needs

**The rules, and nothing else.** That is 581 files, 38 MB: the XML, the Python scripts and the map scripts. A referee with only these played a live game to turn 20, with 106 to 120 MB of memory.

Without the rules files it can't play at all: every unit, building and cost is in them. They belong to the game, so OpenCiv4 can't hand them out, in a Docker image or otherwise. That leaves two ways:

1. **The referee's owner points it at their own copy of the game.** Simple, and nothing is copied to others. For a mod they need the mod too.
2. **A player's page sends the rules when the game starts.** Then the image needs nothing. But game files go to a stranger's computer. An earlier version of the server took the rules like this, and that was removed.

Recommended: the first.

**Who runs it matters more than where.** Whoever runs the referee can see the whole game. So a player's own computer must not be the referee of a game that player is in. It can be the referee of other people's games.

## Steps

1. **Rules for a hidden game** (small). A setting when the game is made. Players can't host, vote to take over, or save in it. The game waits when the referee is gone.
2. **Better dice** (small). Today the server's seed has only 16 bits: 65,536 possible maps, which somebody could make and compare. The game's own dice have 32 bits and could be worked out from results. The referee should make the seed itself, and mix in fresh randomness often.
3. **What the player must be told** (large; most of the work). Messages, popups, combat and movement pictures, sounds, choosing the next unit, attitudes and their reasons, trade offers, the advisers. Today these come from playing the turn, which the player's program no longer does.
4. **The filter, complete** (medium). Seen by spies, by shared maps and by allies in the same team; numbers of units and cities; other game cores.
5. **Speed on huge maps** (medium). Build only what changed. With 12 players the spike needs about 0.4 seconds for one round of updates there.
6. **Browser and lobby** (medium). The same in the web version. The save on the server locked with a key only the referees of that game have.
7. **Referees people can run** (medium). A Docker image with only the engine, an owner's folder with the rules, and a pool: referees sign in, and the lobby gives them games. A referee that stops hands its games to another one through the server's save.
8. **Tests** (goes along with all). The secrets test for every kind of data, on many saves, on every change.

A first version worth playing is steps 1 to 3. To release it, the browser and lobby part of step 6 has to come with it.

## The server and pages of earlier versions

The user's rule (2026-12-27): the server stays backwards compatible where it can, and addresses carry their version. This is from reading the server's and the programs' code; it has not been built or tested.

**No unavoidable break found.** All of it can be added under `/api/v1/`, so `/api/v2/` is not needed.

| Need | How it is added | Page or program of an earlier version |
|---|---|---|
| A hidden game | A new setting when a game is made, off if it is not sent | Makes ordinary games as before |
| Coming into a hidden game | The page says that it can show one; without that word the server refuses, with a sentence saying a newer page is needed | Can't join a hidden game. Joins all others as before |
| Hosting a hidden game | The referee's program says that it can hide; without that word the server refuses it | An older referee hosts ordinary games as before. It must never get a hidden one: it would send everybody the whole game |
| Seed | In a hidden game the referee makes it, and the server never knows it | Ordinary games keep the field they have |
| Saves of a hidden game | Players are refused them; what the referee sends is locked | Saves of ordinary games as before |
| A pool of referees | New addresses under `/api/v1/` | Doesn't ask for them |
| Database | New columns with defaults | Not seen by pages |

One trap: the programs only talk to each other when their protocol number (`kProtocol` in `Net.cpp`) is the same. Raising it for hidden games would shut pages of different versions out of each other's ordinary games. So the number stays, and only hidden games use the new messages.

Tests to add: a page and a referee of the last release against the new server, in an ordinary game, with and without a referee; and both refused by a hidden game. If a break turns up after all, the user hears of it before it is built.

**Release:** the feature goes out with its own version number and its lines on the "What is new" page in five languages (`tools/wasm/words.js`). Steps 1 to 3 can only go out together with the browser and lobby part of step 6 and with the refusals above. The master session keeps the order of uploads.

## What stays leaky

* Whoever runs the referee sees everything. So does the server's owner, until the saves are locked.
* Unit and city numbers count up, so a seen unit tells roughly how many have been made.
* How long the host takes and how much it sends tell a little about how much is going on.
* Where the made-up land begins can be guessed, because it looks too even. What is really there can't.
* What the game itself tells: scores of those met, wonders, religions, and trade networks as above.
* Players can still talk to each other outside the game.

## What is different for players

* Leaders not met are not in the score list and are called "Player 2". Now a multiplayer game lists everybody.
* Attitudes are wrong until step 3: in the pictures a leader says "Annoyed" where the real game says "Cautious".

## Open questions

1. Go on with way A, and with steps 1 to 3 first?
2. Is it right that a referee's owner uses their own copy of the game (way 1 above)?
3. Should people who haven't met see each other's names in the lobby and the score list?
4. Should a player who is out of the game, or everybody after the end, be shown the whole map?

## Trying it again

Everything is in `tools/spike` on the branch: `live.sh` (a live hidden game), `secrets.sh` (the leak test), `audit.py` (what a save holds), `places.py` (where two states differ), `referee-alone.mjs` (the real server and referee). Runs land in `testgames/server-runs/referee-spike`.

## Sources

The game core's own source (the SDK, `gamecore`), OpenCiv4's code, the game's XML and Python files, and the runs above. Nothing was read from the original's programs.
