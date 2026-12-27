#pragma once

// What a player's program asks the referee of a hidden game (docs/referee-plan.md): what an AI leader says, has, wants and would
// take, and the help texts that tell of it. There the leaders' minds are empty (PlayerView.h), so only the referee can answer. It
// answers as the game core would for that player at the screen, and no more than that.

#include "Wire.h"

#include "CvGameCoreDLL.h"
#include "LinkedList.h"

#include <optional>
#include <string>
#include <vector>

class CvDiploParameters;
class CvWStringBuffer;
struct CvWidgetDataStruct;

namespace oc4::host
{
	class TextManager;
	struct OrderLimits;

	class Asked
	{
	public:
		static void setText(TextManager& text); // (once, at the start)
		// A text for a player on its way (TextManager::keyed), and there again.
		static std::wstring keyed(const std::wstring& text);
		static std::wstring read(const std::wstring& keyed);

		// The player's program.
		template <class What> static wire::Out question(What what, int who)
		{
			wire::Out o{ uint8_t(what) };
			o << who;
			return o;
		}
		static std::optional<wire::In> answered(wire::Out& question);
		// A widget's help (CvDLLWidgetData::parseHelp), the referee's where it is about another leader.
		static void help(CvWStringBuffer& text, CvWidgetDataStruct& widget);
		// What a screen shows of all the players there are, as oc4referee.py's answer() makes it there (empty: no answer).
		static std::string screen(int what, int which);
		// What the leaders think of each other, set in the game that has just been taken.
		static void setMinds(std::vector<int> values);
		static void applyMinds();

		// The referee.
		static void answer(const OrderLimits& limits);
		static void minds(); // (what each player's leaders think, when it changed: Told)
		// The numbers of a player's trades are in the game's lists.
		static bool sound(int seat, int who, const CLinkList<TradeData>& ours, const CLinkList<TradeData>& theirs);
		// What an AI offered this player or agreed to, and whether a deal the player says was made is one of these (or the AI
		// would take it now).
		static void proposed(int seat, const CvDiploParameters& params);
		static void proposed(int seat, int who, const CLinkList<TradeData>& ours, const CLinkList<TradeData>& theirs);
		static bool agreed(int seat, int who, const CLinkList<TradeData>& ours, const CLinkList<TradeData>& theirs);
	};
	// While the referee works out a help text for a talk: the talk it is about (Utility::isDiplomacy).
	extern thread_local bool g_askedInTalk;
}
