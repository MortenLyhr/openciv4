#pragma once

// A game with no player of its own (--serve): no window and no seat, everybody comes over the network. The game is
// there before anyone has joined; who comes gets a free seat and the game as it is then, the way a player does whose
// link broke (Net::pollReturning). It stands still while a seat is awaited, and while nobody is there.
// A referee's is such a game: it hosts a game of a server's lobby (apps/oc4server) with no seat of its own.
// Without a lobby: whoever starts it reads its lines from the standard output and ends it by closing its standard input.

#include "Net.h"

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace oc4::host
{
	class GameSession;
	class Utility;

	struct ServerSettings
	{
		int port = 0, humans = 2;
		bool onlyHere = true;           // (nobody from outside this computer: apps/oc4server is the way in)
		bool secret = false;            // (a hidden game: Net::hides)
		Net::Patience patience;
		std::map<std::string, bool> options; // (Net::setOptions)
		std::vector<int> vacant;        // (seats nobody has: the AI's until somebody takes one)
		std::filesystem::path save;     // written at each new turn, and when it ends (empty: nowhere)
	};

	// What a game can be made with, for the lobby: a line "server-lists {...}" (civilizations and leaders, maps, sizes ...).
	void printServerLists(const std::vector<std::filesystem::path>& mapFolders);

	// How the game stands, for the lobby: JSON (`state`: a seat's, "here", "free" or "ai").
	std::string gameStatus(const std::vector<int>& seats, bool paused, const std::function<const char*(int)>& state);

	// Plays the game started or loaded in the session until the standard input ends. As a referee (Door::relay) until the lobby ends
	// the game, or has another host it. What the program returns: 0 ended, 1 the game broke off, 3 another hosts now.
	void rest(int milliseconds); // (as a thread sleeps; a page goes on meanwhile)
	// With `watch` the program is a window too: it is called once the game is ready, and calls `step` again and again until that says
	// Over or the window is closed.
	enum class Hosting { Over, Idle, On };
	using HostingStep = std::function<Hosting()>;
	int serve(GameSession& session, Utility& utility, const ServerSettings& settings, const std::function<void(const HostingStep& step)>& watch = {});
	bool unseen(); // (a page behind others, which gets no frames to draw)
}
