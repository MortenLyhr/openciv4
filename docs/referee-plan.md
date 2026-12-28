# The referee: only the host knows the whole game

Plan and spike, 2026-12-27. The spike was the branch `spike/referee`. The user said the same day to go on with the steps (way A); they are on the branch `feature/hidden-game` (local).

## Where it stands (`feature/hidden-game`)

| Step | State |
|---|---|
| 1 Rules for a hidden game | Built. The lobby's "Host Game" has a fourth tick; `--secret` for `--serve` and `--referee`. Players can't host, take over or save |
| 2 Better dice | Built. The referee makes the seed, and mixes fresh randomness into the dice all the time |
| 3 What the player must be told | Built: messages, popups, talks, fights, walks, sounds of own orders, next unit, attitudes, trade, Foreign Advisor, Info and Victory screens. Gaps below |
| 4 The filter | Tested with an ally in the team, a vassal, a third of the map shared, and a city spied out: nothing secret got out, and the spied-out city opens. An unmet leader's personality is out. Other game cores are not tested |
| 5 Speed on huge maps | Built and measured: see "How long a round takes". Not begun: building only what changed |
| 6 Browser and lobby | Built: the server passes a player's questions on, and keeps the save and its key. The referee watches. Not yet tried in real browsers |
| 7 Referees people can run | In the browser, by sign-in (the user's choice for now). `tools/server/referee.Dockerfile` is written, not built or tried. The pool waits |
| 8 Tests | `tools/spike`: see "Trying it again" |

**How a player learns what their copy can't know.** The referee sends it (`Told`), or the player's program asks (`Asked`): what a leader would trade, the help texts about them, and the pages that compare everybody. The referee answers with the game's own code and scripts, as that player.

**The server keeps the save and its key.** The user asked for this on 2026-12-27: with a key only on the referee's computer, the game was lost with that computer. The server now makes a key for each hidden game, keeps it in its database, and locks each save as it writes it (AES-256-GCM). Any referee of the game gets the save opened and goes on. The save inside is the original's, unchanged. Steam and Discord only say who somebody is; they give nothing a key could be made from. So the server has to hold it, and the server's owner could open a save on purpose. The lock keeps them, and anybody with the files, from seeing it by accident. A copy of the server holds the keys too.

**The referee signs in, and a browser is enough.** In the lobby a game with a referee has a "Referee" row above the seats. Somebody signed in takes the place and hosts the game from their page.

* Nobody can play and be the referee. Whoever has been given a hidden game as its referee can't take a seat in it afterwards. Whoever has had a seat since the game began can't become its referee, also after the server has started anew. A seat left before the start is no matter: there was no world yet.
* In a hidden game, whoever made it has to accept the referee first ("Accept" in the referee's row). Until then the referee is given nothing: neither the game nor a program's link. One person can have two accounts, a Steam and a Discord one, so no list of accounts can tell that a referee also plays. The maker is asked to accept only somebody they know. Whoever made the game needs no accepting, and once accepted, a referee can come back.
* The page needs the game's files in that browser, as every page does. It has to stay open. If it closes, the game waits.
* The place can be left, or freed by the game's maker. The next referee goes on from the start of the turn. A second page or program of the same referee takes over, and the first is told and stops.
* The program for a computer without a browser (`referee.mjs`, Docker) stays. In a hidden game only the referee gets its link.
* An accepted referee can still cheat: play with a second account, tell others, or be "forgotten" and come back as somebody new. Choose somebody you trust.

**The referee watches, and controls nothing** (the user's wish, 2026-12-27). The referee's page shows the game as "AI plays" does. They look at it as any civilization, with that civilization's messages, or at the whole map. The referee can't end a turn, give an order, pause, change the speed, save or answer a leader. A small window behind the eye button has the choice of view and "Stop hosting", which asks twice.

* How it works: the page hosts a step, then shows a picture. While it hosts, no civilization is chosen, as without a picture. While it shows, nothing gets through to the game. The two never happen at once.
* What was tried: `poke.py` calls the game's controls and orders from a script while the referee watches, and the host compares the whole game before and after each look (`OC4_CHECK_LOOK`). This found two faults, both mended: the "Retire" control could close the view, and would have ended the game with one player left; and a line on the referee's screen went into the watched civilization's log.
* One number may still be filled in by looking: a leader's mind about close borders. The game works it out when first asked and keeps it (`CvPlayerAI::AI_getCloseBordersAttitude`). The check leaves that out.
* A browser without WebGPU shows only the turn and who is there, and hosts all the same. So does a page in a hidden tab.

**Known gaps**

* An AI's pillaging and bombarding is not shown as it happens, only its result. Sounds come only for the player's own orders.
* Help texts about leaders, and the founding dates on the page of the largest cities, are in the referee's language.
* Mods: BUG was run in a hidden game for a few turns (its Info screen too). BULL and other mods with their own game core were not tested.
* The Victory screen doesn't know a rival's spaceship parts, or the culture of cities the player never saw. "Rivals left" counts only those met.
* The referee doesn't run on Windows as a native program: the game core's library there exports too little. Players there are fine. In Docker or Node it runs anywhere.
* Which add-ons keep their own page of demographics was not looked at. The game's own, BUG's and BUFFY's fill it the way that was tested.
* The Foreign Advisor's count of a rival's spare resources is 0 for those the player couldn't get from them, where the true count can be 1.

Mended since: the referee holds the players' five minutes while the server is away, and its host checks talk orders, deals and free techs by the rules (`OrderRules.h`). `rogue.sh` sent 49 orders no honest program sends; none got through.

## What is sent, and when

| What | To whom | When |
|---|---|---|
| The new turn, as that player may know it | every player | as soon as the turn has begun, before the computer players' first moves |
| What came of an order | the one who gave it | at once, before the others' moves go on |
| Others' moves, as far as they are seen | the players one at a time | about ten times a second at most, less on a huge map |
| Walks, fights, sounds, messages, popups, talks | who sees or hears them | with the update they belong to |
| What a leader would trade | who asks | asked in the background, at most every 3 seconds for each leader. The last answer shows meanwhile |
| Attitudes | every player | once a second, if one changed |
| A beat without content | everybody | 30 times a second |
| Orders | from a player to the referee | at once |
| The save | to the server only, which locks it | at each new turn |

Only what changed is sent, packed: about 0.5 KB for a new turn on a new small map, 4 KB at turn 100, 25 KB on a huge map at turn 320.

## How long a round takes

Measured on 2026-12-28 with `tools/spike/rounds.sh`, on this Mac, with offscreen players. "A round" is from the last player's End Turn until the slowest player's window shows the new turn. The line's delay is 60 ms each way, so 120 ms of each number with a line is the line alone. Medians:

| Game | A round, before | after | An order until it is seen, before | after |
|---|---|---|---|---|
| New small map, 2 players, line 60 ms | 208 ms | 152 ms | 174 ms | 142 ms |
| Small map from turn 100, 4 players, line 60 ms | 270 ms | 170 ms | 174 ms | 149 ms |
| Huge map from turn 320, 2 players, no line | 917 ms | 328 ms | 116 ms | 80 ms |
| Huge map from turn 320, 4 players, line 60 ms, 20 Mbit/s | 969 ms | 543 ms | 207 ms | 171 ms |

The same runs again after the filter was made stricter gave 153, 173, 310 and 544 ms: no slower.

The orders' "before" is too low: the map in the window was redrawn up to 200 ms later still, which the measurement did not see then.

Where the 543 ms of the last row go: 59 to the host, 273 the game's own work for the turn (with what was left of the computer players' moves), 21 and 64 making and sending the four views, 49 on the line back, 9 taking it, 54 drawing.

What was cut:

* **The new turn goes out before the computer players' first moves.** On the huge map those took 270 to 350 ms.
* **No waiting for the next beat.** Between turns, when every player has ended theirs, the game goes on at once. An order gets a frame of its own.
* **Nobody waits for a leader's answer.** The score board asked what each leader would trade after every update, and the window stood still for each answer.
* **The save is packed beside the game.** On the huge map that held everybody up for 270 ms after each turn.
* **A view costs a third less to make.** It wrote out the whole map and every player to use a few numbers of them. The views are the same, byte for byte (`alike.sh`).
* **The player's window shows a view at once**, not at its next look at the map.
* **One slow player holds the others up later**: after 2 seconds, not a quarter.

What is left is mostly the game's own work and the line. A player's own moves could be shown before the referee's word; that is not done, as it would have to be taken back when the referee says otherwise.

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
  Run again at the end of the day, for two players: some more differ, and each is something the player may know. They are the city player 1 has spied out (its food and production), and the people of the world and of rivals they have met, which the Victory screen and the scores show.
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
6. **Browser and lobby** (medium). The same in the web version. The save on the server locked. (The key is the server's now, see above.)
7. **Referees people can run** (medium). A Docker image with only the engine, an owner's folder with the rules, and a pool: referees sign in, and the lobby gives them games. A referee that stops hands its games to another one through the server's save.
8. **Tests** (goes along with all). The secrets test for every kind of data, on many saves, on every change.

A first version worth playing is steps 1 to 3. To release it, the browser and lobby part of step 6 has to come with it.

## The server and pages of earlier versions

The user's rule (2026-12-27): the server stays backwards compatible where it can, and addresses carry their version. This is from reading the server's and the programs' code; it has not been built or tested.

**No unavoidable break found.** All of it can be added under `/api/v1/`, so `/api/v2/` is not needed.

| Need | How it is added | Page or program of an earlier version |
|---|---|---|
| A hidden game | A new setting when a game is made, off if it is not sent | Makes ordinary games as before |
| Coming into a hidden game | Nothing: a program with other rules or another engine is refused by the host already (`Net::refusal`) | Can't join a hidden game. Joins all others as before |
| Making a hidden game | The server says that it knows them (`"secret"` in `/api/v1/me`); without that word the page doesn't offer it | A newer page at an older server makes ordinary games only |
| Hosting a hidden game | What the server gives the referee to begin from says `--secret` | An older referee doesn't know that word and ends. Ordinary games as before |
| Seed | In a hidden game the referee makes it, and the server never knows it | Ordinary games keep the field they have |
| Saves of a hidden game | Players are refused them; the server locks what the referee sends | Saves of ordinary games as before |
| A referee who signs in | New: `games/{id}/referee/sit`, `/stand` and `/accept`, and `"referee"` in the list of games | Doesn't show the row. Plays as before |
| A pool of referees | New addresses under `/api/v1/` | Doesn't ask for them |
| Database | New tables (hidden games' keys, and who has played in them), with the version number as it was, so an older server can still open the file | Not seen by pages |

**A hidden game that is updated or put back** keeps its lock and key, its referee, and the lists of who has seen or played it. The save kept from before is copied as it lies there, so it is locked too (`TestUpdateOfAHiddenGame`). Not yet tried in a browser. Going back lets players replay turns with what they learned; that is so in every game.

**When games keep their version** (step 3 of the versions plan, told by that session; not live yet): `GET /api/v1/games/{id}/referee` then also answers `rules` and `version`, those the game was begun with. A referee has to start that version, in the browser and with `referee.mjs`, or the game refuses it. Both can be empty for older games.

Two programs of different versions never play together anyway: they compare a mark made of the game's rules and the engine's own sources. So the new messages shut nobody out.

Tests to add: a page and a referee of the last release against the new server, in an ordinary game, with and without a referee; and both refused by a hidden game. If a break turns up after all, the user hears of it before it is built.

**Release:** the feature goes out with its own version number and its lines on the "What is new" page in five languages (`tools/wasm/words.js`). Steps 1 to 3 can only go out together with the browser and lobby part of step 6 and with the refusals above. The master session keeps the order of uploads.

## What the filter holds back, and by which rule

A review read the filter line by line (`docs/security-review-2026-12.md`). What it found is closed, each by the rule "everything a player can't see is secret, and what the game itself shows stays":

| What | Now | Checked with |
|---|---|---|
| Team chat | only to the programs of that team's players | `chat.sh` |
| A privateer (a unit that hides its nation) | among the barbarians, with a made-up number, in fights and walks too (`CvUnit::getVisualOwner`) | `secrets.sh` (the views are the same whoever owns it), `privateer.py` |
| A fight | told only when both plots and both units are seen. One who has died in it counts as seen | read, and `live.sh` |
| History graphs | of those met, when the game would show them: the mission to see demographics can be afforded, no espionage in the game, or the game is over (`CvInfoScreen.py`, `showScreen`) | `info.py` |
| Demographics | one's own number and rank, and the best, worst and average. The other numbers are made up to give just that | `info.py`: the page is the same as the truth |
| Trade questions | only about what is on the table (`CvPlayer::buildTradeTable`) | `ask.py`: before, 162 and 167 things besides in two talks; now 0 |
| Votes | only those of a council the player's team votes in | read |
| Who has found the player's cities, who spies on them, how near others are | out | `secrets.sh` ("found by") |
| Names of destroyed cities, script text of a spied city, projects built for a team | out | read |

Two things the review named stay, because the game shows them:

* **A city seen once is kept up to date in the fog**, because the original does so. A city only remembers whether a team has found it (`m_abRevealed`, `CvCity::isRevealed`). `CvCity::setPopulation` marks its name bar to be drawn anew without looking at who sees it. A plot remembers its owner, improvement and road as last seen (`CvPlot::updateRevealedOwner` and the like), but nothing of a city.
* **Land and people of the whole world, and wonders of cities not found**: the Victory screen and the page of wonders show them.

One entry of the review was a misreading: "potential city work" of a plot (`CvPlot::updatePotentialCityWork`) says that land lies near enough for a city, not that a city is there.

## What stays leaky

* Whoever runs the referee sees everything. The server's owner could too, on purpose: the server holds the save's key, and what each player is shown passes through it.
* Unit, group and city numbers count up, so a seen unit tells roughly how many have been made.
* Whether a seen plot in the fog is watered can tell that somebody has farmed beside it.
* Whoever dies in a fight is told of, also one that couldn't be seen.
* Players of one team know everything of each other.
* How long the host takes and how much it sends tell a little about how much is going on.
* Where the made-up land begins can be guessed, because it looks too even. What is really there can't.
* What the game itself tells: scores of those met, wonders, religions, and trade networks as above.
* Players can still talk to each other outside the game.

## What is different for players

* Leaders not met are not in the score list and are called "Player 2". Now a multiplayer game lists everybody.

## Open questions

1. (Answered: way A, all the steps.)
2. Is it right that a referee's owner uses their own copy of the game (way 1 above)?
3. Should people who haven't met see each other's names in the lobby and the score list?
4. Should a player who is out of the game, or everybody after the end, be shown the whole map?

## Trying it again

Everything is in `tools/spike` on the branch: `live.sh` (a live hidden game), `secrets.sh` (the leak test), `audit.py` (what a save holds), `places.py` (where two states differ), `referee-alone.mjs` (the real server and referee; `SECRET=1` for a hidden game), `lobby.sh` (the same with two browsers on the Windows PC), `advice.sh` and `info.py` (the advisers and screens against the truth), `poke.py` and `changed.py` (a referee who tries to change the game, with `LOOK=1 LOOKSCRIPT=` for `live.sh`), `rounds.sh` (how long a round takes; `line.py` is the line with a delay), `alike.sh` (two builds make the same views), `rogue.sh` (orders no honest program sends), `chat.sh` (who is sent what is said), `ASK=ask chat.sh` (questions no honest program asks), `privateer.py` (fights with a hidden owner), `exports.sh` (what the referee needs that Windows doesn't export). Runs land in `testgames/server-runs/referee-spike`.

## Sources

The game core's own source (the SDK, `gamecore`), OpenCiv4's code, the game's XML and Python files, and the runs above. Nothing was read from the original's programs.
