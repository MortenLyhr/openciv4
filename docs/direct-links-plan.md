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
