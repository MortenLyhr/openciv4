#include "ModList.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace oc4::mods
{
	namespace fs = std::filesystem;

	namespace
	{
		std::string trim(std::string_view s)
		{
			size_t a = 0, b = s.size();
			while (a < b && std::isspace(static_cast<unsigned char>(s[a])))
				++a;
			while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
				--b;
			return std::string(s.substr(a, b - a));
		}

		std::vector<std::string> list(const std::string& s)
		{
			std::vector<std::string> out;
			std::stringstream in(s);
			for (std::string item; std::getline(in, item, ',');)
				if (std::string t = trim(item); !t.empty())
					out.push_back(t);
			return out;
		}

		bool isHex64(const std::string& s)
		{
			return s.size() == 64 && std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
		}

		// A target is one plain folder name: nothing that leads elsewhere.
		bool safeFolderName(const std::string& s)
		{
			return !s.empty() && s != "." && s != ".." && s.find_first_of("/\\:") == std::string::npos && s.front() != '.';
		}
	}

	std::vector<ModEntry> parseManifest(std::string_view text)
	{
		std::vector<ModEntry> entries;
		int lineNo = 0;
		size_t at = 0;
		if (text.starts_with("\xEF\xBB\xBF"))
			at = 3;
		while (at <= text.size())
		{
			size_t end = text.find('\n', at);
			if (end == std::string_view::npos)
				end = text.size();
			const std::string line = trim(text.substr(at, end - at));
			at = end + 1;
			++lineNo;
			const auto fail = [&](const std::string& why) { throw std::runtime_error("mods.ini line " + std::to_string(lineNo) + ": " + why); };
			if (line.empty() || line[0] == ';' || line[0] == '#')
				continue;
			if (line.front() == '[')
			{
				if (line.back() != ']')
					fail("a section needs a closing ]");
				entries.push_back({});
				entries.back().section = trim(std::string_view(line).substr(1, line.size() - 2));
				continue;
			}
			const size_t eq = line.find('=');
			if (eq == std::string::npos)
				fail("expected key = value");
			if (entries.empty())
				fail("a key before the first [section]");
			ModEntry& e = entries.back();
			std::string key = trim(std::string_view(line).substr(0, eq));
			const std::string value = trim(std::string_view(line).substr(eq + 1));
			std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return char(std::tolower(c)); });
			if (key == "id") e.id = value;
			else if (key == "name") e.name = value;
			else if (key == "version") e.version = value;
			else if (key == "platform") e.platform = value;
			else if (key == "url") e.url = value;
			else if (key == "writes") e.writes = value;
			else if (key == "sha256")
			{
				e.sha256 = value;
				std::transform(e.sha256.begin(), e.sha256.end(), e.sha256.begin(), [](unsigned char c) { return char(std::tolower(c)); });
			}
			else if (key == "unpack") e.unpack = value;
			else if (key == "strip") e.strip = std::max(0, std::atoi(value.c_str()));
			else if (key == "target") e.target = value;
			else if (key == "parts") e.parts = list(value);
			else if (key == "modini") e.modIni.push_back(value);
			else if (key == "core") e.core = value;
			else if (key == "kind")
			{
				if (value != "art" && value != "part")
					fail("unknown kind " + value);
				(value == "art" ? e.art : e.part) = true;
			}
			else if (key == "home") e.home = value;
			else if (key == "licence" || key == "license") e.licence = value;
			else
				fail("unknown key " + key);
		}
		for (const ModEntry& e : entries)
		{
			const std::string where = "mods.ini [" + e.section + "]: ";
			if (e.unpack != "zip" && e.unpack != "combine")
				throw std::runtime_error(where + "unpack " + e.unpack + " is not supported (zip, combine)");
			if (e.id.empty() || e.target.empty() || (e.unpack == "zip" && e.url.empty()))
				throw std::runtime_error(where + "id, target and (to unpack a zip) url are needed");
			if (!e.url.empty() && !e.url.starts_with("https://"))
				throw std::runtime_error(where + "the url must be https");
			if (e.unpack == "combine" && e.parts.empty())
				throw std::runtime_error(where + "combine needs parts");
			if (!safeFolderName(e.target))
				throw std::runtime_error(where + "the target must be one folder name");
			if (!e.writes.empty() && !safeFolderName(e.writes))
				throw std::runtime_error(where + "writes must be one folder name");
			if (!e.sha256.empty() && !isHex64(e.sha256))
				throw std::runtime_error(where + "sha256 must be 64 hex digits");
			if (const size_t space = e.core.find(' '); !e.core.empty() && (space != 16 || e.core.find_first_not_of("0123456789abcdef") != 16 || e.core.find('\t') != std::string::npos))
				throw std::runtime_error(where + "core must be 16 hex digits and a version");
		}
		return entries;
	}

	const char* thisPlatform()
	{
#if defined(_WIN32)
		return "windows-x64";
#elif defined(__APPLE__) && defined(__aarch64__)
		return "macos-arm64";
#elif defined(__APPLE__)
		return "macos-x64";
#elif defined(__aarch64__)
		return "linux-arm64";
#else
		return "linux-x64";
#endif
	}

	std::vector<ModEntry> forThisPlatform(const std::vector<ModEntry>& all)
	{
		std::vector<ModEntry> out;
		for (const ModEntry& e : all)
			if (e.platform == "any" || e.platform == thisPlatform())
				out.push_back(e);
		return out;
	}

	std::vector<fs::path> modFolders(const fs::path& modsRoot)
	{
		std::vector<fs::path> out;
		std::error_code ec;
		for (const fs::directory_entry& d : fs::directory_iterator(modsRoot, ec))
			if (const std::string name = d.path().filename().string(); !name.starts_with(".") && fs::is_directory(d.path() / "Assets", ec))
				out.push_back(d.path());
		std::sort(out.begin(), out.end());
		return out;
	}

	bool needs64BitCore(const fs::path& modFolder, const std::string& coreFile)
	{
		std::error_code ec;
		return fs::is_regular_file(modFolder / "Assets" / "CvGameCoreDLL.dll", ec) && !fs::is_regular_file(modFolder / "Assets" / coreFile, ec);
	}
}
