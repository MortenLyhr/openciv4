# oc4server

A multiplayer server for the browser version: one program that hands out the page, keeps the lobby (games, passwords, who
is in) and runs each game as a program of its own with no player (`oc4core --serve <port> <save> --humans <n>`).

The game is the WebAssembly build for Node 26 (`--game .../oc4core.js`), the same file on every system. Each game is locked in: Node's
permissions let it read the rules, its mod and its own folder and write only that folder, with no network and no other programs. It has
no socket either: the lobby hands it what players send through a pipe, and only the kinds of message a player has a right to. A native
`oc4core` works too, without that lock.

    oc4server --data <folder> --game <oc4core.js> --civ4 <Beyond the Sword> --web <folder with openciv4.html>

Without `--civ4` the setup page asks for the player's Civilization IV folder: the browser sends the game's rules (XML, Python, map
scripts; about 5 MB packed), which are kept in the data folder and never handed out.

In a container: `tools/server/image.sh` stages the folder a `docker build` takes (none of the game's own files are in it), and
`tools/server/compose.yaml` runs it, on this computer only or behind a Cloudflare tunnel.

It listens on this computer only (`127.0.0.1:8710`, `--listen` for another address). Everything goes through that one port,
WebSockets included, so a tunnel or a web server with a certificate in front of it is all it takes for others to come; give
the address they use with `--address https://games.example.com`. Browsers run the game only on `localhost` or over https.

At the first start it prints a setup link. Who signs in with it runs the server; it works once. `oc4server --data <folder>
--address <address> --new-admin` prints a new one, also while the server runs.

Players sign in with Steam (nothing to set up) or Discord (an application of one's own at Discord, its Client ID entered on
the setup page). The server has no passwords of its own; it keeps the player's number there, Discord's name, the name last
used in a game, and a hash for each browser signed in. An administrator says who may make games (everybody, those let one by one,
which is the standard, or administrators only) and how many (three, one of them running; other numbers for a person).
Players run the games they made; an administrator runs all, and can block players. Nothing is deleted by itself.

Accounts, games and settings are in one SQLite file, `server.db`; the saves are ordinary files beside it (`games/<id>`). Each day a
copy of both is made (`backups`, the last seven are kept). The administration page downloads one and restores one, also on an empty
server. A copy has no sign-ins and none of the game's own files.

Behind Cloudflare start it with `--behind-cloudflare`: the limits for each address then go by the visitor's.

A game nobody has been in for ten minutes (`--idle`) is saved and put away, and started again for the next who comes. The
saves have the original's format; who has which seat is kept beside them (`.players`). The server never hands out the game's
own files: each player's browser reads them from the player's own copy.

Tests: `go test .` (with stand-ins for Steam and Discord).
