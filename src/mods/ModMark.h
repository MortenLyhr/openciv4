#pragma once
// What a multiplayer game compares of a mod: two copies that could play another game than each other differ
// here, on any two systems, and two installs of one version do not.
//
// Compared: the mod's game core, its scripts (Assets, *.py) and its data (Assets, *.xml, *.ini, *.cfg),
// without line ends and the case of names. Not compared: what is only seen or heard, caches, hidden files,
// and all outside Assets (the player's settings, logs; and the mod's own .ini, which OpenCiv4 does not read).
//
// A core is another file on each system, and each time it is built. So a file beside it says what it was built
// from, Assets/CvGameCoreDLL.mark (tools/core-mark.cmake writes it, or the starter for a mod of mods.ini):
//   core = <16 hex digits>     the mark of its sources
//   version = cea02d2          for the player to read
//   file = <64 hex digits>     the SHA-256 of the library it speaks of (more of them: more lines)
// It counts only for the library it names: a core put in its place has no mark. Cores without one are alike
// only when they are the same file.

#include <filesystem>
#include <string>
#include <vector>

namespace oc4::mods
{
	struct ModMark
	{
		std::string coreFile; // SHA-256 of the mod's own game core for this system; empty: it has none
		std::string core, coreVersion; // what its mark says; empty: no mark for this library
		std::string scripts, data;
	};

	// (coreFile: this system's, such as libCvGameCoreDLL-arm64.dylib)
	ModMark markMod(const std::filesystem::path& modFolder, const std::string& coreFile);

	// What differs, none when the two play together: "core", "core unknown" (they are other files and not
	// both marked), "scripts", "data".
	std::vector<std::string> differences(const ModMark& a, const ModMark& b);
}
