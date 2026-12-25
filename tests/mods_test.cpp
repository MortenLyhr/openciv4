// Checks the list of mods (src/mods): the manifest's checks, the mod folders found, and the list the engine
// carries. (Installing them is the starter's: apps/oc4start/install_test.go.)

#include "mods/ModList.h"
#include "mods/ModMark.h"
#include "mods/Sha256.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

using namespace oc4::mods;
namespace fs = std::filesystem;

namespace
{
	int failures = 0;

	void check(bool ok, const char* what)
	{
		if (!ok)
		{
			std::printf("FAILED: %s\n", what);
			++failures;
		}
	}

	template <class F>
	bool throws(F f)
	{
		try
		{
			f();
		}
		catch (const std::exception&)
		{
			return true;
		}
		return false;
	}

	void writeFile(const fs::path& p, const std::string& data)
	{
		fs::create_directories(p.parent_path());
		std::ofstream(p, std::ios::binary) << data;
	}

}

int main()
{
	// The manifest
	const std::string manifest = R"(; a comment
[Base]
id = base
name = Base Mod
version = 1.0
url = https://example.org/base.zip
sha256 = SHA_BASE
target = Base Mod
modini = NoCustomAssets = 1

[Core for this system]
id = core
version = 2
platform = )" + std::string(thisPlatform()) + R"(
url = https://example.org/core.zip
sha256 = SHA_CORE
strip = 1
target = Base Mod

[Core elsewhere]
id = core
version = 2
platform = amiga-68k
url = https://example.org/core-amiga.zip
target = Base Mod
)";
	const std::string sixtyfour(64, '0');
	{
		std::string text = manifest;
		for (const char* key : { "SHA_BASE", "SHA_CORE" })
			text.replace(text.find(key), std::strlen(key), sixtyfour);
		const auto all = parseManifest(text);
		check(all.size() == 3, "three entries");
		check(all[0].name == "Base Mod" && all[0].platform == "any" && all[0].modIni.size() == 1, "the first entry's keys");
		check(all[1].strip == 1, "strip");
		check(forThisPlatform(all).size() == 2, "only this system's entries");
	}
	check(throws([] { parseManifest("[a]\nid = a\nurl = http://x/a.zip\ntarget = A\n"); }), "http refused");
	{
		const auto art = parseManifest("[a]\nid = a\nurl = https://x/a.zip\ntarget = A\nkind = art\n");
		check(art.size() == 1 && art[0].art, "pictures alone");
		const auto part = parseManifest("[a]\nid = a\nurl = https://x/a.zip\ntarget = A\nkind = part\n");
		check(part[0].part && !part[0].art, "a part of another");
		check(throws([] { parseManifest("[a]\nid = a\nurl = ftp://x/a.zip\ntarget = A\nkind = art\n"); }), "... and by nothing else");
		check(throws([] { parseManifest("[a]\nid = a\nurl = https://x/a.zip\ntarget = A\nkind = core\n"); }), "an unknown kind refused");
	}
	check(throws([] { parseManifest("[a]\nid = a\nurl = https://x/a.zip\ntarget = ../A\n"); }), "a target that leaves Mods refused");
	check(throws([] { parseManifest("[a]\nid = a\nurl = https://x/a.zip\ntarget = A\nsha256 = 12\n"); }), "a short checksum refused");
	check(throws([] { parseManifest("[a]\nid = a\nurl = https://x/a.zip\ntarget = A\ncolour = red\n"); }), "an unknown key refused");
	check(throws([] { parseManifest("id = a\n"); }), "a key before any section refused");

	check(throws([] { parseManifest("[a]\nid = a\nurl = https://x/a.zip\ntarget = A\ncore = 12 1.0\n"); }), "a short core mark refused");
	check(throws([] { parseManifest("[a]\nid = a\nunpack = combine\ntarget = A\n"); }), "combine without parts refused");
	check(throws([] { parseManifest("[a]\nid = a\nurl = https://x/a.zip\ntarget = A\nwrites = ../x\n"); }), "a settings folder elsewhere refused");
	{
		const auto all = parseManifest("[Both]\nid = both\nunpack = combine\nparts = bug, bull\ntarget = Both\nwrites = UserSettings\n");
		check(all[0].parts.size() == 2 && all[0].writes == "UserSettings", "a combine entry parses");
	}

	// Mod folders
	{
		const fs::path mods = fs::temp_directory_path() / ("oc4-mods-test-" + std::to_string(std::rand()));
		std::error_code ec;
		fs::remove_all(mods, ec);
		writeFile(mods / "Bull" / "Assets" / "libcore.dylib", "core");
		writeFile(mods / "Bull" / "Assets" / "CvGameCoreDLL.dll", "32");
		writeFile(mods / "Bug" / "Assets" / "bug.py", "bug");
		writeFile(mods / "None" / "readme.txt", "r");
		writeFile(mods / ".replaced" / "Assets" / "x", "x");
		check(modFolders(mods).size() == 2, "two mod folders listed");
		check(!needs64BitCore(mods / "Bull", "libcore.dylib"), "a mod with this system's core");
		check(needs64BitCore(mods / "Bull", "other.so"), "a mod with only the 32-bit core");
		check(!needs64BitCore(mods / "Bug", "libcore.dylib"), "a mod with no core");
		fs::remove_all(mods, ec);
	}

	// The marks two players' copies of a mod are compared by
	{
		const fs::path top = fs::temp_directory_path() / ("oc4-marks-test-" + std::to_string(std::rand()));
		const auto make = [&](const char* name, const char* core, const char* mark, const char* of) {
			const fs::path assets = top / name / "Assets";
			writeFile(assets / "Python" / "a.py", "one\ntwo\n");
			writeFile(assets / "XML" / "b.xml", "<b/>\n");
			writeFile(assets / (std::string(name) + ".lib"), core);
			if (mark)
				writeFile(assets / "CvGameCoreDLL.mark", "core = " + std::string(mark) + "\r\nversion = v " + mark[0] + "\r\nfile = " + Sha256::hex(of, std::strlen(of)) + "\r\n");
		};
		const auto marked = [&](const char* name) { return markMod(top / name, std::string(name) + ".lib"); };
		const auto differ = [&](const char* a, const char* b) {
			std::string out;
			for (const std::string& what : differences(marked(a), marked(b)))
				out += what + ";";
			check(differences(marked(b), marked(a)) == differences(marked(a), marked(b)), "the comparison is the same from both sides");
			return out;
		};
		const char *one = "1111111111111111", *two = "2222222222222222";
		make("mac", "mac core", one, "mac core");
		make("win", "win core", one, "win core");
		make("newer", "newer core", two, "newer core");
		make("swapped", "swapped core", one, "mac core");
		make("bare", "bare core", nullptr, "");
		make("bare2", "bare core", nullptr, "");
		check(marked("mac").core == one && marked("mac").coreVersion == "v 1", "a core's mark is read");
		check(differ("mac", "win").empty(), "one version on two systems is alike");
		check(differ("mac", "newer") == "core;", "two versions of a core differ");
		check(differ("mac", "swapped") == "core unknown;", "a mark does not count for a core put in later");
		check(differ("mac", "bare") == "core unknown;", "a core without a mark cannot be compared");
		check(differ("bare", "bare2").empty(), "one and the same core needs no mark");
		std::error_code ec;
		fs::remove(top / "bare2" / "Assets" / "bare2.lib", ec);
		check(differ("bare", "bare2") == "core;", "a core and none differ");
		// What installs of one version may differ in
		const fs::path win = top / "win" / "Assets";
		writeFile(win / "Python" / "a.py", "one\r\ntwo\r\n");
		writeFile(win / "Python" / "a.pyc", "x");
		writeFile(win / "Python" / ".DS_Store", "x");
		writeFile(win / "Art" / "c.dds", "x");
		writeFile(top / "win" / "UserSettings" / "o.ini", "mine");
		fs::rename(win / "XML", win / "xm", ec);
		fs::rename(win / "xm", win / "xml", ec);
		check(differ("mac", "win").empty(), "line ends, caches, art, settings and the case of names do not count");
		writeFile(win / "Python" / "a.py", "one\ntwo!\n");
		check(differ("mac", "win") == "scripts;", "another script");
		writeFile(win / "xml" / "new.xml", "<n/>");
		check(differ("mac", "win") == "scripts;data;", "another script and a file more");
		fs::remove_all(top, ec);
	}

	// The manifest the engine carries parses, and BUG's entry is complete
	{
		std::ifstream in(fs::path(OC4_SOURCE_DIR) / "apps" / "oc4core" / "mods.ini", std::ios::binary);
		const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		try
		{
			const auto all = parseManifest(text);
			const auto bug = std::find_if(all.begin(), all.end(), [](const ModEntry& e) { return e.id == "bug"; });
			check(bug != all.end() && bug->sha256.size() == 64 && bug->platform == "any", "mods.ini has BUG with its checksum");
			int bulls = 0;
			for (const ModEntry& e : all)
				bulls += e.id == "bull";
			check(bulls == 3, "mods.ini has BULL for three systems");
			const auto both = std::find_if(all.begin(), all.end(), [](const ModEntry& e) { return e.id == "bug-bull"; });
			const auto marble = std::find_if(all.begin(), all.end(), [](const ModEntry& e) { return e.id == "blue-marble"; });
			check(marble != all.end() && marble->art && marble->parts.size() == 4, "mods.ini has Blue Marble, of four downloads");
			for (const std::string& id : marble != all.end() ? marble->parts : std::vector<std::string>{})
				check(std::count_if(all.begin(), all.end(), [&](const ModEntry& e) { return e.id == id && e.part && e.sha256.size() == 64 && e.target == marble->target; }) == 1, "each of them on the list, as a part");
			check(both != all.end() && both->target == "BUG + BULL" && both->parts == std::vector<std::string>{ "bug", "bull" }, "mods.ini has BUG + BULL");
		}
		catch (const std::exception& e)
		{
			std::printf("  %s\n", e.what());
			check(false, "mods.ini parses");
		}
	}

	if (failures == 0)
		std::printf("mods: all checks passed\n");
	return failures == 0 ? 0 : 1;
}
