# oc4link

Multiplayer with friends over the Internet, through [Tailscale](https://tailscale.com), without its
app and without opening a port at home. The game asks `oc4start` for it, and that starts this program
when it lies beside it (`apps/oc4start/link.go`), after asking the player. The first time the sign-in
opens in the player's browser. The game's own link stays plain TCP: this carries it.

Build (Go 1.27.5 or newer; no C compiler needed): `-DOC4_TAILSCALE=ON`, or by hand beside `oc4core`:

    cd apps/oc4link
    CGO_ENABLED=0 go build -trimpath -ldflags "-s -w" -o ../../build/Release/bin/oc4link .

**A release leaves it out of the packages** (`-DOC4_LINK_URL=<address of a zip>`): the build puts it in
that zip, in its `tailscale` folder, to be uploaded at that address. The starter asks the player (who needs
a free Tailscale account), downloads it, and takes it only with the checksum written into the starter by the
same build (`apps/oc4start/getlink.go`). It is kept beside the sign-in's folder, in one named
`...tailscale-program`; a later OpenCiv4 with the same helper does not download it again.

On Windows the program is `oc4link.exe`. Without it the game has no Tailscale switch. A package has to
carry the licences of its libraries with it: `go run ./licences <file>` writes them (the CMake build does).

**Locked in too.** It has the network and one folder of its own, with the sign-in, and can start no
program (macOS: a sandbox; Windows: the container of the starter's door; Linux: no lock yet). The game
sees neither the folder nor this program: it asks the starter, the starter asks the door, and the door
asks here. One serves every open copy of the game, and ends a minute after the last one.

Try it without an account: `go run ./standin --login` runs Tailscale's own test server on this
computer and prints its address. Start two copies of the game with `OC4_LINK_CONTROL` set to it, and
with a different `OC4_LINK_DIR` and `OC4_LINK_NAME` each, and open the sign-in address each shows: it
lets anyone in.

Who can join: whoever Tailscale lets reach this machine, that is the player's own network and the
people this machine is shared with. Nobody on the home network around it can, and of this computer
only the hosted game's port can be reached. The game's log goes to nobody (tsnet's own log upload
is off).
