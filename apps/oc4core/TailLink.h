#pragma once

// Multiplayer with friends over the Internet, through Tailscale. The game has no network: the program that
// locked it in (Starter.h, apps/oc4start/link.go) runs the helper that is the player's machine on Tailscale
// (apps/oc4link) and asks the player; here is only what the game asks for and is told.

#include <string>

namespace oc4::host
{
	class TailLink
	{
	public:
		struct Status
		{
			std::string state; // "download" (of the helper), "starting", "login" (at `login`), "approval", "running", "error", "refused" (by the player)
			std::string login; // the address to sign in at, in a browser
			std::string name;  // this computer's name on Tailscale
			std::string error;
		};

		// It can be had: a starter, with the helper beside it.
		static bool present();
		// A friend's name on Tailscale ("civ4-anna.tail1234.ts.net", a port after it or not).
		static bool isName(const std::string& address);

		// How it stands; the helper started when none runs. (Blocking: the player may have to answer first.)
		static Status status();
		// Tailscale's sign-in page, in the player's browser.
		static void signIn();
		// The game others join on this port (Net::listen, onlyHere) open to friends: the name they join at
		// ("" not: why).
		static std::string host(int port, std::string& why);
		static void unhost();
	};
}
