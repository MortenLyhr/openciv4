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
//   sha256 = <64 hex digits>       empty: not installable from this build (a release fills it in)
//   unpack = zip                   the only kind so far
//   strip = 0                      leading folders of each name in the archive to drop
//   target = BUG Mod               the folder under Mods it goes to (a later mod may add to it)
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
		std::string section, id, name, version, platform = "any", url, sha256, unpack = "zip", target, home, licence;
		std::vector<std::string> needs, modIni; // (needs: the manifest's "requires")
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

	// The receipt in a mod folder that lists what was installed into it ("id<TAB>version<TAB>sha256").
	inline constexpr const char* kReceipt = "openciv4-installed.txt";

	// Whether an entry (this version) is installed under modsRoot.
	bool isInstalled(const ModEntry& entry, const std::filesystem::path& modsRoot);

	// Downloads, checks and unpacks an entry into modsRoot/target, after the entries it requires
	// (from `all`, for this platform) that are not installed yet.
	InstallResult install(const ModEntry& entry, const std::vector<ModEntry>& all, const std::filesystem::path& modsRoot, const Fetch& fetch);
}
