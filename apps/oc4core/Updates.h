#pragma once
// Self-update of an installed release (Velopack: https://velopack.io). Built in only when CMake is
// given OC4_VELOPACK_DIR; otherwise these do nothing and --update says so.

namespace oc4::host
{
	// Velopack's start: first thing in the program. On Windows the installer runs the program with
	// hook arguments (install, update, uninstall), which this answers and then exits.
	void startUpdates();

	// --update: looks for a newer release in the update feed (OC4_UPDATE_REPO's GitHub releases,
	// pre-releases included), downloads it, and restarts into it. Returns the exit code.
	int updateNow();
}
