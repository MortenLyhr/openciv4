#pragma once

// Multiplayer with friends over the Internet, through Tailscale: the helper program beside this one
// (apps/oc4link) is the Tailscale machine, and the game goes on speaking plain TCP. This starts the
// helper (or finds the one another open copy of the game has started), and asks it things.

#include <atomic>
#include <filesystem>
#include <string>
#include <thread>

namespace oc4::host
{
	class TailLink
	{
	public:
		struct Status
		{
			std::string state; // "starting", "login" (at `login`), "approval", "running", "error"
			std::string login; // the address to sign in at, in a browser
			std::string name;  // this computer's name on Tailscale
			std::string error;
		};

		TailLink() = default;
		TailLink(const TailLink&) = delete;
		TailLink& operator=(const TailLink&) = delete;
		~TailLink();

		// The helper is there (builds without it have no Tailscale).
		static bool present();
		// A friend's name on Tailscale ("civ4-anna.tail1234.ts.net", a port after it or not).
		static bool isName(const std::string& address);

		// How it stands; the helper started when none runs. (Blocking, a second or two at most.)
		Status status();
		// The game on this port of this computer, open to friends: what they join at ("" not: why).
		std::string host(int port, std::string& why);
		void unhost(int port);
		// A friend's game, at an address of this computer ("" not: why). Takes up to 20 seconds.
		std::string join(const std::string& name, std::string& why);

	private:
		bool find();
		bool ask(const char* method, const std::string& path, std::string& answer, int seconds);
		void keep(); // (asked now and then while a game is on, or the helper closes it and ends)

		int m_port = 0;
		std::string m_secret;
		std::atomic<bool> m_keeping = false;
		std::atomic<int> m_hosted = 0; // the port open to friends, 0 none
		std::thread m_keeper;
	};
}
