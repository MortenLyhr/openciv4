**OpenCiv4 Multiplayer Test.** An unofficial build of [OpenCiv4](https://github.com/bssth/openciv4) for trying out
multiplayer with friends, made by this repository's release workflow from commit {COMMIT}. It is a test:
expect faults, and please tell us about them at https://github.com/{REPO}/issues, not upstream.

**It is a program of its own.** It installs beside the ordinary OpenCiv4 and neither changes the other. An
ordinary beta never updates to this one. The two use the same saves, settings and mods. It holds everything that is
in beta.11. You need Civilization IV: Beyond the Sword (3.19) installed: these builds carry no game files.

## Download

| System | Install (updates itself) | Or unpack and run |
| --- | --- | --- |
| Windows 10/11, 64-bit | `OpenCiv4MP-win-mp-Setup.exe` | `OpenCiv4MP-win-mp-Portable.zip` |
| macOS 13.3+, Apple Silicon | `OpenCiv4MP-osx-mp-Setup.pkg` | `OpenCiv4MP-osx-mp-Portable.zip` |
| Linux x86-64 (glibc 2.39+, Vulkan) | — | `OpenCiv4MP-linux-mp.AppImage` (make it executable) |

The files are under Assets below. The `.nupkg` and `releases.*.json` files are for installed copies: no need to download them.

**Not signed.** Windows SmartScreen warns ("More info", then "Run anyway"). macOS says it cannot check the app:
System Settings → Privacy & Security → "Open Anyway". The Mac installer does not start the game.

## How to play together

**Everyone needs this same version, {VERSION}**, and the same mod, if you use one. The main menu's corner shows
the version. Windows, Mac and Linux can play together.

**The host:**
1. Main menu → **Multiplayer**.
2. Choose how many people play (2 to 8), how long to wait for someone who drops out, how many votes let the computer play for
   them sooner, and a time limit for turns if you want one.
3. **Host a New Game** or **Host a Saved Game**. Say yes when OpenCiv4 asks whether others may join.
4. Copy the address it shows, and send it to the others.

**The others:** main menu → **Multiplayer**, paste the address, **Join**.

**How you reach each other:**

- **In one home:** works as it is. Windows may ask whether OpenCiv4 may be reached: allow it for private networks.
- **Over the internet, with Tailscale built in:** turn on "Friends over the Internet (Tailscale)" before you host. The first
  time, each player signs in once in the browser with a free [Tailscale](https://tailscale.com) account. Then the host shares
  the game with the others, also once: on Tailscale's [Machines page](https://login.tailscale.com/admin/machines) find the one whose name
  begins with `civ4-`, choose **Share**, and send the link to your friends. **We have not been able to try this part with real
  accounts in two homes. Whether it works for you is what we most want to hear.**
- **Over the internet, another way:** a private network you already use (the Tailscale app, ZeroTier and others) works as if you were
  in one home. Opening a port on your router (TCP 2056) works too, but then anybody can knock: we advise against it.

**While you play**, a small box on the left shows everyone's connection (the time to them and back) and who is waited for.

- **Someone drops out?** The game stands still and shows how long they are waited for. You can vote to let the computer play for them.
  They come back from the main menu and get their civilization back as it is then.
- **The host drops out?** Another player's computer takes over.
- **The games no longer the same?** They are put right by themselves, without loading.
- The Pause key, or the button in the box, pauses for everyone.
- Every player has a save of each turn, so one computer alone cannot lose the game.

## Every game runs locked in

Also when you play alone. The game can use its own files, draw and play sound, but it has no way to your other files, to other
programs or to the network. A small program outside it does that part and asks you. A mod is asked about once,
and again when its files change. **On Linux this is not done yet:** the program says so and asks whether to go on.

## Please report

Choose main menu → **Multiplayer** → **Report a Problem** after it happened. It makes one zip and opens its folder. **Nothing is sent.**
Attach the zip to [an issue]({ISSUES}) and write:

1. what happened, and what you expected
2. about when, and which turn
3. how many played, who hosted, and how you were connected (one home, Tailscale, another way)

In the zip are the game's logs, what differed if the games were no longer the same, and your last multiplayer
save. Your own folder's name and the players' addresses are taken out of the texts, but the save has the players' names. An
issue is public: look through it first. If several of you can send a report of the same game, all of them help.

**It helps just as much to hear that it worked**: how many you were, which systems, how many turns.

## What has been tried, and what not

- Tried: copies of the game playing each other by themselves, on a Mac and a Windows PC, in one home. Dropping out, coming back, a lost
  host, slow and broken links, BUG and BUG + BULL.
- Not tried: real people in different homes, Tailscale with real accounts, Linux in a shared game, more than four players for long.
- It does not play together with the original game.
- The other players' computers know the whole map, as each runs the whole game. It is meant for friends.

**Mods:** BUG, BULL and both together install from the menu's "Load a Mod" page. BULL is the
[BULL-x64](https://github.com/MortenLyhr/BULL-x64) release (GPL-2.0, its source at that link).

**Who made it:** bssth made OpenCiv4 and its multiplayer base. mickmik did most of the work on top of that, and
vibecodeur33 is an author on part of it.

Version {VERSION}.
