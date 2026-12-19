#pragma once
// The mods OpenCiv4 can install itself: a manifest (mods.ini) names each one's download, its
// SHA-256, how it is unpacked and the folder it goes to. Mods are installed under OpenCiv4's own
// folder (Documents/My Games/openciv4/Mods), never into the game's Mods folder, and are only
// downloaded when the player asks, from the place the manifest names.
//
// mods.ini: one [section] per download.
//   [BUG Mod 4.4]
//   id = bug                       what "requires" names; one id may have a section per platform
//   name = BUG Mod                 shown in the menu
//   version = 4.4
//   platform = any                 or windows-x64, macos-arm64, linux-x64
//   url = https://...              https only
//   file = bull-x64-macos-arm64.zip  the download's file name (else the url's last part, if a .zip):
//                                  a picked zip of that name is this mod when the list has no sha256
//   sha256 = <64 hex digits>       empty: not installable from this build (a release fills it in)
//   unpack = zip                   or combine: no download, the folders of `parts` copied together
//   parts = bug, bull              (combine) the ids whose folders make this one, in that order
//   strip = 0                      leading folders of each name in the archive to drop
//   target = BUG Mod               the folder under Mods it goes to
//   requires = bug                 ids installed first
//   modini = NoCustomAssets = 1    a line for "<target>/<target>.ini" ([CONFIG]), written once
//   home = https://...             where it comes from, for the player
//   licence = GPL-2.0

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace oc4::mods
{
	struct ModEntry
	{
		std::string section, id, name, version, platform = "any", url, file, sha256, unpack = "zip", target, home, licence;
		std::vector<std::string> needs, parts, modIni; // (needs: the manifest's "requires")
		int strip = 0;
	};

	// The entries of a manifest; throws std::runtime_error naming the line of a mistake.
	std::vector<ModEntry> parseManifest(std::string_view text);

	// "windows-x64", "macos-arm64", "linux-x64" (what this build is).
	const char* thisPlatform();

	// The entries for this platform (platform "any" or thisPlatform()), in the manifest's order.
	std::vector<ModEntry> forThisPlatform(const std::vector<ModEntry>& all);

	// Downloads url to a file; false with a reason if it could not.
	using Fetch = std::function<bool(const std::string& url, const std::filesystem::path& to, std::string& error)>;

	// The download through curl (Windows 10+, macOS and Linux have it), run without a shell.
	bool curlFetch(const std::string& url, const std::filesystem::path& to, std::string& error);

	struct InstallResult
	{
		bool ok = false;
		std::string message;
		std::filesystem::path folder; // the mod's folder (for --mod) when ok
	};

	// The receipt in a mod folder that lists what was installed into it ("id<TAB>version<TAB>sha256";
	// for a combine entry its parts' checksums in their order, with "+" between them).
	inline constexpr const char* kReceipt = "openciv4-installed.txt";

	// Whether an entry is installed under modsRoot: not at all, from other files than the list has now
	// (another version, or a download with another checksum, as a release's new BULL; for a combine
	// entry one of its parts', and one whose receipt does not say), or as the list has it.
	enum class InstallState
	{
		None,
		Old,
		Current
	};
	InstallState installState(const ModEntry& entry, const std::vector<ModEntry>& all, const std::filesystem::path& modsRoot);

	// Downloads, checks and unpacks an entry into modsRoot/target, after the entries it requires
	// (from `all`, for this platform) that are not installed yet. With `zip`, that file is unpacked
	// instead of a download: it must match the entry's SHA-256 if the list has one (a build
	// without, such as BULL's before a release, takes the file the player gives). A combine entry
	// installs its parts that are not installed yet, then copies their folders into its own.
	InstallResult install(const ModEntry& entry, const std::vector<ModEntry>& all, const std::filesystem::path& modsRoot, const Fetch& fetch,
		const std::filesystem::path& zip = {});

	// A zip the player picked: a known mod's (by its SHA-256, or by its file name when the list has no
	// SHA-256 for it, as BULL's before a release) installs as that entry; any other is
	// a mod folder of its own, named after the zip, when its Assets folder is at the top or in the
	// one folder at the top (then named after that folder).
	InstallResult installZip(const std::filesystem::path& zip, const std::vector<ModEntry>& all, const std::filesystem::path& modsRoot);

	// The mod folders under a Mods folder: each folder with an Assets folder, by name.
	std::vector<std::filesystem::path> modFolders(const std::filesystem::path& modsRoot);

	// A mod made for the original game's 32-bit core: Assets/CvGameCoreDLL.dll, and no core for this
	// system (coreFile, such as libCvGameCoreDLL-arm64.dylib). It plays on the game's own core.
	bool needs64BitCore(const std::filesystem::path& modFolder, const std::string& coreFile);
}
