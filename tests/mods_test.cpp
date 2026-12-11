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

	std::string readFile(const fs::path& p)
	{
		std::ifstream in(p, std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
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
		check(!isInstalled(here[1], mods), "not installed at first");
		const InstallResult r = install(here[1], all, mods, fetch);
		check(r.ok, "installed");
		if (!r.ok)
			std::printf("  %s\n", r.message.c_str());
		check(fetched.size() == 2 && fetched[0] == "https://example.org/base.zip", "the base first");
		check(readFile(mods / "Base Mod" / "Assets" / "core.lib") == "core", "the core's file, folder stripped");
		check(readFile(mods / "Base Mod" / "Assets" / "base.py") == "core's base", "the later mod's file wins");
		check(readFile(mods / "Base Mod" / "Base Mod.ini") == "[CONFIG]\nNoCustomAssets = 1\n", "the mod's ini");
		check(isInstalled(here[0], mods) && isInstalled(here[1], mods), "both installed");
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
