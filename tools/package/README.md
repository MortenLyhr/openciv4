# Release packages

`.github/workflows/release.yml` builds Windows x64, macOS arm64 and Linux x86-64, runs the tests,
packs each with [Velopack](https://velopack.io) and publishes one GitHub pre-release. Run it from the
Actions tab with a version, or push a tag `v<version>-unofficial.<n>`. Versions are SemVer 2.

| System | Made by | Velopack's output |
| --- | --- | --- |
| Windows | `tools/make-demo.ps1 -NoZip` (as the demo zip, unzipped) | `Setup.exe`, `Portable.zip` |
| macOS | `make-macos-app.sh` (`OpenCiv4.app`: Python 2.7, FFmpeg inside; SDL3 is linked in) | `Setup.pkg`, `Portable.zip` |
| Linux | `make-linux-dir.sh` (one folder, libraries beside the engine) | `.AppImage` |

Each also gets the update feed (`releases.<channel>.json` and the `.nupkg`; channels `win`, `osx`,
`linux`) and, when it builds, BULL-x64's game core as `bull-x64-<platform>.zip`, whose SHA-256 goes
into the package's `mods.ini` for the menu's installer.

- `build-ffmpeg-macos.sh`: FFmpeg for macOS, LGPL, only the Bink decoders; the source is checked
  against FFmpeg's signature. Windows and Linux use BtbN's LGPL builds, as `build.yml` does.
- `bundle_macos.py`: copies every library the app's code loads from outside the system into
  `Contents/MacOS` and points the code at it (`@rpath`); signs ad hoc.
- `macos.entitlements`: what the hardened runtime vpk signs with must allow (a mod's game
  core through `DYLD_LIBRARY_PATH`; libraries signed ad hoc).
- `fill_mods_ini.py`: puts a built BULL zip's address and checksum into `mods.ini`.
- `release-notes.md`: the release's text.

## Updates

The packages start `oc4start`, which locks the game in, looks for updates for it (it runs
`oc4core --update-check` and `--update-for`) and answers the installer. A build needs Go for it, and vpk
`oc4start` as its main program.

`release.yml` of this branch makes the multiplayer test: pack id `OpenCiv4MP`, channels `win-mp`, `osx-mp` and
`linux-mp`, tags `v<version>-unofficial.mp.<n>`. It installs beside the ordinary OpenCiv4 and neither updates to the
other. They share saves, settings and mods (`Documents/My Games/openciv4`). Its notes are `release-notes-mp.md`.
BULL is not built here: `mods.ini` names BULL-x64's own release.

A build made with `-DOC4_VELOPACK_DIR=<velopack_libc>` updates itself: `oc4core --update` asks
the GitHub releases of `OC4_UPDATE_REPO` (pre-releases too) for a newer version of its channel,
downloads it and restarts into it. The workflow sets `OC4_UPDATE_REPO` to the repository it runs in,
or to its `feed` input. A build without Velopack says it cannot update.

What Velopack does not do here, or not yet:
- macOS: the app is signed ad hoc and not notarized (that needs an Apple Developer account and its
  keys as CI secrets: vpk's `--signAppIdentity`, `--signInstallIdentity`, `--notaryProfile`).
  Updates into `/Applications` may ask for an administrator's password.
- Linux: an AppImage only (no .deb or .rpm). It needs FUSE 2 to run, or `--appimage-extract`.
- Windows: not signed (SmartScreen warns).

## Moving the feed to another repository

Installed copies look for updates where they were built to look. The fork's builds look at the
fork. When bssth/openciv4 publishes releases with this workflow, its builds look at bssth/openciv4
(the default of `OC4_UPDATE_REPO`, and what the workflow sets when it runs there). To move copies
installed from the fork:

1. bssth/openciv4 runs this workflow once, so its releases have Velopack packages (same pack id
   `OpenCiv4`, same channels).
2. The fork runs it one last time with `feed: https://github.com/bssth/openciv4` and a version
   below upstream's first one (for example `0.5.0-unofficial.9` before upstream's `0.5.0`).
   Copies that update to it look at bssth/openciv4 from then on.
3. The fork's release notes point to upstream, and its releases are taken down after a while.
