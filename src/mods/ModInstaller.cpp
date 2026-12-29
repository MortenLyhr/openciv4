#include "ModInstaller.h"

#include "Sha256.h"
#include "Zip.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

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

		// (names go between paths and texts as UTF-8: path.string() is the ANSI code page on Windows and
		// throws for a name it does not have)
		fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
		std::string text(const fs::path& p)
		{
			const std::u8string s = p.u8string();
			return std::string(s.begin(), s.end());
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
			else if (key == "file") e.file = value;
			else if (key == "sha256")
			{
				e.sha256 = value;
				std::transform(e.sha256.begin(), e.sha256.end(), e.sha256.begin(), [](unsigned char c) { return char(std::tolower(c)); });
			}
			else if (key == "unpack") e.unpack = value;
			else if (key == "strip") e.strip = std::max(0, std::atoi(value.c_str()));
			else if (key == "target") e.target = value;
			else if (key == "requires") e.needs = list(value);
			else if (key == "parts") e.parts = list(value);
			else if (key == "modini") e.modIni.push_back(value);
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
			if (!e.sha256.empty() && !isHex64(e.sha256))
				throw std::runtime_error(where + "sha256 must be 64 hex digits");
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

#ifdef __EMSCRIPTEN__
	bool curlFetch(const std::string&, const fs::path&, std::string& error)
	{
		error = "no downloads in the browser";
		return false;
	}
#else
	bool curlFetch(const std::string& url, const fs::path& to, std::string& error)
	{
		if (!url.starts_with("https://"))
		{
			error = "only https downloads";
			return false;
		}
		std::error_code ec;
		fs::create_directories(to.parent_path(), ec);
#ifdef _WIN32
		wchar_t system[MAX_PATH]{};
		GetSystemDirectoryW(system, MAX_PATH);
		const std::wstring exe = std::wstring(system) + L"\\curl.exe";
		const int n = MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, nullptr, 0);
		std::wstring wurl(size_t(std::max(n, 1)) - 1, L'\0');
		MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, wurl.data(), n);
		std::wstring line = L"\"" + exe + L"\" -fsSL --retry 2 --proto =https --proto-redir =https -o \"" + to.wstring() + L"\" \"" + wurl + L"\"";
		STARTUPINFOW si{ sizeof(si) };
		si.dwFlags = STARTF_USESHOWWINDOW;
		si.wShowWindow = SW_HIDE;
		PROCESS_INFORMATION pi{};
		if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
		{
			error = "cannot run curl.exe (error " + std::to_string(GetLastError()) + ")";
			return false;
		}
		WaitForSingleObject(pi.hProcess, INFINITE);
		DWORD code = 1;
		GetExitCodeProcess(pi.hProcess, &code);
		CloseHandle(pi.hThread);
		CloseHandle(pi.hProcess);
#else
		std::vector<std::string> args{ "curl", "-fsSL", "--retry", "2", "--proto", "=https", "--proto-redir", "=https", "-o", to.string(), url };
		std::vector<char*> argv;
		for (std::string& a : args)
			argv.push_back(a.data());
		argv.push_back(nullptr);
		pid_t child = 0;
		if (posix_spawnp(&child, "curl", nullptr, nullptr, argv.data(), environ) != 0)
		{
			error = "cannot run curl";
			return false;
		}
		int status = 0;
		waitpid(child, &status, 0);
		const int code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
#endif
		if (code != 0)
		{
			error = "the download failed (curl exit code " + std::to_string(code) + ")";
			return false;
		}
		return true;
	}
#endif

	namespace
	{
		struct ReceiptLine
		{
			std::string id, version, sha256;
		};

		std::vector<ReceiptLine> readReceipt(const fs::path& folder)
		{
			std::vector<ReceiptLine> lines;
			std::ifstream in(folder / kReceipt);
			for (std::string line; std::getline(in, line);)
			{
				// (split by hand: a combined mod's line has no checksum, and getline fails on nothing)
				const size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1);
				if (b != std::string::npos)
					lines.push_back({ line.substr(0, a), line.substr(a + 1, b - a - 1), line.substr(b + 1) });
			}
			return lines;
		}

		void writeReceipt(const fs::path& folder, const ModEntry& e, const std::string& sha256)
		{
			std::vector<ReceiptLine> lines = readReceipt(folder);
			std::erase_if(lines, [&](const ReceiptLine& r) { return r.id == e.id; });
			lines.push_back({ e.id, e.version, sha256 });
			std::ofstream out(folder / kReceipt, std::ios::trunc);
			for (const ReceiptLine& r : lines)
				out << r.id << '\t' << r.version << '\t' << r.sha256 << '\n';
		}

		std::string labelOf(const ModEntry& e) { return e.name.empty() ? e.section : e.name + " " + e.version; }

		// The download's file name: `file`, else the url's last part if it is a .zip.
		std::string fileName(const ModEntry& e)
		{
			if (!e.file.empty())
				return e.file;
			const std::string last = e.url.substr(e.url.find_last_of('/') + 1);
			return last.ends_with(".zip") ? last : std::string();
		}

		// The player's own files in a mod's folder: what is in its UserSettings (BUG keeps its options
		// there), as paths in the folder. A mod installed again leaves them as they are.
		std::set<fs::path> settingsIn(const fs::path& folder)
		{
			std::set<fs::path> files;
			std::error_code ec;
			for (auto it = fs::recursive_directory_iterator(folder / "UserSettings", ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
				if (!it->is_directory())
					files.insert(fs::relative(it->path(), folder));
			return files;
		}

		// Copies a folder's files into another, over what is there (but for `skip`, at its top, and the
		// files in `keep`).
		void copyInto(const fs::path& from, const fs::path& to, const std::set<fs::path>& keep = {}, const std::vector<fs::path>& skip = {})
		{
			fs::create_directories(to);
			for (auto it = fs::recursive_directory_iterator(from); it != fs::recursive_directory_iterator(); ++it)
			{
				const fs::path rel = fs::relative(it->path(), from);
				if (it.depth() == 0 && std::find(skip.begin(), skip.end(), rel) != skip.end())
				{
					if (it->is_directory())
						it.disable_recursion_pending();
					continue;
				}
				if (it->is_directory())
					fs::create_directories(to / rel);
				else if (!keep.contains(rel))
					fs::copy_file(it->path(), to / rel, fs::copy_options::overwrite_existing);
			}
		}

		void writeModIni(const fs::path& folder, const ModEntry& e)
		{
			std::error_code ec;
			if (!e.modIni.empty())
				if (const fs::path ini = folder / u8(e.target + ".ini"); !fs::exists(ini, ec))
				{
					std::ofstream out(ini);
					out << "[CONFIG]\n";
					for (const std::string& line : e.modIni)
						out << line << '\n';
				}
		}

		// Unpacks an archive into modsRoot/target (through a staging folder, so a bad archive
		// leaves the mod as it was).
		InstallResult unpack(const ModEntry& e, const fs::path& archive, const fs::path& modsRoot)
		{
			InstallResult result;
			std::error_code ec;
			const fs::path staging = modsRoot / u8(".unpacking-" + e.id), folder = modsRoot / u8(e.target);
			try
			{
				fs::remove_all(staging, ec);
				ZipReader(archive).extractAll(staging, e.strip);
				copyInto(staging, folder, settingsIn(folder));
			}
			catch (const std::exception& x)
			{
				fs::remove_all(staging, ec);
				result.message = labelOf(e) + ": " + x.what();
				return result;
			}
			fs::remove_all(staging, ec);
			writeModIni(folder, e);
			writeReceipt(folder, e, e.sha256);
			result.ok = true;
			result.folder = folder;
			result.message = labelOf(e) + " installed";
			return result;
		}

		InstallResult installOne(const ModEntry& e, const std::vector<ModEntry>& all, const fs::path& modsRoot, const Fetch& fetch, const fs::path& zip, int depth)
		{
			InstallResult result;
			const std::string label = labelOf(e);
			if (depth > 8)
			{
				result.message = label + ": its requirements go round in a circle";
				return result;
			}
			const std::vector<ModEntry> here = forThisPlatform(all);
			const auto find = [&](const std::string& id) { return std::find_if(here.begin(), here.end(), [&](const ModEntry& m) { return m.id == id; }); };
			std::vector<std::string> first = e.needs;
			first.insert(first.end(), e.parts.begin(), e.parts.end());
			for (const std::string& need : first)
			{
				const auto it = find(need);
				if (it == here.end())
				{
					result.message = label + " needs " + need + ", which the mod list has not for " + thisPlatform();
					return result;
				}
				if (installState(*it, all, modsRoot) != InstallState::Current)
					if (InstallResult r = installOne(*it, all, modsRoot, fetch, {}, depth + 1); !r.ok)
						return r;
			}

			std::error_code ec;
			if (e.unpack == "combine")
			{
				const fs::path folder = modsRoot / u8(e.target);
				std::string sums; // (the parts', as they are installed)
				try
				{
					const std::set<fs::path> settings = settingsIn(folder); // (before the first part's are copied)
					for (const std::string& id : e.parts)
					{
						const ModEntry& part = *find(id);
						std::string sum;
						for (const ReceiptLine& r : readReceipt(modsRoot / u8(part.target)))
							if (r.id == id)
								sum = r.sha256;
						sums += (&id == &e.parts.front() ? "" : "+") + sum;
						copyInto(modsRoot / u8(part.target), folder, settings, { fs::path(kReceipt), u8(part.target + ".ini") });
					}
				}
				catch (const std::exception& x)
				{
					result.message = label + ": " + x.what();
					return result;
				}
				writeModIni(folder, e);
				writeReceipt(folder, e, sums);
				result.ok = true;
				result.folder = folder;
				result.message = label + " installed";
				return result;
			}

			if (!zip.empty())
			{
				const std::optional<std::string> sum = Sha256::fileHex(zip);
				if (!sum)
				{
					result.message = label + ": cannot read " + text(zip);
					return result;
				}
				if (!e.sha256.empty() && *sum != e.sha256)
				{
					result.message = label + ": that zip is not the file the mod list names (SHA-256 " + *sum + ")";
					return result;
				}
				ModEntry given = e;
				given.sha256 = *sum;
				return unpack(given, zip, modsRoot);
			}
			if (e.sha256.empty())
			{
				result.message = label + " has no download in this build: choose its zip" + (fileName(e).empty() ? std::string() : " (" + fileName(e) + ")") +
					" with Choose a Zip File..., then try again";
				return result;
			}
			const fs::path downloads = modsRoot / ".downloads", archive = downloads / u8(e.id + "-" + e.platform + ".zip");
			fs::create_directories(downloads, ec);
			fs::remove(archive, ec);
			std::string error;
			if (!fetch(e.url, archive, error))
			{
				result.message = label + ": " + error;
				return result;
			}
			const std::optional<std::string> sum = Sha256::fileHex(archive);
			if (!sum || *sum != e.sha256)
			{
				fs::remove(archive, ec);
				result.message = label + ": the download is not the file the mod list names (SHA-256 " + (sum ? *sum : "unreadable") + ")";
				return result;
			}
			result = unpack(e, archive, modsRoot);
			fs::remove(archive, ec);
			return result;
		}
	}

	InstallState installState(const ModEntry& e, const std::vector<ModEntry>& all, const fs::path& modsRoot)
	{
		std::vector<std::string> wanted{ e.sha256 };
		if (e.unpack == "combine")
		{
			wanted.clear();
			const std::vector<ModEntry> here = forThisPlatform(all);
			for (const std::string& id : e.parts)
			{
				const auto it = std::find_if(here.begin(), here.end(), [&](const ModEntry& m) { return m.id == id; });
				wanted.push_back(it == here.end() ? std::string() : it->sha256);
			}
		}
		for (const ReceiptLine& r : readReceipt(modsRoot / u8(e.target)))
		{
			if (r.id != e.id)
				continue;
			std::vector<std::string> has;
			std::istringstream sums(r.sha256);
			for (std::string sum; std::getline(sums, sum, '+');)
				has.push_back(sum);
			has.resize(std::max(has.size(), wanted.size()));
			bool same = r.version == e.version && has.size() == wanted.size();
			for (size_t i = 0; same && i < wanted.size(); ++i)
				same = wanted[i].empty() || has[i] == wanted[i]; // (no checksum in the list: any file)
			return same ? InstallState::Current : InstallState::Old;
		}
		return InstallState::None;
	}

	InstallResult install(const ModEntry& entry, const std::vector<ModEntry>& all, const fs::path& modsRoot, const Fetch& fetch, const fs::path& zip)
	{
		return installOne(entry, all, modsRoot, fetch, zip, 0);
	}

	InstallResult installZip(const fs::path& zip, const std::vector<ModEntry>& all, const fs::path& modsRoot)
	{
		InstallResult result;
		const std::optional<std::string> sum = Sha256::fileHex(zip);
		if (!sum)
		{
			result.message = "cannot read " + text(zip);
			return result;
		}
		const Fetch noDownloads = [](const std::string&, const fs::path&, std::string& error) {
			error = "needs a mod that is not installed yet";
			return false;
		};
		for (const ModEntry& e : forThisPlatform(all))
			if (e.unpack == "zip" && e.sha256 == *sum)
				return install(e, all, modsRoot, noDownloads, zip);
		for (const ModEntry& e : forThisPlatform(all))
			if (e.unpack == "zip" && e.sha256.empty() && !fileName(e).empty() && fileName(e) == text(zip.filename()))
				return install(e, all, modsRoot, noDownloads, zip);

		ModEntry e;
		e.id = e.section = e.target = text(zip.stem());
		e.sha256 = *sum;
		try
		{
			const ZipReader reader(zip);
			bool top = false;
			std::optional<std::string> only;
			bool one = true;
			for (const ZipEntry& z : reader.entries())
			{
				const std::string first = z.name.substr(0, z.name.find('/'));
				if (first == "Assets" && z.name.size() > 6)
					top = true;
				if (z.name.find('/') == std::string::npos)
					one = false; // (a file at the top)
				else if (!only)
					only = first;
				else if (*only != first)
					one = false;
			}
			const bool inside = !top && one && only && std::any_of(reader.entries().begin(), reader.entries().end(),
				[&](const ZipEntry& z) { return z.name.starts_with(*only + "/Assets/"); });
			if (!top && !inside)
			{
				result.message = text(zip.filename()) + " is not a mod: it has no Assets folder at its top";
				return result;
			}
			if (inside)
			{
				e.strip = 1;
				e.id = e.section = e.target = *only;
			}
		}
		catch (const std::exception& x)
		{
			result.message = text(zip.filename()) + ": " + x.what();
			return result;
		}
		if (!safeFolderName(e.target))
		{
			result.message = text(zip.filename()) + ": no folder can be named " + e.target;
			return result;
		}
		return unpack(e, zip, modsRoot);
	}

	std::vector<fs::path> modFolders(const fs::path& modsRoot)
	{
		std::vector<fs::path> out;
		std::error_code ec;
		for (const fs::directory_entry& d : fs::directory_iterator(modsRoot, ec))
			if (const std::string name = text(d.path().filename()); !name.starts_with(".") && fs::is_directory(d.path() / "Assets", ec))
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
