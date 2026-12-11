#include "ModInstaller.h"

#include "Sha256.h"
#include "Zip.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <optional>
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

		fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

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
			else if (key == "sha256")
			{
				e.sha256 = value;
				std::transform(e.sha256.begin(), e.sha256.end(), e.sha256.begin(), [](unsigned char c) { return char(std::tolower(c)); });
			}
			else if (key == "unpack") e.unpack = value;
			else if (key == "strip") e.strip = std::max(0, std::atoi(value.c_str()));
			else if (key == "target") e.target = value;
			else if (key == "requires") e.needs = list(value);
			else if (key == "modini") e.modIni.push_back(value);
			else if (key == "home") e.home = value;
			else if (key == "licence" || key == "license") e.licence = value;
			else
				fail("unknown key " + key);
		}
		for (const ModEntry& e : entries)
		{
			const std::string where = "mods.ini [" + e.section + "]: ";
			if (e.id.empty() || e.url.empty() || e.target.empty())
				throw std::runtime_error(where + "id, url and target are needed");
			if (!e.url.starts_with("https://"))
				throw std::runtime_error(where + "the url must be https");
			if (!safeFolderName(e.target))
				throw std::runtime_error(where + "the target must be one folder name");
			if (!e.sha256.empty() && !isHex64(e.sha256))
				throw std::runtime_error(where + "sha256 must be 64 hex digits");
			if (e.unpack != "zip")
				throw std::runtime_error(where + "unpack " + e.unpack + " is not supported (zip)");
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
				std::stringstream s(line);
				ReceiptLine r;
				if (std::getline(s, r.id, '\t') && std::getline(s, r.version, '\t') && std::getline(s, r.sha256))
					lines.push_back(r);
			}
			return lines;
		}

		void writeReceipt(const fs::path& folder, const ModEntry& e)
		{
			std::vector<ReceiptLine> lines = readReceipt(folder);
			std::erase_if(lines, [&](const ReceiptLine& r) { return r.id == e.id; });
			lines.push_back({ e.id, e.version, e.sha256 });
			std::ofstream out(folder / kReceipt, std::ios::trunc);
			for (const ReceiptLine& r : lines)
				out << r.id << '\t' << r.version << '\t' << r.sha256 << '\n';
		}

		InstallResult installOne(const ModEntry& e, const std::vector<ModEntry>& all, const fs::path& modsRoot, const Fetch& fetch, int depth)
		{
			InstallResult result;
			const std::string label = e.name.empty() ? e.section : e.name + " " + e.version;
			if (depth > 8)
			{
				result.message = label + ": its requirements go round in a circle";
				return result;
			}
			if (e.sha256.empty())
			{
				result.message = label + " has no checksum in this build's mod list: it can be installed from a release build";
				return result;
			}
			const std::vector<ModEntry> here = forThisPlatform(all);
			for (const std::string& need : e.needs)
			{
				const auto it = std::find_if(here.begin(), here.end(), [&](const ModEntry& m) { return m.id == need; });
				if (it == here.end())
				{
					result.message = label + " needs " + need + ", which the mod list has not for " + thisPlatform();
					return result;
				}
				if (!isInstalled(*it, modsRoot))
					if (InstallResult r = installOne(*it, all, modsRoot, fetch, depth + 1); !r.ok)
						return r;
			}

			std::error_code ec;
			const fs::path downloads = modsRoot / ".downloads", archive = downloads / (e.id + "-" + e.platform + ".zip");
			const fs::path staging = modsRoot / (".unpacking-" + e.id), folder = modsRoot / u8(e.target);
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
			try
			{
				fs::remove_all(staging, ec);
				ZipReader(archive).extractAll(staging, e.strip);
				fs::create_directories(folder);
				for (auto it = fs::recursive_directory_iterator(staging); it != fs::recursive_directory_iterator(); ++it)
				{
					const fs::path to = folder / fs::relative(it->path(), staging);
					if (it->is_directory())
						fs::create_directories(to);
					else
						fs::copy_file(it->path(), to, fs::copy_options::overwrite_existing);
				}
			}
			catch (const std::exception& x)
			{
				fs::remove_all(staging, ec);
				fs::remove(archive, ec);
				result.message = label + ": " + x.what();
				return result;
			}
			fs::remove_all(staging, ec);
			fs::remove(archive, ec);
			if (!e.modIni.empty())
				if (const fs::path ini = folder / u8(e.target + ".ini"); !fs::exists(ini, ec))
				{
					std::ofstream out(ini);
					out << "[CONFIG]\n";
					for (const std::string& line : e.modIni)
						out << line << '\n';
				}
			writeReceipt(folder, e);
			result.ok = true;
			result.folder = folder;
			result.message = label + " installed";
			return result;
		}
	}

	bool isInstalled(const ModEntry& e, const fs::path& modsRoot)
	{
		for (const ReceiptLine& r : readReceipt(modsRoot / u8(e.target)))
			if (r.id == e.id && r.version == e.version && (e.sha256.empty() || r.sha256 == e.sha256))
				return true;
		return false;
	}

	InstallResult install(const ModEntry& entry, const std::vector<ModEntry>& all, const fs::path& modsRoot, const Fetch& fetch)
	{
		return installOne(entry, all, modsRoot, fetch, 0);
	}
}
