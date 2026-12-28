#pragma once

// What a hidden game's referee tells one player beside the state (PlayerView.h): the messages, windows and talks the game has for
// them, the sounds of their own orders, and the walks, fights and actions they see. The game core hands all that to the engine for
// every player of a game; the referee has no screen, so it is kept here until the player's next state goes out, and their
// program does with it what its own game would have.

#include "CvGameCoreDLL.h"

#include <cstddef>
#include <string>
#include <vector>

class CvDiploParameters;
class CvPopupInfo;
class CvTalkingHeadMessage;

namespace oc4::host
{
	class Diplomacy;
	class Interface;

	class Told
	{
	public:
		static bool referee(); // (this program is one, of a hidden game)
		// A referee who watches (Utility::Hosts): between two steps of the game the program is only a screen of it. Nothing done there
		// goes to a player or into the game.
		static bool looking();
		static void look(bool on);

		// A player is in the game: what they have not seen yet goes to them, what waited in the save too. `fresh`: their program
		// has nothing yet, so all of their log goes.
		static void enters(int seat, bool fresh);
		// Of these the referee's own game keeps the message (the save has the log) but no window or talk, once it is told. False:
		// the player is not there, it waits in the game as in a save.
		static void message(int seat, const CvTalkingHeadMessage& message, bool force);
		static bool popup(int seat, const CvPopupInfo& info, bool front);
		static bool talk(int seat, const CvDiploParameters& params);
		static void minds(int seat, std::vector<int> values); // (what each leader the player knows thinks of the others: Asked.h)
		static void sound(const char* script, int id, int type, float x, float y, float z);

		// Around one player's order the game takes them for the player at the screen: the game core then does all it does for one.
		// So it does for the fight that begins (Utility::getSecsPerTurn, which it asks for a fight's length right before it looks
		// who watches): a person in it. Nothing in the game's rules asks who that is, or no two games would stay alike.
		class As
		{
		public:
			explicit As(int seat);
			~As();
			As(const As&) = delete;
			As& operator=(const As&) = delete;

		private:
			PlayerTypes m_before = NO_PLAYER;
			bool m_on = false;
		};
		static void fightBegins();
		static void over(); // (that fight has been told: nobody is at the screen again)

		static void gather();                      // the walks, fights and actions of the frame, for those who see them
		static std::vector<std::byte> take(int seat);
		static void untake(int seat, std::vector<std::byte> told); // (it did not go out)
		static void play(const std::vector<std::byte>& told, Interface& ui, Diplomacy& diplomacy);
	};
}
