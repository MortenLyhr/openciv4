// Checks the mod installer (src/mods): SHA-256 against the FIPS 180-4 examples, the manifest's
// checks, unpacking zips (stored and deflated entries, strip, unsafe names refused), and installing
// a mod and the mod it requires with a download that copies a local file.

#include "mods/ModInstaller.h"
#include "mods/Sha256.h"
#include "mods/Zip.h"

#include <zlib.h>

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

	void put16(std::string& s, uint32_t v) { s += char(v & 0xff), s += char((v >> 8) & 0xff); }
	void put32(std::string& s, uint32_t v) { put16(s, v & 0xffff), put16(s, v >> 16); }

	// A zip of the files given (name -> content), the odd ones deflated.
	std::string makeZip(const std::vector<std::pair<std::string, std::string>>& files)
	{
		std::string out, dir;
		int i = 0;
		for (const auto& [name, content] : files)
		{
			const bool packIt = (i++ % 2) == 1 && !content.empty();
			std::string packed = content;
			if (packIt)
			{
				z_stream s{};
				deflateInit2(&s, 9, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
				packed.resize(deflateBound(&s, uLong(content.size())));
				s.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(content.data()));
				s.avail_in = uInt(content.size());
				s.next_out = reinterpret_cast<Bytef*>(packed.data());
				s.avail_out = uInt(packed.size());
				deflate(&s, Z_FINISH);
				packed.resize(s.total_out);
				deflateEnd(&s);
			}
			const uint32_t crc = uint32_t(crc32(0, reinterpret_cast<const Bytef*>(content.data()), uInt(content.size())));
			const uint32_t offset = uint32_t(out.size());
			put32(out, 0x04034b50), put16(out, 20), put16(out, 0), put16(out, packIt ? 8 : 0), put32(out, 0);
			put32(out, crc), put32(out, uint32_t(packed.size())), put32(out, uint32_t(content.size()));
			put16(out, uint16_t(name.size())), put16(out, 0);
			out += name + packed;
			put32(dir, 0x02014b50), put16(dir, 20), put16(dir, 20), put16(dir, 0), put16(dir, packIt ? 8 : 0), put32(dir, 0);
			put32(dir, crc), put32(dir, uint32_t(packed.size())), put32(dir, uint32_t(content.size()));
			put16(dir, uint16_t(name.size())), put16(dir, 0), put16(dir, 0), put16(dir, 0), put16(dir, 0), put32(dir, 0), put32(dir, offset);
			dir += name;
		}
		const uint32_t dirOffset = uint32_t(out.size());
		out += dir;
		put32(out, 0x06054b50), put16(out, 0), put16(out, 0), put16(out, uint16_t(files.size())), put16(out, uint16_t(files.size()));
		put32(out, uint32_t(dir.size())), put32(out, dirOffset), put16(out, 0);
		return out;
	}

	void writeFile(const fs::path& p, const std::string& data)
	{
		fs::create_directories(p.parent_path());
		std::ofstream(p, std::ios::binary) << data;
	}

	bool isInstalled(const ModEntry& e, const std::vector<ModEntry>& all, const fs::path& modsRoot) { return installState(e, all, modsRoot) == InstallState::Current; }

	std::string readFile(const fs::path& p)
	{
		std::ifstream in(p, std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}

	// A text file the installer writes has the system's line ends (\r\n on Windows): compared without '\r'.
	std::string readText(const fs::path& p)
	{
		std::string s = readFile(p);
		std::erase(s, '\r');
		return s;
	}
}

int main()
{
	// SHA-256 (FIPS 180-4's examples, and one that crosses a block)
	check(Sha256::hex("", 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "sha256 of nothing");
	check(Sha256::hex("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256 of abc");
	const char* two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
	check(Sha256::hex(two, std::strlen(two)) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1", "sha256 of two blocks");
	{
		Sha256 sha;
		const std::string a(1000, 'a');
		for (int i = 0; i < 1000; ++i)
			sha.update(a.data(), a.size());
		const auto d = sha.finish();
		check(d[0] == 0xcd && d[1] == 0xc7 && d[31] == 0xd0, "sha256 of a million a's, fed in parts");
	}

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
requires = base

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
		check(all[1].strip == 1 && all[1].needs.size() == 1 && all[1].needs[0] == "base", "strip and requires");
		check(forThisPlatform(all).size() == 2, "only this system's entries");
	}
	check(throws([] { parseManifest("[a]\nid = a\nurl = http://x/a.zip\ntarget = A\n"); }), "http refused");
	check(throws([] { parseManifest("[a]\nid = a\nurl = https://x/a.zip\ntarget = ../A\n"); }), "a target that leaves Mods refused");
	check(throws([] { parseManifest("[a]\nid = a\nurl = https://x/a.zip\ntarget = A\nsha256 = 12\n"); }), "a short checksum refused");
	check(throws([] { parseManifest("[a]\nid = a\nurl = https://x/a.zip\ntarget = A\ncolour = red\n"); }), "an unknown key refused");
	check(throws([] { parseManifest("id = a\n"); }), "a key before any section refused");

	// Zip names
	check(ZipReader::safeRelative("Assets/Python/a.py", 0) == fs::path("Assets") / "Python" / "a.py", "a plain name");
	check(ZipReader::safeRelative("Top/Assets/a.py", 1) == fs::path("Assets") / "a.py", "strip 1");
	check(ZipReader::safeRelative("Top/", 1).empty(), "the stripped folder itself");
	check(throws([] { ZipReader::safeRelative("../evil.py", 0); }), ".. refused");
	check(throws([] { ZipReader::safeRelative("Assets/../../evil.py", 0); }), ".. inside refused");
	check(throws([] { ZipReader::safeRelative("/etc/evil", 0); }), "an absolute name refused");
	check(throws([] { ZipReader::safeRelative("C:/evil", 0); }), "a drive refused");

	const fs::path root = fs::temp_directory_path() / ("oc4-mods-test-" + std::to_string(std::rand()));
	std::error_code ec;
	fs::remove_all(root, ec);

	// Unpacking
	{
		const std::string big(100000, 'x');
		writeFile(root / "a.zip", makeZip({ { "Assets/", "" }, { "Assets/one.txt", "one" }, { "Assets/Sub/two.txt", big }, { "Info/three.txt", "three" } }));
		ZipReader zip(root / "a.zip");
		check(zip.entries().size() == 4, "four entries read");
		zip.extractAll(root / "out");
		check(readFile(root / "out" / "Assets" / "one.txt") == "one", "a stored file");
		check(readFile(root / "out" / "Assets" / "Sub" / "two.txt") == big, "a deflated file");
		writeFile(root / "evil.zip", makeZip({ { "ok.txt", "ok" }, { "../evil.txt", "evil" } }));
		check(throws([&] { ZipReader(root / "evil.zip").extractAll(root / "evil"); }), "a zip that climbs out refused");
		check(!fs::exists(root / "evil.txt"), "nothing written outside");
		std::string broken = readFile(root / "a.zip");
		broken[81] ^= 0x55; // ("one": after the folder's header (37 bytes) and its own (30 + 14))
		writeFile(root / "broken.zip", broken);
		check(throws([&] { ZipReader(root / "broken.zip").extractAll(root / "broken"); }), "a damaged zip refused");
		writeFile(root / "not.zip", "hello");
		check(throws([&] { ZipReader z(root / "not.zip"); }), "not a zip");
	}

	// Installing: the core requires the base, so asking for the core installs both
	{
		const std::string baseZip = makeZip({ { "Assets/base.py", "base" }, { "Info/readme.txt", "hello" } });
		const std::string coreZip = makeZip({ { "core-build/Assets/core.lib", "core" }, { "core-build/Assets/base.py", "core's base" } });
		std::map<std::string, std::string> server{ { "https://example.org/base.zip", baseZip }, { "https://example.org/core.zip", coreZip } };
		std::vector<std::string> fetched;
		const Fetch fetch = [&](const std::string& url, const fs::path& to, std::string& error) {
			fetched.push_back(url);
			if (!server.count(url))
			{
				error = "404";
				return false;
			}
			writeFile(to, server[url]);
			return true;
		};
		std::string text = manifest;
		text.replace(text.find("SHA_BASE"), 8, Sha256::hex(baseZip.data(), baseZip.size()));
		text.replace(text.find("SHA_CORE"), 8, Sha256::hex(coreZip.data(), coreZip.size()));
		const auto all = parseManifest(text);
		const auto here = forThisPlatform(all);
		const fs::path mods = root / "Mods";
		check(!isInstalled(here[1], all, mods), "not installed at first");
		const InstallResult r = install(here[1], all, mods, fetch);
		check(r.ok, "installed");
		if (!r.ok)
			std::printf("  %s\n", r.message.c_str());
		check(fetched.size() == 2 && fetched[0] == "https://example.org/base.zip", "the base first");
		check(readFile(mods / "Base Mod" / "Assets" / "core.lib") == "core", "the core's file, folder stripped");
		check(readFile(mods / "Base Mod" / "Assets" / "base.py") == "core's base", "the later mod's file wins");
		check(readText(mods / "Base Mod" / "Base Mod.ini") == "[CONFIG]\nNoCustomAssets = 1\n", "the mod's ini");
		check(isInstalled(here[0], all, mods) && isInstalled(here[1], all, mods), "both installed");
		check(!fs::exists(mods / ".downloads" / "base-any.zip") && !fs::exists(mods / ".unpacking-core"), "no leftovers");

		fetched.clear();
		check(install(here[1], all, mods, fetch).ok && fetched.size() == 1, "again: only the core, the base is there");

		server["https://example.org/base.zip"] = makeZip({ { "Assets/base.py", "tampered" } });
		const InstallResult bad = install(here[0], all, root / "Mods2", fetch);
		check(!bad.ok && bad.message.find("SHA-256") != std::string::npos, "a download with another checksum refused");
		check(!fs::exists(root / "Mods2" / "Base Mod" / "Assets" / "base.py"), "and nothing unpacked");

		ModEntry unsummed = here[0];
		unsummed.sha256.clear();
		check(!install(unsummed, all, root / "Mods3", fetch).ok, "an entry without a checksum is not installed");
	}

	// A zip the player gives, a mod made of two others, and a zip picked from anywhere
	{
		const std::string bugZip = makeZip({ { "Assets/bug.py", "bug" }, { "Assets/shared.xml", "bug's" }, { "UserSettings/a.ini", "a" } });
		const std::string bullZip = makeZip({ { "Assets/libcore.dylib", "core" }, { "Assets/shared.xml", "bull's" }, { "Assets/CvGameCoreDLL.dll", "32" } });
		std::map<std::string, std::string> server{ { "https://example.org/bug.zip", bugZip } };
		const Fetch fetch = [&](const std::string& url, const fs::path& to, std::string& error) {
			if (!server.count(url))
			{
				error = "404";
				return false;
			}
			writeFile(to, server[url]);
			return true;
		};
		const std::string text = "[Bug]\nid = bug\nname = Bug\nversion = 1\nurl = https://example.org/bug.zip\nsha256 = " + Sha256::hex(bugZip.data(), bugZip.size()) +
			"\ntarget = Bug\nmodini = NoCustomAssets = 1\n"
			"[Bull]\nid = bull\nname = Bull\nversion = 2\nurl = https://example.org/releases\nfile = bull-test.zip\ntarget = Bull\n"
			"[Both]\nid = both\nname = Both\nversion = 1 + 2\nunpack = combine\nparts = bug, bull\ntarget = Bug + Bull\nmodini = NoCustomAssets = 1\n";
		const auto all = parseManifest(text);
		const fs::path mods = root / "Combine";
		check(all[2].unpack == "combine" && all[2].parts.size() == 2, "a combine entry parses");
		check(throws([] { parseManifest("[a]\nid = a\nunpack = combine\ntarget = A\n"); }), "combine without parts refused");

		const InstallResult notYet = install(all[2], all, mods, fetch);
		check(!notYet.ok && notYet.message.find("Choose a Zip File") != std::string::npos, "Bull has no download yet: say how");
		check(isInstalled(all[0], all, mods), "but Bug, which it could download, is in");

		writeFile(root / "bull.zip", bullZip);
		check(install(all[1], all, mods, fetch, root / "bull.zip").ok, "Bull from the zip given, without a checksum in the list");
		check(isInstalled(all[1], all, mods) && readFile(mods / "Bull" / "Assets" / "libcore.dylib") == "core", "Bull installed alone");

		const InstallResult both = install(all[2], all, mods, fetch);
		check(both.ok, "Bug + Bull from the two installed folders");
		check(readFile(mods / "Bug + Bull" / "Assets" / "bug.py") == "bug" && readFile(mods / "Bug + Bull" / "Assets" / "libcore.dylib") == "core", "both halves");
		check(readFile(mods / "Bug + Bull" / "Assets" / "shared.xml") == "bull's", "the later part wins");
		check(!fs::exists(mods / "Bug + Bull" / "Bug.ini") && fs::exists(mods / "Bug + Bull" / "Bug + Bull.ini"), "its own ini, not Bug's");
		check(isInstalled(all[2], all, mods), "Bug + Bull installed"); check(fs::exists(mods / "Bug" / "Assets" / "bug.py"), "and the separate folders stay");

		// installed again (a newer core, or over a broken copy): the player's settings stay, the rest is put back
		check(readFile(mods / "Bug + Bull" / "UserSettings" / "a.ini") == "a", "the settings it comes with, at first");
		for (const char* mod : { "Bug", "Bug + Bull" })
		{
			const ModEntry& again = all[mod == std::string("Bug") ? 0 : 2];
			const fs::path folder = mods / mod;
			writeFile(folder / "UserSettings" / "a.ini", "mine");
			writeFile(folder / "UserSettings" / "own" / "b.txt", "my own");
			writeFile(folder / "Assets" / "bug.py", "old");
			check(install(again, all, mods, fetch).ok, "installed again");
			check(readFile(folder / "UserSettings" / "a.ini") == "mine", "the player's settings stay");
			check(readFile(folder / "UserSettings" / "own" / "b.txt") == "my own", "and what the mod wrote there");
			check(readFile(folder / "Assets" / "bug.py") == "bug", "the mod's other files are put back");
		}
		fs::remove(mods / "Bug + Bull" / "UserSettings" / "a.ini");
		check(install(all[2], all, mods, fetch).ok && readFile(mods / "Bug + Bull" / "UserSettings" / "a.ini") == "mine", "a settings file that is gone comes back (as Bug has it)");

		// an install that fails leaves the settings: no download, a broken zip, and one that stops halfway
		// (a folder stands where one of its files must go)
		const auto mine = [&](const char* mod) {
			return readFile(mods / mod / "UserSettings" / "a.ini") == "mine" && readFile(mods / mod / "UserSettings" / "own" / "b.txt") == "my own";
		};
		server.clear();
		check(!install(all[0], all, mods, fetch).ok && mine("Bug"), "no download: the settings stay");
		const std::string broken = bugZip.substr(0, bugZip.size() / 2);
		server["https://example.org/bug.zip"] = broken;
		ModEntry half = all[0];
		half.sha256 = Sha256::hex(broken.data(), broken.size());
		check(!install(half, all, mods, fetch).ok && mine("Bug"), "a broken zip: the settings stay");
		for (const char* mod : { "Bug", "Bug + Bull" })
		{
			server["https://example.org/bug.zip"] = bugZip;
			fs::remove(mods / mod / "Assets" / "shared.xml");
			writeFile(mods / mod / "Assets" / "shared.xml" / "in the way", "x");
			check(!install(all[mod == std::string("Bug") ? 0 : 2], all, mods, fetch).ok && mine(mod), "stopped halfway: the settings stay");
			fs::remove_all(mods / mod / "Assets" / "shared.xml");
			check(install(all[mod == std::string("Bug") ? 0 : 2], all, mods, fetch).ok && mine(mod), "and the next try works");
		}

		// a release with a newer Bull: what has the old one says so until it is installed again
		{
			const std::string newer = makeZip({ { "Assets/libcore.dylib", "new core" } });
			std::string listed = text;
			const size_t at = listed.find("file = bull-test.zip\n");
			listed.insert(at, "sha256 = " + Sha256::hex(newer.data(), newer.size()) + "\n");
			const std::string releases = "https://example.org/releases";
			listed.replace(listed.find(releases + "\n"), releases.size(), "https://example.org/bull.zip");
			server["https://example.org/bull.zip"] = newer;
			const auto now = parseManifest(listed);
			check(installState(now[0], now, mods) == InstallState::Current, "Bug is as it was");
			check(installState(now[1], now, mods) == InstallState::Old, "Bull is an old one");
			check(installState(now[2], now, mods) == InstallState::Old, "and so is the one in Bug + Bull");
			check(installState(now[2], now, root / "Nothing here") == InstallState::None, "not installed is not old");
			check(install(now[1], now, mods, fetch).ok && installState(now[1], now, mods) == InstallState::Current, "the new Bull alone");
			check(installState(now[2], now, mods) == InstallState::Old, "does not change Bug + Bull");
			check(install(now[2], now, mods, fetch).ok && installState(now[2], now, mods) == InstallState::Current, "installed again: up to date");
			check(readFile(mods / "Bug + Bull" / "Assets" / "libcore.dylib") == "new core" && mine("Bug + Bull"), "with the new core, the settings kept");
			// (as beta.9 and older wrote it, without checksums: it may have any Bull)
			writeFile(mods / "Bug + Bull" / kReceipt, "both\t1 + 2\t\n");
			check(installState(now[2], now, mods) == InstallState::Old, "an old receipt: install it once more");
		}

		ModEntry summed = all[0];
		check(!install(summed, all, root / "Other", fetch, root / "bull.zip").ok, "a zip that is not the listed file refused");

		// picked zips: a known one by its checksum, a mod with Assets at the top, one in a folder
		writeFile(root / "picked" / "whatever.zip", bugZip);
		const InstallResult known = installZip(root / "picked" / "whatever.zip", all, root / "Picked");
		check(known.ok && known.folder.filename() == "Bug", "a known zip goes to its own folder");
		writeFile(root / "picked" / "My Mod.zip", makeZip({ { "Assets/x.xml", "x" } }));
		const InstallResult top = installZip(root / "picked" / "My Mod.zip", all, root / "Picked");
		check(top.ok && fs::exists(root / "Picked" / "My Mod" / "Assets" / "x.xml"), "Assets at the top: named after the zip");
		writeFile(root / "picked" / "dl.zip", makeZip({ { "Fancy/Assets/y.xml", "y" }, { "Fancy/Readme.txt", "r" } }));
		const InstallResult inside = installZip(root / "picked" / "dl.zip", all, root / "Picked");
		check(inside.ok && fs::exists(root / "Picked" / "Fancy" / "Assets" / "y.xml"), "one folder at the top: its name");
		writeFile(root / "picked" / "bull-test.zip", bullZip);
		const InstallResult byName = installZip(root / "picked" / "bull-test.zip", all, root / "Picked");
		check(byName.ok && byName.folder.filename() == "Bull", "a known mod without a checksum, by its file name");
		check(isInstalled(all[1], all, root / "Picked"), "and installed as that mod");
		writeFile(root / "picked" / "notamod.zip", makeZip({ { "readme.txt", "r" } }));
		check(!installZip(root / "picked" / "notamod.zip", all, root / "Picked").ok, "no Assets: not a mod");

		const auto folders = modFolders(root / "Picked");
		check(folders.size() == 4, "four mod folders listed");
		// (no Windows code page has all of these letters)
		const fs::path odd(u8"M\u00f6d \u65e5\u672c \u0416");
		const fs::path oddZip = root / "picked" / (odd.native() + fs::path(".zip").native());
		writeFile(oddZip, makeZip({ { "Assets/x.xml", "x" } }));
		check(installZip(oddZip, all, root / "Picked").ok && fs::exists(root / "Picked" / odd / "Assets" / "x.xml"), "a zip named outside the code page");
		writeFile(oddZip, makeZip({ { "readme.txt", "r" } }));
		check(!installZip(oddZip, all, root / "Picked").ok, "and one that is not a mod: a message");
		check(modFolders(root / "Picked").size() == 5, "its folder is listed");
		check(!needs64BitCore(mods / "Bull", "libcore.dylib"), "a mod with this system's core");
		check(needs64BitCore(mods / "Bull", "other.so"), "a mod with only the 32-bit core");
		check(!needs64BitCore(mods / "Bug", "libcore.dylib"), "a mod with no core");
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
			check(both != all.end() && both->target == "BUG + BULL" && both->parts == std::vector<std::string>{ "bug", "bull" }, "mods.ini has BUG + BULL");
		}
		catch (const std::exception& e)
		{
			std::printf("  %s\n", e.what());
			check(false, "mods.ini parses");
		}
	}

	fs::remove_all(root, ec);
	if (failures == 0)
		std::printf("mods: all checks passed\n");
	return failures == 0 ? 0 : 1;
}
