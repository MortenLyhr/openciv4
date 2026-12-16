#pragma once
// Self-update of an installed release (Velopack: https://velopack.io). Built in only when CMake is
// given OC4_VELOPACK_DIR; otherwise these do nothing and --update says so.

#include <string>

namespace oc4::host
{
	// Velopack's start: first thing in the program. On Windows the installer runs the program with
	// hook arguments (install, update, uninstall), which this answers and then exits.
	void startUpdates();

	// --update: looks for a newer release in the update feed (OC4_UPDATE_REPO's GitHub releases,
	// pre-releases included), downloads it, and restarts into it. Returns the exit code.
	int updateNow();

	// The main menu's notice: once, in the background, the update feed is asked for a newer release
	// (an installed release build only; elsewhere, or with no network, nothing is found). Never
	// waits: until the answer comes, and when there is none, updateAvailable() is empty.
	void checkForUpdateLater();
	// The newer release's version, once found ("" until then, or when there is none).
	std::string updateAvailable();

	// This copy's own version, when it was installed or unpacked from a release; "" for a build from
	// source. Reads the package's files only, not the network.
	const std::string& installedVersion();
}
