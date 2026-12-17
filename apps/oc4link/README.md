# oc4link

Multiplayer with friends over the Internet, through [Tailscale](https://tailscale.com), without its
app and without opening a port at home. `oc4core` starts this program by itself when it lies beside
it, and shows the sign-in the first time. The game's own link stays plain TCP: this carries it.

Build (Go 1.27.4 or newer; no C compiler needed), and put the program beside `oc4core`:

    cd apps/oc4link
    CGO_ENABLED=0 go build -trimpath -ldflags "-s -w" -o ../../build/Release/bin/oc4link .

On Windows the program is `oc4link.exe`. Without it the game has no Tailscale switch.

Try it without an account: `go run ./standin --login` runs Tailscale's own test server on this
computer and prints its address. Start two copies of the game with `OC4_LINK_CONTROL` set to it and
with a different `OC4_LINK_DIR` each, and open the sign-in address each shows: it lets anyone in.

Who can join: whoever Tailscale lets reach this machine, that is the player's own network and the
people this machine is shared with. Nobody on the home network around it can, and of this computer
only the hosted game's port can be reached. The game's log goes to nobody (tsnet's own log upload
is off).
