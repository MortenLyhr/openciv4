**An unofficial build** of [OpenCiv4](https://github.com/bssth/openciv4), made by this repository's
release workflow from commit {COMMIT}. It is temporary: it comes down once the official repository
publishes builds for these systems. Report problems with it at https://github.com/{REPO}/issues,
not upstream.

You need Civilization IV: Beyond the Sword (3.19) installed: these builds carry no game files.

| System | Install | Or unpack and run |
| --- | --- | --- |
| Windows 10/11, 64-bit | `OpenCiv4-win-Setup.exe` | `OpenCiv4-win-Portable.zip` |
| macOS 13+, Apple Silicon | `OpenCiv4-osx-Setup.pkg` | `OpenCiv4-osx-Portable.zip` |
| Linux x86-64 (glibc 2.39+, Vulkan) | — | `OpenCiv4.AppImage` (make it executable) |

**Not signed.** Windows SmartScreen warns ("More info", then "Run anyway"). macOS says it cannot
check the app: open it once with right-click → Open, or System Settings → Privacy & Security →
"Open Anyway".

**Finding the game.** On Windows the game is found by itself (its registry key, or Steam). On macOS
and Linux, not yet: start the program with the game's folder, the one with `Assets`, `Warlords` and
`Beyond the Sword`:

    /Applications/OpenCiv4.app/Contents/MacOS/oc4core --civ4 "<Beyond the Sword folder>" --menu
    ./OpenCiv4.AppImage --civ4 "<Beyond the Sword folder>" --menu

or set `OC4_CIV4_DIR` to it.

**Updates.** `oc4core --update` installs a newer release of this build, if there is one.

**Mods.** BUG 4.4 and BULL-x64's game core (built here from https://github.com/MortenLyhr/BULL-x64,
GPL-2.0, its source at that link) install from the menu's "Load a Mod" page in builds that have it.
BUG itself is downloaded from its own site when you ask, not carried here.

**Known gaps.**
- Only the macOS build has been played before release. The Windows and Linux builds pass the
  tests but have not been played by whoever made this release: please say how they do.
- BULL-x64 has been played on macOS only.

Version {VERSION}.
