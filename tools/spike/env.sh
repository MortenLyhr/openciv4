# for the spike's runs: OC <arguments> runs this worktree's own Mac build, without a window
H=$HOME/Civ4-Native; W=$H/src/oc4-referee; B=${B:-$W/build/macos}; R=$H/testgames/server-runs/referee-spike; mkdir -p $R
export DYLD_LIBRARY_PATH=$B/gamecore OC4_UNLOCKED=1 OC4_MP_HERE=1 SDL_MAC_BACKGROUND_APP=1 OC4_DOCUMENTS=$R/docs
CIV="$HOME/Applications/Sikarugir/Civilization4.app/Contents/SharedSupport/prefix/drive_c/Program Files (x86)/Steam/steamapps/common/Sid Meier's Civilization IV Beyond the Sword"
OC() { "$B/bin/oc4core" --civ4 "$CIV" ${MOD:+--mod "$MOD"} "$@"; } # (MOD=<folder of a mod>)
