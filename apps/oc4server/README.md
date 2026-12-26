# oc4server

A multiplayer server for the browser version: one small program that signs players in, keeps the list of games (seats, passwords, saves) and
links the players of a game to the one of them who hosts it. It has no game in it and none of the game's files. Players play on a page of its
own, `https://openciv4.org` or another one `tools/server/page.mjs` made, and choose the server there.

    oc4server --data <folder> [--address https://games.example.com] [--pages https://openciv4.org]

In a container: `tools/server/image.sh` stages the folder a `docker build` takes, and `tools/server/compose.yaml` runs it, on this computer
only or behind a Cloudflare tunnel.

It listens on this computer only (`127.0.0.1:8710`, `--listen` for another address). Everything goes through that one port, WebSockets
included, so a tunnel or a web server with a certificate in front of it is all it takes for others to come; give the address they use with
`--address`. Browsers let a page reach a server only on `localhost` or over https.

At the first start it prints a setup link. Who signs in with it runs the server; it works once. `oc4server --data <folder>
--address <address> --new-admin` prints a new one, also while the server runs. The server's own page is for administrators: games, players,
who may make games, copies of the server, signing in with Discord. Everything but signing in needs a sign-in.

Players sign in with Steam (nothing to set up) or Discord (an application of one's own at Discord, its Client ID entered on the server's page).
The server has no passwords of its own; it keeps the player's number there, Discord's name, the name last used in a game, and a hash for each
browser signed in. A player can have all that deleted, on the page. An administrator says who may make games (everybody, those let one by one,
which is the standard, or administrators only) and how many (three, one of them running; other numbers for a person).

Saves are in more than one place:

- A multiplayer game's: here, the last ten turns; in the server's daily copies; and in every player's own browser, each turn.
- Those of a game somebody plays alone: in their browser, and here for them alone while they are signed in (a hundred, 100 MB at most; the
  game's own automatic ones go first). They are as the game wrote them. They are not in the daily copies.
