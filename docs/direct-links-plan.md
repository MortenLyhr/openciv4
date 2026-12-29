# Direct links as each player's own choice

*Plan, 2026-12-28. Branch `feat/direct-links`, cut from `next/0.11` (`c2b436472`). Settles D1 of the security review another way than `c7e848d0c`.*

## Today

One player's browser hosts. The others send to the host only. Everything starts through the server (`apps/oc4server/room.go`). When a player is let to the host (`room.open`), the server tells both pages to try WebRTC (`direct <channel> <offers> <stun>`), unless the game was made with "Play only through the server", the pair failed before, or one of them is the referee. If WebRTC fails, the game goes on through the server and nobody is told.

## The choices

1. **A tick for everybody, on by default.** "Direct connection (faster when possible)", with the line "The host and you can then see each other's internet address." It is shown where a game is made (in place of the old tick) and where a seat or the referee's place is taken. The browser remembers it (`localStorage`, `oc4-direct`). It can be changed in a running game, on the statistics page.
2. **How the server learns it.** The page adds `direct=1` or `direct=0` to the address of its link to the game (`/api/v1/play/{id}` and the referee's). It can say it again on the link (`direct 0|1`) when the player changes it in a game.
3. **A link is tried only when both have said yes.** The server sends `direct` to a pair only then. It also passes the pages' WebRTC words (`signal`) only for a pair it has told to try. So no address leaves a page whose player has it off, and none reaches it.
4. **The old tick goes** from the page where a game is made. `Settings.Through` stays in the server: a game made with it keeps it, and no link of it is direct, whatever the players chose.
5. **Notices.** A player with the tick on, whose link to the host could not be made or broke, is told once per page: "No direct connection to the host. The game goes on through the server." Not again at a reconnect or with a new host. A player with the tick off is told nothing. When the host has it off, or the game is an old "only through the server" one, nobody is told: nothing failed. The statistics page says why.
6. **The referee.** Its page in a browser says `direct=1` like a player and may link directly. The program for Node says nothing, and for the referee's seat that means "no": no try, no notice to anybody.
7. **Another host.** See below.
8. **Statistics.** A menu item in the game: for each player the ping to the host and to the server, direct or through the server and why, who hosts; for yourself also how long an order takes to come back, data sent and received, reconnects, in sync or not. A "Copy" button. No internet address anywhere.

## What the server learns of whom

| What | From | Kept |
|---|---|---|
| The tick, on or off | the page, on its link | for as long as the link lasts, in memory |
| Whether the page could find a way out at all: `able 0|1|2` (nothing, only its own network, the internet) | the page tries by itself, once, with the STUN helper; it sends the class, never an address | the same |
| That a link was made, did not come about, or broke | both pages (`indirect <channel> <why>`, and the switch that exists) | the same |
| Ping to the server | the server's own beat, as today | the same |

Nothing of this is written to disk, and no address is in it. The server tells the players of a game each other's state (`links …`) for the statistics page: seat, direct or not, why, ping to the server.

## When another host is suggested

The server suggests one when all of this is true:

- the game is up, and nobody but a referee is barred from hosting (never in a game where only a referee may host, never when a referee hosts);
- the host cannot be linked directly: it has the tick off, or its page found no way out (`able 0`), or every link tried with it failed;
- two or more other players have the tick on and their pages found a way out;
- one of them has a line to the server no worse than the host's (ping at most 30 ms more). The best of those is suggested;
- nobody was asked about this host before, and the suggested player was not a host that failed the same way.

The players then see: "The host cannot be linked directly. X and Y could. Vote for X to host?" Yes starts the vote that exists (`HostVote`, the host's game counts it, the new host must agree). No closes it. It is asked once for a host.

**Why this way.** The only sure way to know whether two players can link is to let them try, and that shows them each other's address before anybody has voted. I chose not to do that. Each page instead tests itself against the STUN helper and says only "I can get out" or "I cannot". That is a good sign, not a proof: two players behind hard routers may still fail. If they do, the new host's players are told once, and that host is never suggested again.

## What an earlier page does (0.9.x, 0.10.0)

- It does not say `direct`. For a player that means yes, as today; for the referee's seat no, as today. So two earlier pages link as before.
- An earlier page with a new one: direct only if the new one has the tick on.
- It does not know `links`, `suggest` or `able`: it ignores words it does not know (they wait in a list that is emptied each frame). It shows no notice and no statistics, and can still vote when another player starts the vote.
- `/api/v1/` only gets additions: one query word, two words on the link from the page, two from the server.
- A game begun with an earlier version goes on with that version's program, as now. All players of a game run the same program, so the new screens only meet themselves.

## Performance

Measured before and after: round times direct and through the server, 2 and 4 players, small and huge map, with a slow line. Looked at: time lost while a link is set up (the game already runs through the server meanwhile), the 30 s wait before a failed try is given up, a direct link that breaks in the game (today the channel is closed and made anew), and the 4 ms pump that sends what waits.

## Tests

Go tests for the server (who is told to try, the signal gate, the suggestion's rules, earlier pages). Browser tests for the example: A and B on, C on but blocked, D off, each of them as host.

## Must stay true

Hidden games stay hidden. Server updates in the middle of a game, change of host, reconnecting and the AI taking over work as before. The save format is not touched. The privacy page is changed to say that each player chooses.

## What was built (2026-12-28)

- The tick "Direct connection (faster when possible)" where a game is made, joined or refereed, on by default, kept by the browser (`oc4-direct`). The old tick "Play only through the server" is gone from the page that makes a game; a game made with it keeps it, and the server honours it.
- The server (`apps/oc4server/links.go`) tells two pages to look for a direct way only when both said yes, and passes words about such a way (`signal`, the switch) only between two it told to look. A page whose player said no begins no `RTCPeerConnection` at all, not even the self-test.
- A link that did not come about, or broke, is not tried again between the same two seats, as before. A new host, or the tick set anew in the game, is tried.
- The notice ("No direct connection to the host. The game goes on through the server.") comes once for a page, only to a player who has the tick on and was told to look. Nothing for a player with the tick off, for a game through the server, or with a referee's program as host.
- Another host: asked once for a host, 20 s after its game is up, when no player is linked directly to the host and none is still trying, and two or more of the others have the tick on and a browser that can be reached (their own self-test against the helper, never a try between two players). The one asked about is the one of those with the best ping to the server, unless that is more than 30 ms worse than the host's. Every player gets a window; a button asks for the game's own vote (HostVote), "Not now" closes it. Never in a game for a referee or one through the server.
- Statistics: "Multiplayer statistics..." in the game's menu. Who hosts; for each player how they are linked and their ping to the server; this browser's self-test; how long this player's orders take to come back; bytes through the server and direct; links made again; in sync. The tick can be changed there, and "Copy" puts the lines on the clipboard. No address is known to this code. It is drawn anew once a second only while open; closed, it costs one line from the server when a link changes, or every 5 s when only pings did.
- What is sent goes out at once (`WebLink.cpp`, `wake`), not at the links' thread's next look (up to 4 ms later, at each hop).

## What was measured

Hidden Edge on the Windows PC, the server and the slow line (50 ms each way on every link to the server; a direct link does not pass it) on the Mac. Median milliseconds a round, every page ending its turn at once, each player's own figure; before is `next/0.11` at c2b436472 with its server, after is this branch. Each pair was run one after the other (`tools/mp/server-tests/direct-compare.sh`).

| case | before | after |
|---|---|---|
| 2 players, small, no line, direct | 176 184 | 176 179 |
| 2 players, small, line, direct | 176 179 | 168 168 |
| 2 players, small, line, through the server (three pairs) | 360 360 / 365 365 / 377 381 | 365 358 / 365 363 / 364 365 |
| 2 players, huge, line, direct | 390 389 | 379 376 |
| 2 players, huge, line, through the server | 546 551 | 569 551 |
| 4 players, huge, line, through the server | 907 928 891 915 | 847 877 924 867 |

Four players in four browsers on the one PC do not give steady figures: the same case gave 430 to 1700 ms with either build (seven pairs of small maps: after was faster in four, slower in three, and the slow runs came with both). So: with two players nothing is slower, and a direct link gains about 8 to 12 ms a round; with four players this rig cannot tell.

Not measured: real networks (two players far apart), Firefox and Safari, a TURN-less player behind a strict NAT (the blocked browser of the tests is Edge allowed no way out).

## Last checks (2026-12-28, evening)

- Statistics window in a running game (two hidden Edge on the Windows PC, run `dl-stats3`): the tick turned off there ends the direct
  link and tells nothing; turned on, the two link directly again; the turns go on and the games are in sync. The window now stays open
  when the link is made anew. "Copy": the button says "Copied"; the test could not read a hidden page's clipboard, so that the copied
  lines hold no address is known from the code only (the lines are the window's own, and those hold none).
- Lobby pages (the `ingame` walk-through, with the click places moved): make a game, sit, join by link, play: all ok. The Join window is
  about 60 pixels taller because of the tick, so `tools/mp/server-tests/ingame.mjs` (not ours) clicks beside the name field and the Join
  button until its places are moved (name y 261, Join y 492).
- A referee's program left running by a failed test asked every later test server to sign in and used up its 20 tries: the test now
  stops the program it started.

## Joined with 0.11.0 as it went out (next/0.11 at 423140800)

0.11.0 was published without this branch, so its line is no longer in `tools/server/releases.json`. It goes under the version this
ships in; the translations are already in `tools/wasm/words.js`:

"Multiplayer: every player now chooses whether their browser may connect directly to the host, which is faster. You are told if it
cannot, and the game then goes on through the server. Multiplayer statistics in the game's menu show how everybody is connected."
(the exact words: the entry in words.js)

## Joined with 0.11.1 and 0.11.2 (2026-12-29)

Merged `next/0.11.1` (`e564086e5`) and then `next/0.11.2` (`2c8c62600`); one conflict, in `tools/wasm/words.js`, both sides kept.
This ships as 0.12.0: the What is new line above goes into `tools/server/releases.json` under that version.

Run on the merge of 0.11.2 (`9a42c6404`), hidden Edge, `tools/mp/server-tests/direct*.sh`:

| What | Result |
|---|---|
| `tools/fix-check.sh` | build ok, 45 of 45 tests, checksum 513F4000, no debug code, shaders in step |
| Go tests of the server | ok |
| The example (A, B on; C on but blocked; D off), C as host | 29 ok, 0 bad |
| A referee's page as host (3 browsers) | 12 ok, 0 bad: every player linked directly to it, nobody told of a fallen link |
| Statistics window, the tick off and on in a running game | 9 ok, 0 bad |
| Both tabs hidden 5.5 minutes, direct link (`host.sh … hide`, `HIDE_WHO=ab LONG=330`), two runs | the link stayed both times (1 made, 0 fallen); in sync; the same turn in one run, 171 and 169 read while playing in the other |

Run on the merge of 0.11.1 (`5ef6aa36b` and `be8d1c84d`; 0.11.2 after it changes only the page's start and full screen):

| What | Result |
|---|---|
| The example, each of the four as host | 26, 26, 29, 29 ok, 0 bad |
| A referee's page as host | all ok |
| Page 0.9.4 with this server | 9 ok, 0 bad, linked directly |
| Page 0.10.0 with this server | 9 ok, 0 bad, linked directly |
| Old cases: everybody, vote (change of host), novote, restart (server update in a game), blink, cut, hidden | 16, 18, 14, 14, 12, 14, 12 ok, 0 bad |
| The huge turn-320 save (790 KB state) over a direct link, 2 players, one run | state taken, 0 fallen links, in sync |

The link that dropped when every tab was hidden (seen by the performance session on 0.11.1, dropped once or twice in 5.5 minutes):
it did not drop here in two runs. What differs is that a send now leaves at once by a message to the links' thread (`wake()`),
not only on that thread's 4 ms timer, which a hidden page's browser slows down. The test's line "the game goes on as fast" is
still BAD (46 / 41 / 36 turns in 45 s in front, just hidden, hidden long); 0.11.1 without this branch has the same dip
(43 / 31 / 37, the performance session's table).

The log now says why a direct link ended: `direct link: closed`, `direct link: failed`, `direct link: not sent: …`.

Nothing here belongs upstream by itself: bssth/openciv4 has no `Door.h`, `WebLink.cpp`, lobby scripts or server, and every change
hangs on those.

The versions tests on `a1121e4ad` (2026-12-29, hidden Edge):

| What | Result |
|---|---|
| `tools/server/versions-test.mjs` (the site's pages of one version after another) | all ok |
| `versions-game.sh`, a game across a change of rules, from page 0.9.4 | 27 ok, 0 bad |
| `versions-game.sh` with `TEST=versions-update`, a game updated and back, from 0.9.4 | 35 ok, 0 bad |
| the same from 0.10.0 | 35 ok, 0 bad |
| `versions-mix.sh`, this branch's page with 0.11.2's server (`2c8c62600`) | 15 ok, 0 bad |
| `versions-mix.sh`, the live 0.11.2 page with this branch's server | 15 ok, 0 bad |

Not tested: real networks (two homes, a phone's network), Firefox, Safari; statistics in the game room (not built); how long a
link takes to be made; the text Copy puts on the clipboard (the hidden page's clipboard cannot be read; the button's "Copied"
is seen); a referee's Node program in the example; the spectators' broken links on the huge save were not seen again here
(one run), their cause is open.
