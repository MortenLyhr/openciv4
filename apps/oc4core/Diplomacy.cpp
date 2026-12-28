#include "Diplomacy.h"
#include "Asked.h"
#include "Net.h"
#include "PlayerView.h"
#include "PythonHost.h"
#include "Told.h"
#include "Wire.h"

#include "CvDeal.h"
#include "CvDiploParameters.h"
#include "CvGameAI.h"
#include "CvGameCoreUtils.h"
#include "CvGlobals.h"
#include "CvMessageControl.h"
#include "CvPlayerAI.h"
#include "CvTeamAI.h"

#include <windows.h>

#include <algorithm>
#include <chrono>

namespace oc4::host
{
	namespace
	{
		CvPlayerAI& playerOf(int p) { return CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(p)); }

		void copy(const CLinkList<TradeData>& from, CLinkList<TradeData>& to)
		{
			to.clear();
			for (CLLNode<TradeData>* n = from.head(); n; n = from.next(n))
				to.insertAtEnd(n->m_data);
		}

		// The same item of a list (gold whatever its amount).
		bool same(const TradeData& item, int type, int data)
		{
			return item.m_eItemType == type && (CvDeal::isGold(item.m_eItemType) || !CvDeal::hasData(item.m_eItemType) || item.m_iData == data);
		}

		CLLNode<TradeData>* find(const CLinkList<TradeData>& list, int type, int data)
		{
			for (CLLNode<TradeData>* n = list.head(); n; n = list.next(n))
				if (same(n->m_data, type, data))
					return n;
			return nullptr;
		}

		void remove(CLinkList<TradeData>& list, int type, int data)
		{
			if (CLLNode<TradeData>* n = find(list, type, data))
				list.deleteNode(n);
		}

		std::wstring widen(const char* s)
		{
			if (!s || !*s)
				return {};
			const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
			std::wstring w(size_t(std::max(n, 1)) - 1, L'\0');
			MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
			return w;
		}
	}

	namespace
	{
		void put(wire::Out& o, const CLinkList<TradeData>& list)
		{
			o << list.getLength();
			for (CLLNode<TradeData>* n = list.head(); n; n = list.next(n))
				o << int(n->m_data.m_eItemType) << n->m_data.m_iData << int(n->m_data.m_bOffering) << int(n->m_data.m_bHidden);
		}

		// (from another program: whether there is such a thing, before anything looks it up)
		bool isThing(int type, int data)
		{
			const auto one = [&](int count) { return data >= 0 && data < count; };
			// (the counts of techs, civics and religions through the game core's Python: its library on Windows does not export them)
			switch (type)
			{
			case TRADE_TECHNOLOGIES: return one(int(PythonHost::askCore("core_getNumTechInfos", {}, 0)));
			case TRADE_RESOURCES: return one(GC.getNumBonusInfos());
			case TRADE_PEACE: case TRADE_WAR: case TRADE_EMBARGO: return one(MAX_CIV_TEAMS);
			case TRADE_CIVIC: return one(int(PythonHost::askCore("core_getNumCivicInfos", {}, 0)));
			case TRADE_RELIGION: return one(int(PythonHost::askCore("core_getNumReligionInfos", {}, 0)));
			case TRADE_GOLD: case TRADE_GOLD_PER_TURN: return data >= -1;
			default: return type >= 0 && type < NUM_TRADEABLE_HEADINGS;
			}
		}

		// Whether `owner` could put this on the table with `other` at all, or it is part of a deal they have. Nothing is said of other things:
		// a city of theirs not known, how much there is of a resource out of reach.
		bool onTable(PlayerTypes owner, PlayerTypes other, const TradeData& item)
		{
			if (item.m_eItemType == TRADE_PEACE_TREATY)
				return atWar(playerOf(owner).getTeam(), playerOf(other).getTeam());
			// (what CvPlayer::buildTradeTable looks at before it asks canTradeItem, which says yes to a city there is none of too)
			const int type = item.m_eItemType, data = item.m_iData;
			bool there = true;
			if (type == TRADE_CITIES)
				there = playerOf(owner).getCity(data) != nullptr;
			else if (type == TRADE_PEACE || type == TRADE_WAR || type == TRADE_EMBARGO)
				// (CvTeam::isAlive through the core's own Python: an exported int in the SDK, an inline bool in AdvCiv's core)
				there = !playerOf(owner).isHuman() && PythonHost::askCore("core_isTeamAlive", { data }, 0) != 0 && data != playerOf(owner).getTeam() && data != playerOf(other).getTeam();
			if (there && playerOf(owner).canTradeItem(other, item, false))
				return true;
			int at = 0;
			for (CvDeal* d = GC.getGame().firstDeal(&at); d; d = GC.getGame().nextDeal(&at))
			{
				const bool first = d->getFirstPlayer() == owner && d->getSecondPlayer() == other;
				if (!first && !(d->getSecondPlayer() == owner && d->getFirstPlayer() == other))
					continue;
				for (CLLNode<TradeData>* n = first ? d->headFirstTradesNode() : d->headSecondTradesNode(); n; n = first ? d->nextFirstTradesNode(n) : d->nextSecondTradesNode(n))
					if (same(n->m_data, item.m_eItemType, item.m_iData))
						return true;
			}
			return false;
		}

		void get(wire::In& in, CLinkList<TradeData>& list)
		{
			list.clear();
			for (size_t n = in.count(); n > 0; --n)
			{
				TradeData t;
				t.m_eItemType = TradeableItems(in.number());
				t.m_iData = in.number();
				t.m_bOffering = in.number() != 0;
				t.m_bHidden = in.number() != 0;
				if (isThing(t.m_eItemType, t.m_iData))
					list.insertAtEnd(t);
			}
		}

		// (of one player, for another; the referee's or an ordinary game's own)
		int greetingOf(PlayerTypes who, PlayerTypes p)
		{
			return playerOf(who).AI_isWillingToTalk(p) ? int(playerOf(who).AI_getGreeting(p)) : GC.getInfoTypeForString("AI_DIPLOCOMMENT_REFUSE_TO_TALK");
		}
	}

	int Diplomacy::greeting() const
	{
		if (!Net::get().shown())
			return greetingOf(m_who, m_player);
		wire::Out o = Asked::question(Ask::Greeting, m_who);
		auto in = Asked::answered(o);
		return in ? in->number() : GC.getInfoTypeForString("AI_DIPLOCOMMENT_REFUSE_TO_TALK");
	}

	std::vector<std::byte> Diplomacy::tableQuestion() const
	{
		wire::Out o = Asked::question(Ask::Table, m_who);
		put(o, m_ourOffer), put(o, m_theirOffer);
		return std::move(o.stream.data());
	}

	bool Diplomacy::onTheTable(PlayerTypes owner, PlayerTypes other, const TradeData& item) { return onTable(owner, other, item); }

	void Diplomacy::askTable()
	{
		const auto words = Net::get().ask(tableQuestion());
		takeTable(words ? *words : std::vector<std::byte>());
	}

	void Diplomacy::takeTable(const std::vector<std::byte>& words)
	{
		m_facts.clear();
		for (auto& side : m_most)
			side[0] = side[1] = 0;
		if (words.empty())
			return;
		wire::In in(words);
		in.byte(); // (what an Out begins with)
		get(in, m_ourInventory), get(in, m_theirInventory);
		for (auto& side : m_most)
			side[0] = in.number(), side[1] = in.number();
		for (size_t n = in.count(); n > 0; --n)
		{
			const bool theirs = in.number() != 0;
			const int type = in.number(), data = in.number();
			Fact& fact = m_facts[{ theirs, type, data }];
			fact.number = in.number();
			fact.denial = in.number();
			fact.name = Asked::read(in.wide());
		}
		m_connected = in.number() != 0;
	}

	namespace
	{
		// What the advisers and the score board want to know of a leader, asked for again after a while. Nobody waits for that: what was
		// said last is shown until the new answer is here.
		struct KeptTable
		{
			Diplomacy::Table table;
			std::vector<std::byte> said;
			bool has = false;
			uint32_t asked = 0; // (the question under way)
			std::chrono::steady_clock::time_point askedAt{}, until{};
		};
		std::map<int, KeptTable> g_tables;
	}

	void Diplomacy::askSoon(int who)
	{
		Diplomacy d;
		d.m_who = PlayerTypes(who);
		KeptTable& kept = g_tables[who];
		if (kept.asked)
			Net::get().forget(kept.asked);
		kept.asked = Net::get().askSoon(d.tableQuestion());
		kept.askedAt = std::chrono::steady_clock::now();
	}

	bool Diplomacy::tableCame(int who, const std::vector<std::byte>& words)
	{
		KeptTable& kept = g_tables[who];
		kept.asked = 0;
		kept.has = true;
		kept.until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
		if (words == kept.said)
			return false;
		kept.said = words;
		Diplomacy d;
		d.takeTable(words);
		kept.table.facts = std::move(d.m_facts);
		std::copy(&d.m_most[0][0], &d.m_most[0][0] + 4, &kept.table.most[0][0]);
		kept.table.connected = d.m_connected;
		return true;
	}

	void Diplomacy::forgetTables() { g_tables.clear(); }

	bool Diplomacy::tablesCame()
	{
		bool other = false;
		std::vector<std::byte> words;
		for (auto& [who, kept] : g_tables)
			if (kept.asked && Net::get().takeAnswer(kept.asked, words))
				other = tableCame(who, words) || other;
		return other;
	}

	const Diplomacy::Table& Diplomacy::tableOf(int who)
	{
		using Clock = std::chrono::steady_clock;
		KeptTable& kept = g_tables[who];
		const auto now = Clock::now();
		if (now >= kept.until && (!kept.asked || now - kept.askedAt > std::chrono::seconds(5)))
		{
			askSoon(who);
			// (the first time: all the leaders' at once, or a screen that shows them all would wait for one after the other)
			if (!kept.has)
				for (int p = 0; p < GC.getMAX_CIV_PLAYERS(); ++p)
					if (p != who && p != GC.getGame().getActivePlayer() && playerOf(p).isAlive() && !playerOf(p).isHuman() && playerOf(GC.getGame().getActivePlayer()).canContact(PlayerTypes(p)) && !g_tables[p].asked && !g_tables[p].has)
						askSoon(p);
		}
		if (!kept.has)
		{
			const auto words = Net::get().waitAnswer(std::exchange(kept.asked, 0), 3000);
			tableCame(who, words ? *words : std::vector<std::byte>());
		}
		return kept.table;
	}

	std::vector<std::byte> Diplomacy::answer(int seat, const std::vector<std::byte>& question)
	{
		wire::In in(question);
		const Ask what = Ask(in.byte());
		const int who = in.number();
		wire::Out o(0);
		// (whoever this player could talk to in the game)
		if (who < 0 || who >= GC.getMAX_CIV_PLAYERS() || who == seat || !playerOf(who).isAlive() || playerOf(who).isHuman() || !playerOf(seat).canContact(PlayerTypes(who)))
			return {};
		if (what == Ask::Greeting)
		{
			o << greetingOf(PlayerTypes(who), PlayerTypes(seat));
			return std::move(o.stream.data());
		}
		Diplomacy d;
		d.m_answering = true;
		d.m_player = PlayerTypes(seat);
		d.m_who = PlayerTypes(who);
		get(in, d.m_ourOffer), get(in, d.m_theirOffer);
		if (!Asked::sound(seat, who, d.m_ourOffer, d.m_theirOffer))
			return {};
		// (an offer that is on the table no longer is left out of what is said of it; nothing is agreed on with one)
		for (const bool theirs : { false, true })
		{
			CLinkList<TradeData>& offer = theirs ? d.m_theirOffer : d.m_ourOffer;
			for (CLLNode<TradeData>* n = offer.head(); n;)
				if (theirs ? onTable(d.m_who, d.m_player, n->m_data) : onTable(d.m_player, d.m_who, n->m_data))
					n = offer.next(n);
				else if (what != Ask::Table)
					return {};
				else
					n = offer.deleteNode(n);
		}
		d.rebuild();
		if (what == Ask::Table)
		{
			put(o, d.m_ourInventory), put(o, d.m_theirInventory);
			for (const bool theirs : { false, true })
				o << d.maxGold(theirs, false) << d.maxGold(theirs, true);
			std::map<std::tuple<bool, int, int>, Fact> facts;
			for (const bool theirs : { false, true })
				for (const auto* list : { theirs ? &d.m_theirInventory : &d.m_ourInventory, theirs ? &d.m_theirOffer : &d.m_ourOffer })
					for (CLLNode<TradeData>* n = list->head(); n; n = list->next(n))
					{
						const TradeData& t = n->m_data;
						const PlayerTypes owner = theirs ? d.m_who : d.m_player, other = theirs ? d.m_player : d.m_who;
						const bool gold = CvDeal::isGold(t.m_eItemType);
						Fact& fact = facts[{ theirs, int(t.m_eItemType), gold ? 0 : t.m_iData }];
						if (gold)
							fact.number = d.maxGold(theirs, t.m_eItemType == TRADE_GOLD_PER_TURN);
						else if (t.m_eItemType == TRADE_RESOURCES)
							fact.number = playerOf(owner).getNumTradeableBonuses(static_cast<BonusTypes>(t.m_iData));
						else if (t.m_eItemType == TRADE_CITIES)
						{
							CvWString text;
							CvString icon;
							playerOf(owner).getItemTradeString(other, false, false, t, text, icon);
							fact.name = Asked::keyed(text.GetCString());
						}
						fact.denial = playerOf(owner).getTradeDenial(other, t);
					}
			o << int(facts.size());
			for (const auto& [key, fact] : facts)
				o << int(std::get<0>(key)) << std::get<1>(key) << std::get<2>(key) << fact.number << fact.denial << fact.name;
			o << int(connected(d.m_player, d.m_who));
		}
		else if (what == Ask::Offer)
		{
			const bool accepted = playerOf(who).AI_considerOffer(PlayerTypes(seat), &d.m_ourOffer, &d.m_theirOffer, 1);
			if (accepted)
				Asked::proposed(seat, who, d.m_ourOffer, d.m_theirOffer);
			o << int(accepted);
		}
		else if (what == Ask::Counter)
		{
			CLinkList<TradeData> ours, theirs;
			const bool counter = playerOf(who).AI_counterPropose(PlayerTypes(seat), &d.m_ourOffer, &d.m_theirOffer, &d.m_ourInventory, &d.m_theirInventory, &ours, &theirs);
			o << int(counter);
			put(o, ours), put(o, theirs);
			if (counter)
			{
				for (CLLNode<TradeData>* n = ours.head(); n; n = ours.next(n))
					d.m_ourOffer.insertAtEnd(n->m_data);
				for (CLLNode<TradeData>* n = theirs.head(); n; n = theirs.next(n))
					d.m_theirOffer.insertAtEnd(n->m_data);
				Asked::proposed(seat, who, d.m_ourOffer, d.m_theirOffer);
			}
		}
		return std::move(o.stream.data());
	}

	Diplomacy::~Diplomacy()
	{
		// (a talk still up when the engine stops goes with the process: the game core may be gone)
	}

	void Diplomacy::begin(CvDiploParameters* params, PlayerTypes p)
	{
		// (shown at the next frame when nothing else is up; a talk waits in the player's queue, as
		// the original keeps it, saved with the game)
		if (Told::looking() || (params && p != NO_PLAYER && Told::referee() && Told::talk(p, *params)))
			delete params;
		else if (params && p != NO_PLAYER)
			playerOf(p).addDiplomacy(params);
	}

	void Diplomacy::ask(CvDiploParameters* params, PlayerTypes p)
	{
		if (params && p != NO_PLAYER)
			m_asked.push_back({ params, p });
	}

	bool Diplomacy::waiting() const
	{
		const PlayerTypes p = GC.getGame().getActivePlayer();
		return p != NO_PLAYER && !Told::looking() && !playerOf(p).getDiplomacy().empty();
	}

	bool Diplomacy::next(bool busy)
	{
		if (!active() && !m_asked.empty())
		{
			const auto [params, p] = m_asked.front();
			m_asked.erase(m_asked.begin());
			start(params, p);
			return true;
		}
		if (active() || busy || Told::looking()) // (the talks that wait are the player's)
			return false;
		// (a leader's talk waits for the player's turn: one an AI starts in its own turn, after the
		// player ended theirs, comes up when the player's next turn begins, as Wine shows it)
		const PlayerTypes p = GC.getGame().getActivePlayer();
		if (p == NO_PLAYER || !playerOf(p).isTurnActive() || playerOf(p).getDiplomacy().empty())
			return false;
		if (CvDiploParameters* params = playerOf(p).popFrontDiplomacy())
		{
			start(params, p);
			return true;
		}
		return false;
	}

	int g_lastDiplomacyPlayer = -1;
	thread_local int g_diplomacyPlayerOverride = -1;

	void Diplomacy::start(CvDiploParameters* params, PlayerTypes p)
	{
		m_params = params;
		m_player = p;
		m_who = params->getWhoTalkingTo();
		g_lastDiplomacyPlayer = m_who;
		// (the offers as the DLL gives them: "ours" are the player's, "theirs" the leader's)
		copy(params->getOurOfferList(), m_ourOffer);
		copy(params->getTheirOfferList(), m_theirOffer);
		m_aiOffer = !ourOfferEmpty() || !theirOfferEmpty();
		m_comment = params->getDiploComment();
		// The player's contact: the leader's greeting, or its refusal to talk.
		if (m_comment == NO_DIPLOCOMMENT)
			m_comment = greeting();
		// (trading: the player's Ctrl+click, and an AI's proposal, its items on the table)
		m_trading = m_comment == GC.getInfoTypeForString("AI_DIPLOCOMMENT_TRADING") || m_aiOffer;
		// (an AI's own offer: both lists closed, "Tradeable Items" alone, until the player
		// renegotiates (showAllTrade): seen in Wine, Roosevelt's offer at turn 168)
		m_showAll = !m_aiOffer;
		m_current = m_edited = false;
		m_aiText.clear();
		m_userComments.clear();
		rebuild();
		++m_version;
	}

	void Diplomacy::end()
	{
		delete m_params;
		m_params = nullptr;
		m_who = NO_PLAYER;
		m_ourOffer.clear();
		m_theirOffer.clear();
		m_ourInventory.clear();
		m_theirInventory.clear();
		m_userComments.clear();
		m_aiText.clear();
		m_trading = m_current = m_aiOffer = m_edited = false;
		m_showAll = true;
		++m_version;
	}

	std::vector<TextManager::Arg> Diplomacy::commentArgs() const
	{
		std::vector<TextManager::Arg> args;
		if (!m_params)
			return args;
		for (const FVariable& v : m_params->getDiploCommentArgs())
			switch (v.m_eType)
			{
			case FVARTYPE_WSTRING:
				args.emplace_back(std::wstring(v.m_wszValue ? v.m_wszValue : L""));
				break;
			case FVARTYPE_STRING:
				args.emplace_back(widen(v.m_szValue));
				break;
			case FVARTYPE_FLOAT:
				args.emplace_back(double(v.m_fValue));
				break;
			case FVARTYPE_DOUBLE:
				args.emplace_back(v.m_dValue);
				break;
			case FVARTYPE_UINT:
				args.emplace_back((long long)v.m_uiValue);
				break;
			default:
				args.emplace_back((long long)v.m_iValue);
				break;
			}
		return args;
	}

	int Diplomacy::data() const { return m_params ? m_params->getData() : -1; }

	void Diplomacy::setAIComment(int comment)
	{
		m_comment = comment;
		if (active())
			GC.getGame().handleDiplomacySetAIComment(static_cast<DiploCommentTypes>(comment));
		++m_version;
	}

	void Diplomacy::startTrade(bool renegotiate)
	{
		m_trading = true;
		if (renegotiate && active())
		{
			// The deals the two have: their items in the offers, as they stand.
			m_ourOffer.clear();
			m_theirOffer.clear();
			m_ourDeals.clear();
			m_theirDeals.clear();
			CvGame& game = GC.getGame();
			int i = 0;
			for (CvDeal* d = game.firstDeal(&i); d; d = game.nextDeal(&i))
			{
				const bool first = d->getFirstPlayer() == m_player && d->getSecondPlayer() == m_who, second = d->getFirstPlayer() == m_who && d->getSecondPlayer() == m_player;
				if (!first && !second)
					continue;
				for (CLLNode<TradeData>* n = d->headFirstTradesNode(); n; n = d->nextFirstTradesNode(n))
				{
					(first ? m_ourOffer : m_theirOffer).insertAtEnd(n->m_data);
					(first ? m_ourDeals : m_theirDeals).push_back(d->getID());
				}
				for (CLLNode<TradeData>* n = d->headSecondTradesNode(); n; n = d->nextSecondTradesNode(n))
				{
					(first ? m_theirOffer : m_ourOffer).insertAtEnd(n->m_data);
					(first ? m_theirDeals : m_ourDeals).push_back(d->getID());
				}
			}
			m_current = true;
			m_aiOffer = false;
		}
		rebuild();
		++m_version;
	}

	void Diplomacy::endTrade()
	{
		// The talk leaves the table, and the original clears it: an offer left on it ("Never
		// mind", an AI's proposal renegotiated and then dropped) is gone at the next proposal.
		m_trading = m_edited = false;
		if (m_current || !ourOfferEmpty() || !theirOfferEmpty())
		{
			m_ourOffer.clear();
			m_theirOffer.clear();
			m_current = m_aiOffer = false;
			rebuild();
		}
		++m_version;
	}

	void Diplomacy::showAllTrade(bool all)
	{
		m_trading = true;
		m_edited = false;
		m_showAll = all;
		if (all && m_current)
		{
			m_ourOffer.clear();
			m_theirOffer.clear();
			m_current = false;
		}
		rebuild();
		++m_version;
	}

	bool Diplomacy::atWar() const
	{
		return active() && ::atWar(playerOf(m_player).getTeam(), playerOf(m_who).getTeam());
	}

	bool Diplomacy::offerDeal()
	{
		if (!active())
			return false;
		rebuild();
		// (the leader's view: "theirs" is what the player gives)
		bool accepted = false;
		if (Net::get().shown())
		{
			wire::Out o = Asked::question(Ask::Offer, m_who);
			put(o, m_ourOffer), put(o, m_theirOffer);
			auto in = Asked::answered(o);
			accepted = in && in->number() != 0;
		}
		else
			accepted = playerOf(m_who).AI_considerOffer(m_player, &m_ourOffer, &m_theirOffer, 1);
		if (accepted)
			implementDeal();
		++m_version;
		return accepted;
	}

	bool Diplomacy::counterPropose()
	{
		if (!active())
			return false;
		rebuild();
		CLinkList<TradeData> ourCounter, theirCounter;
		// (the leader's view: "theirs" is the player's; what it adds to either side)
		if (Net::get().shown())
		{
			wire::Out o = Asked::question(Ask::Counter, m_who);
			put(o, m_ourOffer), put(o, m_theirOffer);
			auto in = Asked::answered(o);
			if (!in || in->number() == 0)
				return false;
			get(*in, ourCounter), get(*in, theirCounter);
		}
		else if (!playerOf(m_who).AI_counterPropose(m_player, &m_ourOffer, &m_theirOffer, &m_ourInventory, &m_theirInventory, &ourCounter, &theirCounter))
			return false;
		for (CLLNode<TradeData>* n = ourCounter.head(); n; n = ourCounter.next(n))
			m_ourOffer.insertAtEnd(n->m_data);
		for (CLLNode<TradeData>* n = theirCounter.head(); n; n = theirCounter.next(n))
			m_theirOffer.insertAtEnd(n->m_data);
		m_aiOffer = true;
		rebuild();
		++m_version;
		return true;
	}

	void Diplomacy::implementDeal()
	{
		if (!active() || (ourOfferEmpty() && theirOfferEmpty()))
			return;
		// (as the original: a message, in a multiplayer game every game's in the same frame)
		gDLL->sendImplementDealMessage(m_who, &m_ourOffer, &m_theirOffer);
		m_ourOffer.clear();
		m_theirOffer.clear();
		m_aiOffer = m_current = false;
		rebuild();
		++m_version;
	}

	void Diplomacy::declareWar()
	{
		// (the game's message, as the original sends it: the war ends the talk, endDiplomacy)
		if (active())
			CvMessageControl::getInstance().sendChangeWar(playerOf(m_who).getTeam(), true);
	}

	void Diplomacy::diploEvent(int event, int data1, int data2)
	{
		if (active())
			gDLL->sendDiploEvent(m_who, static_cast<DiploEventTypes>(event), data1, data2);
		++m_version;
	}

	bool Diplomacy::hasAnnualDeal() const
	{
		if (!active())
			return false;
		CvGame& game = GC.getGame();
		int i = 0;
		for (CvDeal* d = game.firstDeal(&i); d; d = game.nextDeal(&i))
		{
			if (!((d->getFirstPlayer() == m_player && d->getSecondPlayer() == m_who) || (d->getFirstPlayer() == m_who && d->getSecondPlayer() == m_player)))
				continue;
			for (CLLNode<TradeData>* n = d->headFirstTradesNode(); n; n = d->nextFirstTradesNode(n))
				if (CvDeal::isAnnual(n->m_data.m_eItemType))
					return true;
			for (CLLNode<TradeData>* n = d->headSecondTradesNode(); n; n = d->nextSecondTradesNode(n))
				if (CvDeal::isAnnual(n->m_data.m_eItemType))
					return true;
		}
		return false;
	}

	bool Diplomacy::theirVassalTribute() const { return CvDeal::isVassalTributeDeal(&m_theirOffer); }

	void Diplomacy::rebuild()
	{
		m_ourInventory.clear();
		m_theirInventory.clear();
		if (!active())
			return;
		if (Net::get().shown())
			return askTable();
		playerOf(m_player).buildTradeTable(m_who, m_ourInventory);
		playerOf(m_who).buildTradeTable(m_player, m_theirInventory);
		playerOf(m_player).updateTradeList(m_who, m_ourInventory, m_ourOffer, m_theirOffer);
		playerOf(m_who).updateTradeList(m_player, m_theirInventory, m_theirOffer, m_ourOffer);
		// (what is on offer is marked so in its list)
		for (auto [inventory, offer] : { std::pair{ &m_ourInventory, &m_ourOffer }, std::pair{ &m_theirInventory, &m_theirOffer } })
			for (CLLNode<TradeData>* n = inventory->head(); n; n = inventory->next(n))
				n->m_data.m_bOffering = find(*offer, n->m_data.m_eItemType, n->m_data.m_iData) != nullptr;
	}

	Diplomacy::Item Diplomacy::describe(PlayerTypes owner, const TradeData& data, bool offered) const
	{
		Item item;
		item.type = data.m_eItemType;
		item.data = data.m_iData;
		const PlayerTypes other = owner == m_player ? m_who : m_player;
		CvWString text;
		CvString icon;
		if (Net::get().shown())
		{
			const bool gold = CvDeal::isGold(data.m_eItemType);
			const auto it = m_facts.find({ owner == m_who, int(data.m_eItemType), gold ? 0 : data.m_iData });
			const Fact fact = it != m_facts.end() ? it->second : Fact{};
			item.denied = !offered && fact.denial != NO_DENIAL;
			if (gold)
				text = gDLL->getText(data.m_eItemType == TRADE_GOLD ? "TXT_KEY_TRADE_GOLD_NUM" : "TXT_KEY_TRADE_GOLD_PER_TURN_NUM", offered ? data.m_iData : fact.number);
			else if (data.m_eItemType == TRADE_RESOURCES)
			{
				const CvBonusInfo& bonus = GC.getBonusInfo(static_cast<BonusTypes>(data.m_iData));
				if (offered)
					text = gDLL->getText("TXT_KEY_TRADE_RESOURCE", bonus.getDescription(), fact.number + (m_current ? 1 : 0));
				else
					text.Format(L"%s (%d)", bonus.getDescription(), fact.number);
				icon = bonus.getButton();
			}
			else if (data.m_eItemType == TRADE_CITIES)
				text = fact.name;
			else
				playerOf(offered ? other : owner).getItemTradeString(offered ? owner : other, offered, m_current, data, text, icon);
			item.text = text.GetCString();
			item.icon = icon.GetCString();
			return item;
		}
		// (an item on offer is described by who gets it, "offered" to it by its owner; one of a
		// list by its owner)
		if (offered)
			playerOf(other).getItemTradeString(owner, true, m_current, data, text, icon);
		else
			playerOf(owner).getItemTradeString(other, false, m_current, data, text, icon);
		item.text = text.GetCString();
		item.icon = icon.GetCString();
		// (what its owner will not give: red in its list, the reason in its help)
		item.denied = !offered && playerOf(owner).getTradeDenial(other, data) != NO_DENIAL;
		return item;
	}

	std::vector<Diplomacy::Item> Diplomacy::inventory(bool theirs) const
	{
		std::vector<Item> out;
		if (!active())
			return out;
		const PlayerTypes owner = theirs ? m_who : m_player, other = theirs ? m_player : m_who;
		const CLinkList<TradeData>& list = theirs ? m_theirInventory : m_ourInventory;
		int heading = -1;
		for (CLLNode<TradeData>* n = list.head(); n; n = list.next(n))
		{
			if (n->m_data.m_bHidden || n->m_data.m_bOffering)
				continue;
			if (n->m_data.m_eItemType != heading)
			{
				heading = n->m_data.m_eItemType;
				CvWString text;
				CvString icon;
				if (playerOf(owner).getHeadingTradeString(other, n->m_data.m_eItemType, text, icon))
				{
					Item h;
					h.type = heading;
					h.heading = true;
					h.text = text.GetCString();
					h.icon = icon.GetCString();
					out.push_back(std::move(h));
				}
			}
			out.push_back(describe(owner, n->m_data, false));
		}
		return out;
	}

	std::vector<Diplomacy::Item> Diplomacy::offer(bool theirs) const
	{
		std::vector<Item> out;
		if (!active())
			return out;
		const CLinkList<TradeData>& list = theirs ? m_theirOffer : m_ourOffer;
		for (CLLNode<TradeData>* n = list.head(); n; n = list.next(n))
			out.push_back(describe(theirs ? m_who : m_player, n->m_data, true));
		return out;
	}

	std::vector<std::pair<int, int>> Diplomacy::offerData(bool theirs) const
	{
		std::vector<std::pair<int, int>> out;
		const CLinkList<TradeData>& list = theirs ? m_theirOffer : m_ourOffer;
		for (CLLNode<TradeData>* n = list.head(); n; n = list.next(n))
			out.emplace_back(int(n->m_data.m_eItemType), n->m_data.m_iData);
		return out;
	}

	void Diplomacy::toggle(bool theirs, bool fromOffer, int type, int data, int amount)
	{
		if (!active() || m_current)
			return;
		CLinkList<TradeData>& offer = theirs ? m_theirOffer : m_ourOffer;
		CLinkList<TradeData>& other = theirs ? m_ourOffer : m_theirOffer;
		// (a two-sided item, peace or open borders or a pact, is on both sides or on none)
		const bool dual = CvDeal::isDual(static_cast<TradeableItems>(type));
		if (fromOffer)
		{
			remove(offer, type, data);
			if (dual)
				remove(other, type, data);
		}
		else if (!find(offer, type, data))
		{
			TradeData item;
			setTradeItem(&item, static_cast<TradeableItems>(type), CvDeal::isGold(static_cast<TradeableItems>(type)) ? amount : data);
			offer.insertAtEnd(item);
			if (dual && !find(other, type, data))
				other.insertAtEnd(item);
		}
		m_aiOffer = false;
		m_edited = true;
		rebuild();
		++m_version;
	}

	bool Diplomacy::isDealRow(bool theirs, int row) const
	{
		const std::vector<int>& deals = theirs ? m_theirDeals : m_ourDeals;
		return active() && m_current && row >= 0 && size_t(row) < deals.size();
	}

	bool Diplomacy::cancelDeal(bool theirs, int row, std::wstring& reason)
	{
		if (!isDealRow(theirs, row))
			return false;
		CvDeal* d = GC.getGame().getDeal((theirs ? m_theirDeals : m_ourDeals)[size_t(row)]);
		if (!d)
			return false;
		CvWString why;
		if (!d->isCancelable(m_player, &why))
		{
			reason = gDLL->getText("TXT_KEY_POPUP_CANNOT_CANCEL_DEAL").GetCString();
			if (!why.empty())
				reason += L"\n" + std::wstring(why.GetCString());
			return false;
		}
		gDLL->sendKillDeal(d->getID(), true);
		// The talk starts again at the leader's greeting, the trade table closed and cleared (seen
		// in Wine: after "Absolutely, cancel this deal." the leader greets as at a new talk, with
		// its menu; not the current deals left, which a proposal would sign again).
		m_ourOffer.clear();
		m_theirOffer.clear();
		m_ourDeals.clear();
		m_theirDeals.clear();
		m_trading = m_current = m_aiOffer = false;
		m_showAll = true;
		m_comment = greeting();
		m_aiText.clear();
		m_userComments.clear();
		rebuild();
		++m_version;
		return true;
	}

	int Diplomacy::maxGold(bool theirs, bool perTurn) const
	{
		if (!active())
			return 0;
		if (Net::get().shown())
			return m_most[theirs][perTurn];
		const PlayerTypes owner = theirs ? m_who : m_player, other = theirs ? m_player : m_who;
		return perTurn ? playerOf(owner).AI_maxGoldPerTurnTrade(other) : playerOf(owner).AI_maxGoldTrade(other);
	}
}
