#pragma once
// The mods OpenCiv4 can install itself: a list (mods.ini) names each one's download, its SHA-256, how it is
// unpacked and the folder it goes to. Reading the list is all that is done here: the starter
// (apps/oc4start/install.go) downloads, checks and unpacks, under OpenCiv4's own folder
// (Documents/My Games/openciv4/Mods), never into the game's Mods folder, and only when the player says yes.
//
// mods.ini: one [section] per download.
//   [BUG Mod 4.4]
//   id = bug                       what "parts" names; one id may have a section per platform
//   name = BUG Mod                 shown in the menu
//   version = 4.4
//   platform = any                 or windows-x64, macos-arm64, linux-x64
//   url = https://...              https only (http too for kind = art, whose site may have nothing else: the
//                                  checksum tells the right file, and nothing of it is run)
//   sha256 = <64 hex digits>       empty: not installable from this build
//   unpack = zip                   or combine: no download, the downloads of `parts` unpacked together
//   parts = bug, bull              (combine) the ids whose downloads make this one, in that order
//   strip = 0                      leading folders of each name in the archive to drop
//   target = BUG Mod               the folder under Mods it goes to
//   writes = UserSettings          the folder of its own it saves its settings in, if it does
//   modini = NoCustomAssets = 1    a line for "<target>/<target>.ini" ([CONFIG])
//   core = <16 hex digits> 1.2  the mark of its game core's sources and a version to show (ModMark.h), for a
//                              download that has no Assets/CvGameCoreDLL.mark of its own
//   kind = art                     pictures and models laid over the game and any mod (AssetResolver::
//                                  addArtPack), in a folder CustomAssets; not a mod to be loaded
//   home = https://...             where it comes from, for the player
//   licence = GPL-2.0

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace oc4::mods
{
	struct ModEntry
	{
		std::string section, id, name, version, platform = "any", url, sha256, unpack = "zip", target, writes, core, home, licence;
		std::vector<std::string> parts, modIni;
		int strip = 0;
		bool art = false;
	};

	// The entries of a manifest; throws std::runtime_error naming the line of a mistake.
	std::vector<ModEntry> parseManifest(std::string_view text);

	// "windows-x64", "macos-arm64", "linux-x64" (what this build is).
	const char* thisPlatform();

	// The entries for this platform (platform "any" or thisPlatform()), in the manifest's order.
	std::vector<ModEntry> forThisPlatform(const std::vector<ModEntry>& all);

	// The mod folders under a Mods folder: each folder with an Assets folder, by name.
	std::vector<std::filesystem::path> modFolders(const std::filesystem::path& modsRoot);

	// A mod made for the original game's 32-bit core: Assets/CvGameCoreDLL.dll, and no core for this
	// system (coreFile, such as libCvGameCoreDLL-arm64.dylib). It plays on the game's own core.
	bool needs64BitCore(const std::filesystem::path& modFolder, const std::string& coreFile);
}
