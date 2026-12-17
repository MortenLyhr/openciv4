#include "TailLink.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include "Starter.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <string_view>
#include <system_error>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <spawn.h>
#include <unistd.h>
extern char** environ;
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif

namespace fs = std::filesystem;

namespace oc4::host
{
	namespace
	{
		// The folder this program is in.
		fs::path here()
		{
#ifdef _WIN32
			wchar_t path[MAX_PATH * 4] = L"";
			GetModuleFileNameW(nullptr, path, DWORD(std::size(path)));
			return fs::path(path).parent_path();
#elif defined(__APPLE__)
			char path[4096] = "";
			uint32_t size = sizeof(path);
			if (_NSGetExecutablePath(path, &size) != 0)
				return {};
			std::error_code ec;
			const fs::path real = fs::canonical(path, ec);
			return (ec ? fs::path(path) : real).parent_path();
#else
			std::error_code ec;
			return fs::read_symlink("/proc/self/exe", ec).parent_path();
#endif
		}

		// (OC4_LINK: the helper, OC4_LINK_DIR: its folder, OC4_LINK_CONTROL: its server; for tests)
		fs::path helper()
		{
			if (const char* given = std::getenv("OC4_LINK"))
				return given;
#ifdef _WIN32
			return here() / L"oc4link.exe";
#else
			return here() / "oc4link";
#endif
		}

		// Where the sign-in is kept: a folder of the player's own that no cloud copies about, as it
		// does Documents (who has the sign-in is the player to their friends' games).
		fs::path folder()
		{
			if (const char* given = std::getenv("OC4_LINK_DIR"))
				return given;
#ifdef _WIN32
			if (const wchar_t* local = _wgetenv(L"LOCALAPPDATA"))
				return fs::path(local) / L"openciv4" / L"tailscale";
#else
			const char* home = std::getenv("HOME");
			if (home)
#ifdef __APPLE__
				return fs::path(home) / "Library" / "Application Support" / "openciv4" / "tailscale";
#else
			{
				const char* state = std::getenv("XDG_STATE_HOME");
				return (state && *state ? fs::path(state) : fs::path(home) / ".local" / "state") / "openciv4" / "tailscale";
			}
#endif
#endif
			return {};
		}

		bool startHelper()
		{
			const fs::path program = helper(), dir = folder();
			if (dir.empty())
				return false;
			const char* control = std::getenv("OC4_LINK_CONTROL");
#ifdef _WIN32
			std::wstring line = L"\"" + program.wstring() + L"\" --dir \"" + dir.wstring() + L"\"";
			if (control)
				line += L" --control \"" + fs::path(control).wstring() + L"\"";
			STARTUPINFOW si{ sizeof(si) };
			PROCESS_INFORMATION pi{};
			if (!CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
				return false;
			CloseHandle(pi.hThread);
			CloseHandle(pi.hProcess);
			return true;
#else
			std::vector<std::string> strings{ program.string(), "--dir", dir.string() };
			if (control)
				strings.insert(strings.end(), { "--control", control });
			std::vector<char*> argv;
			for (std::string& a : strings)
				argv.push_back(a.data());
			argv.push_back(nullptr);
			// (it outlives this program when another copy of the game uses it: no file of ours kept open)
			posix_spawn_file_actions_t files;
			posix_spawn_file_actions_init(&files);
			for (const int fd : { 0, 1, 2 })
				posix_spawn_file_actions_addopen(&files, fd, "/dev/null", O_RDWR, 0);
			posix_spawnattr_t how;
			posix_spawnattr_init(&how);
#ifdef __APPLE__
			posix_spawnattr_setflags(&how, POSIX_SPAWN_CLOEXEC_DEFAULT);
#endif
			pid_t child = 0;
			const bool ok = posix_spawn(&child, argv[0], &files, &how, argv.data(), environ) == 0;
			posix_spawnattr_destroy(&how);
			posix_spawn_file_actions_destroy(&files);
			return ok;
#endif
		}

		std::string readText(const fs::path& path)
		{
			std::ifstream f(path, std::ios::binary);
			return { std::istreambuf_iterator<char>(f), {} };
		}

		// A value of the helper's small JSON file ({"pid":1,"port":2,"secret":"hex"}).
		std::string field(const std::string& json, const std::string& name)
		{
			size_t at = json.find("\"" + name + "\":");
			if (at == std::string::npos)
				return {};
			at += name.size() + 3;
			while (at < json.size() && (json[at] == ' ' || json[at] == '"'))
				++at;
			return json.substr(at, json.find_first_of("\",}", at) - at);
		}

		// The line "key value" of an answer.
		std::string line(const std::string& answer, const std::string& key)
		{
			for (size_t at = 0; at < answer.size();)
			{
				const size_t end = (std::min)(answer.find('\n', at), answer.size());
				const std::string_view l(answer.data() + at, end - at);
				if (l.starts_with(key + " "))
					return std::string(l.substr(key.size() + 1));
				at = end + 1;
			}
			return {};
		}

		// (what may stand in a question's address as it is: a name's characters)
		bool plain(const std::string& text)
		{
			return !text.empty() && text.size() < 300 &&
				text.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:") == std::string::npos;
		}
	}

	TailLink::~TailLink()
	{
		m_keeping = false;
		if (m_keeper.joinable())
			m_keeper.join();
		if (m_hosted != 0)
			unhost(m_hosted);
	}

	bool TailLink::present()
	{
		if (Starter::get()) // (locked in: it may start no program)
			return false;
		std::error_code ec;
		return fs::is_regular_file(helper(), ec);
	}

	bool TailLink::isName(const std::string& address)
	{
		std::string name = address.substr(0, address.find(':'));
		for (char& c : name)
			c = char(std::tolower(static_cast<unsigned char>(c)));
		return name.ends_with(".ts.net");
	}

	bool TailLink::find()
	{
		const std::string json = readText(folder() / "oc4link.json");
		m_port = std::atoi(field(json, "port").c_str());
		m_secret = field(json, "secret");
		return m_port > 0 && plain(m_secret);
	}

	bool TailLink::ask(const char* method, const std::string& path, std::string& answer, int seconds)
	{
		answer.clear();
		if (!find())
			return false;
#ifdef _WIN32
		static const bool started = [] {
			WSADATA data;
			return WSAStartup(MAKEWORD(2, 2), &data) == 0;
		}();
		if (!started)
			return false;
#endif
		const SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		if (s == INVALID_SOCKET)
			return false;
#ifdef _WIN32
		const DWORD limit = DWORD(seconds) * 1000;
#else
		const timeval limit{ seconds, 0 };
		fcntl(s, F_SETFD, FD_CLOEXEC);
#endif
		setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&limit), sizeof(limit));
#ifdef SO_NOSIGPIPE
		const int on = 1;
		setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, reinterpret_cast<const char*>(&on), sizeof(on));
#endif
		sockaddr_in to{};
		to.sin_family = AF_INET;
		to.sin_port = htons(static_cast<uint16_t>(m_port));
		to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		const std::string request = std::format("{} {} HTTP/1.0\r\nHost: 127.0.0.1\r\nAccept: text/plain\r\nX-OC4-Secret: {}\r\nContent-Length: 0\r\n\r\n",
			method, path, m_secret);
		std::string all;
		if (::connect(s, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) == 0 &&
			::send(s, request.data(), int(request.size()), 0) == int(request.size()))
		{
			char buffer[4096];
			for (;;)
			{
				const int n = int(::recv(s, buffer, sizeof(buffer), 0));
#ifndef _WIN32
				if (n < 0 && errno == EINTR)
					continue;
#endif
				if (n <= 0 || all.size() > (1u << 20))
					break;
				all.append(buffer, size_t(n));
			}
		}
		closesocket(s);
		const size_t body = all.find("\r\n\r\n");
		if (body == std::string::npos)
			return false;
		answer = all.substr(body + 4);
		return all.compare(0, 12, "HTTP/1.0 403") != 0 && all.compare(0, 12, "HTTP/1.1 403") != 0;
	}

	TailLink::Status TailLink::status()
	{
		Status s;
		std::string answer;
		if (!ask("GET", "/status", answer, 8))
		{
			// (none runs, or its file is from one that ended badly: started, and looked for)
			if (!startHelper())
				return { "error", {}, {}, "the Tailscale helper does not start" };
			for (int i = 0; i < 40 && !ask("GET", "/status", answer, 8); ++i)
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
			if (answer.empty())
				return { "error", {}, {}, "the Tailscale helper does not answer" };
		}
		s.state = line(answer, "state");
		s.login = line(answer, "login");
		s.name = line(answer, "name");
		s.error = line(answer, "error");
		return s;
	}

	std::string TailLink::host(int port, std::string& why)
	{
		std::string answer;
		ask("POST", std::format("/host?port={}", port), answer, 15);
		const std::string address = line(answer, "address");
		why = address.empty() ? line(answer, "error") : std::string();
		if (!address.empty())
		{
			m_hosted = port;
			keep();
		}
		return address;
	}

	void TailLink::unhost(int port)
	{
		m_hosted = 0;
		std::string answer;
		ask("POST", std::format("/unhost?port={}", port), answer, 5);
	}

	std::string TailLink::join(const std::string& name, std::string& why)
	{
		std::string answer;
		if (plain(name))
			ask("POST", "/join?to=" + name, answer, 30);
		const std::string address = line(answer, "address");
		why = address.empty() ? line(answer, "error") : std::string();
		if (!address.empty())
			keep();
		return address;
	}

	void TailLink::keep()
	{
		if (m_keeping.exchange(true))
			return;
		m_keeper = std::thread([this] {
			TailLink other; // (its own port and secret, read by this thread alone)
			for (int i = 0; m_keeping; ++i)
			{
				std::string answer;
				if (i % 100 == 0)
				{
					if (const int port = m_hosted; port != 0)
						other.ask("POST", std::format("/host?port={}", port), answer, 5);
					else
						other.ask("GET", "/status", answer, 5);
				}
				std::this_thread::sleep_for(std::chrono::milliseconds(200));
			}
		});
	}
}
