# oc4server

A multiplayer server for the browser version: one program that hands out the page, keeps the lobby (games, passwords, who
is in) and runs each game as a program of its own with no player (`oc4core --serve <port> <save> --humans <n>`).

    oc4server --data <folder> --game <oc4core> --civ4 <Beyond the Sword> --web <folder with openciv4.html>

It listens on this computer only (`127.0.0.1:8710`, `--listen` for another address) and prints two addresses: the lobby, and
the one that lets who opens it make and end games. Everything goes through that one port, WebSockets included, so a tunnel or
a web server with a certificate in front of it is all it takes for others to come. Browsers run the game only on
`localhost` or over https.

A game nobody has been in for ten minutes (`--idle`) is saved and put away, and started again for the next who comes. The
saves have the original's format; who has which seat is kept beside them (`.players`). The server never hands out the game's
own files: each player's browser reads them from the player's own copy.
