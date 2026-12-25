#pragma once
// Self-update of an installed release (Velopack: https://velopack.io). Built in only when CMake is
// given OC4_VELOPACK_DIR; otherwise these do nothing and --update says so.
//
// A game has no network and may not write where its own program is (apps/oc4start). So the starter runs this
// program by itself for it, with --update-check and --update-for, and the menu asks the starter.

#include <string>

namespace oc4::host
{
	// On Windows the installer runs the program with hook arguments (install, update, uninstall),
	// which Velopack answers here and then exits. With any others this does nothing.
	void answerInstaller(int argc, wchar_t** argv);

	// --update, --update-for: looks for a newer release in the update feed (OC4_UPDATE_REPO's GitHub
	// releases, pre-releases included), downloads it, and restarts into it once this program, or the
	// one of the process id given, has ended. Returns the exit code.
	int updateNow(int waitFor = 0);
	// --update-check: prints "newer\t<version>" when there is one. Returns the exit code.
	int updateCheck();

	// This copy's own version, when it was installed or unpacked from a release; "" for a build from
	// source. Reads the package's files only, not the network. (Locked in: as the starter says.)
	const std::string& installedVersion();

	// The main menu's notice: the starter is asked, in the background, whether there is a newer
	// release. Until the answer comes, and when there is none, updateAvailable() is empty.
	void checkForUpdateLater();
	std::string updateAvailable();
}
