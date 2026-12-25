#include "ModMark.h"

#include "Sha256.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <sstream>
#include <utility>

namespace oc4::mods
{
	namespace fs = std::filesystem;

	namespace
	{
		std::string lowered(std::string s)
		{
			for (char& c : s)
				if (c >= 'A' && c <= 'Z')
					c = char(c - 'A' + 'a');
			return s;
		}

		std::string utf8(const fs::path& p)
		{
			const std::u8string s = p.generic_u8string();
			return { s.begin(), s.end() };
		}

		std::string trimmed(const std::string& s)
		{
			const auto space = [](unsigned char c) { return std::isspace(c) != 0; };
			const auto a = std::find_if_not(s.begin(), s.end(), space);
			const auto b = std::find_if_not(s.rbegin(), std::string::const_reverse_iterator(a), space).base();
			return { a, b };
		}

		bool isHex(const std::string& s, size_t digits)
		{
			return s.size() == digits && s.find_first_not_of("0123456789abcdef") == std::string::npos;
		}

		using Files = std::vector<std::pair<std::string, fs::path>>; // (the name to compare, the file)

		void collect(const fs::path& folder, const std::string& at, int depth, Files& scripts, Files& data)
		{
			std::error_code ec;
			for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
			{
				const std::string name = lowered(utf8(it->path().filename()));
				if (name.empty() || name[0] == '.')
					continue;
				std::error_code no;
				if (it->is_directory(no))
				{
					if (depth < 32) // (a link to a folder above)
						collect(it->path(), at + name + '/', depth + 1, scripts, data);
				}
				else if (name.ends_with(".py"))
					scripts.emplace_back(at + name, it->path());
				else if (name.ends_with(".xml") || name.ends_with(".ini") || name.ends_with(".cfg"))
					data.emplace_back(at + name, it->path());
			}
		}

		std::string markOf(Files& files)
		{
			std::sort(files.begin(), files.end());
			std::string all;
			for (const auto& [name, file] : files)
			{
				std::ifstream in(file, std::ios::binary);
				std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
				std::erase(text, '\r');
				all += name + ' ' + Sha256::hex(text.data(), text.size()) + '\n';
			}
			return Sha256::hex(all.data(), all.size()).substr(0, 32);
		}
	}

	ModMark markMod(const fs::path& modFolder, const std::string& coreFile)
	{
		ModMark mark;
		const fs::path assets = modFolder / "Assets";
		mark.coreFile = Sha256::fileHex(assets / coreFile).value_or("");
#ifdef __EMSCRIPTEN__
		// (the page has the mod's core linked in: a mod with one brings the mark of the sources it was built from)
		std::error_code ec;
		if (fs::exists(assets / "CvGameCoreDLL.mark", ec))
			mark.coreFile = "linked";
#endif
		if (std::ifstream in(assets / "CvGameCoreDLL.mark", std::ios::binary); in && !mark.coreFile.empty())
		{
			std::string core, version;
			bool ours = false;
			for (std::string line; std::getline(in, line);)
				if (const size_t eq = line.find('='); eq != std::string::npos)
				{
					const std::string key = lowered(trimmed(line.substr(0, eq))), value = trimmed(line.substr(eq + 1));
					if (key == "core")
						core = lowered(value);
					else if (key == "version")
						version = value.substr(0, 60);
					else if (key == "file")
						ours = ours || lowered(value) == mark.coreFile;
				}
			if (ours && isHex(core, 16))
			{
				mark.core = core;
				mark.coreVersion = version;
			}
		}
		Files scripts, data;
		collect(assets, "", 0, scripts, data);
		mark.scripts = markOf(scripts);
		mark.data = markOf(data);
		return mark;
	}

	std::vector<std::string> differences(const ModMark& a, const ModMark& b)
	{
		std::vector<std::string> out;
		if (a.coreFile != b.coreFile && (a.core.empty() || a.core != b.core))
			out.push_back(a.coreFile.empty() || b.coreFile.empty() || (!a.core.empty() && !b.core.empty()) ? "core" : "core unknown");
		if (a.scripts != b.scripts)
			out.push_back("scripts");
		if (a.data != b.data)
			out.push_back("data");
		return out;
	}
}
