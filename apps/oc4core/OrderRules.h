#pragma once

// What an order needs beyond numbers the game has (OrderCheck): that the game gave its player the
// choice, or that the leader it names agreed. A game runs every player's orders with no look at
// either, so one made by hand could take a free tech, found a religion, end a war alone, or make a
// leader hand over anything. Every game decides alike, from what the game core did in all of them.
//
// The rules stand apart from the game here so they can be tested; Utility::runCommand asks the game.

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

class CvPopupInfo;

namespace oc4::host
{
	struct Trade
	{
		int item = -1, data = -1;
		bool operator==(const Trade&) const = default;
	};
	using Trades = std::vector<Trade>;

	// What a leader came to a player with (the AI's own talks, CvPlayerAI::AI_doDiplo)
	enum class Ask { Other, Help, Tribute, Religion, Civic, JoinWar, StopTrading };

	// What the game core handed players to answer: kept by each game as the game core does it.
	class Owed
	{
	public:
		static constexpr int kPlayers = 64, kAsksKept = 64, kMost = 1000;

		void clear() { *this = Owed(); }

		void freeTechs(int player, int n)
		{
			if (in(player) && n > 0)
				m_techs[size_t(player)] = std::min(m_techs[size_t(player)] + n, kMost);
		}
		bool freeTech(int player) const { return in(player) && m_techs[size_t(player)] > 0; }
		void tookFreeTech(int player)
		{
			if (freeTech(player))
				--m_techs[size_t(player)];
		}

		void religion(int player, int slot) { m_religions.push_back({ player, slot }), trim(m_religions); }
		bool hasReligion(int player, int slot) const { return std::ranges::find(m_religions, Trade{ player, slot }) != m_religions.end(); }
		void tookReligion(int player, int slot)
		{
			if (const auto it = std::ranges::find(m_religions, Trade{ player, slot }); it != m_religions.end())
				m_religions.erase(it);
		}

		struct Talk
		{
			int leader = -1, player = -1;
			Ask ask = Ask::Other;
			int data = -1;
			Trades playerGives, leaderGives;
			std::string whole; // the talk as a save has it (CvDiploParameters::write), to hand it on as it was
		};
		// (a greeting, a war declared: nothing a player answers with an order, and not kept)
		static bool counts(const Talk& t) { return t.ask != Ask::Other || !t.playerGives.empty() || !t.leaderGives.empty(); }
		// What is owed now, for the game a joining player gets (GameSession::makeSave)
		int freeTechs(int player) const { return in(player) ? m_techs[size_t(player)] : 0; }
		const Trades& religions() const { return m_religions; }
		const std::vector<Talk>& talks() const { return m_talks; }
		void asked(Talk talk)
		{
			if (counts(talk))
				m_talks.push_back(std::move(talk)), trim(m_talks);
		}
		// (data: the team of a war or an embargo; -1 for the others)
		bool wasAsked(int leader, int player, Ask ask, int data) const { return find(leader, player, ask, data) != m_talks.end(); }
		void tookAsked(int leader, int player, Ask ask, int data)
		{
			if (const auto it = find(leader, player, ask, data); it != m_talks.end())
				m_talks.erase(m_talks.begin() + (it - m_talks.begin()));
		}
		bool wasOffered(int leader, int player, const Trades& playerGives, const Trades& leaderGives) const
		{
			return std::ranges::any_of(m_talks, [&](const Talk& t) {
				return t.leader == leader && t.player == player && (!t.playerGives.empty() || !t.leaderGives.empty()) && same(t.playerGives, playerGives) && same(t.leaderGives, leaderGives);
			});
		}

		void tookOffered(int leader, int player, const Trades& playerGives, const Trades& leaderGives)
		{
			for (size_t i = 0; i < m_talks.size(); ++i)
				if (const Talk& t = m_talks[i]; t.leader == leader && t.player == player && same(t.playerGives, playerGives) && same(t.leaderGives, leaderGives))
					return void(m_talks.erase(m_talks.begin() + ptrdiff_t(i)));
		}

		// An order runs: a choice the game core hands out now is this game's player's alone to see
		// (CvNetResearch::Execute, the next of several free techs), and already counted.
		bool inOrder = false;

	private:
		static bool in(int player) { return player >= 0 && player < kPlayers; }
		template <typename T> static void trim(std::vector<T>& v)
		{
			if (v.size() > size_t(kAsksKept))
				v.erase(v.begin());
		}
		static bool same(Trades a, Trades b)
		{
			const auto less = [](const Trade& x, const Trade& y) { return x.item != y.item ? x.item < y.item : x.data < y.data; };
			std::ranges::sort(a, less);
			std::ranges::sort(b, less);
			return a == b;
		}
		std::vector<Talk>::const_iterator find(int leader, int player, Ask ask, int data) const
		{
			return std::ranges::find_if(m_talks, [&](const Talk& t) { return t.leader == leader && t.player == player && t.ask == ask && (data < 0 || t.data == data); });
		}

		int m_techs[kPlayers] = {};
		Trades m_religions; // (player, slot)
		std::vector<Talk> m_talks;
	};

	inline Owed& owed()
	{
		static Owed all;
		return all;
	}

	// (a popup the game core queues for a player: Utility.cpp)
	void notePopup(const ::CvPopupInfo* popup, int player);

	// ---- a talk's event (CvPlayer::handleDiploEvent: the leader's, about the player who sends it)

	enum class TalkKind { Any, Asked, OwnSide };
	struct TalkFacts
	{
		bool leader = false;  // another player, alive, played by the AI
		bool asked = false;   // the leader came to the player with this (Owed::wasAsked)
		bool ownSide = false; // the leader is of the player's team, or its vassal
		bool war = true;      // for a war to join: the player's team may declare it
	};
	// Which of the events needs what. The names are CvEnums.h's DiploEventTypes, given as numbers so
	// this file needs nothing of the game core.
	struct TalkEvents
	{
		int giveHelp, acceptDemand, convert, revolution, joinWar, stopTrading, researchTech, targetCity;
	};
	inline std::string_view talkProblem(int event, const TalkEvents& e, const TalkFacts& f)
	{
		// (players do not talk through these: the game has no talk between two people)
		if (!f.leader)
			return "no leader to talk to";
		// (what a player answers a leader who came with it: by itself it would buy the leader's good
		// will, and a forced peace, for nothing)
		if ((event == e.giveHelp || event == e.acceptDemand || event == e.convert || event == e.revolution || event == e.joinWar || event == e.stopTrading) && !f.asked)
			return "the leader did not ask";
		if (event == e.joinWar && !f.war)
			return "no war to declare";
		// (what to research, which city to go for: a teammate's or a vassal's to be told)
		if ((event == e.researchTech || event == e.targetCity) && !f.ownSide)
			return "not the player's to tell";
		return {};
	}

	// ---- a deal made in a talk

	struct DealFacts
	{
		bool leader = false;  // as TalkFacts
		bool theirs = true;   // each side has what it gives, and may trade it (CvPlayer::canTradeItem)
		bool offered = false; // the leader came with this very deal (Owed::wasOffered)
		bool accepts = false; // the leader takes it now (CvPlayerAI::AI_considerOffer)
	};
	inline std::string_view dealProblem(const DealFacts& f)
	{
		if (!f.leader)
			return "no leader to deal with";
		// (first: the leader is asked about nothing that is not there, a city of no such number)
		if (!f.theirs)
			return "not theirs to trade";
		if (!f.offered && !f.accepts)
			return "the leader does not agree";
		return {};
	}

	// ---- messages of the game core

	struct ResearchFacts
	{
		int free = 0;       // over 0: a free tech
		bool owed = false;  // the game gave the player one to choose (Owed::freeTech)
		bool can = false;   // CvPlayer::canResearch
	};
	inline std::string_view researchProblem(const ResearchFacts& f)
	{
		if (f.free <= 0)
			return {}; // (CvPlayer::pushResearch looks for itself)
		return !f.owed ? "no free tech to choose" : !f.can ? "not a tech to research" : std::string_view();
	}

	struct WarFacts
	{
		bool war = false;    // to declare one; else to end one
		bool can = false;    // CvTeam::canDeclareWar
		bool vassal = false; // the other team is the player's vassal (the tribute it refused: CvDLLButtonPopup)
	};
	inline std::string_view warProblem(const WarFacts& f)
	{
		if (!f.war)
			return "peace is made in a talk"; // (no screen sends this: CvTeam::makePeace asks nobody)
		return f.can || f.vassal ? std::string_view() : "no war to declare";
	}
}
