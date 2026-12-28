#include "Asked.h"

#include "Diplomacy.h"
#include "Net.h"
#include "OrderCheck.h"
#include "PythonHost.h"
#include "Text.h"
#include "Told.h"

#include "CvDeal.h"
#include "CvDiploParameters.h"
#include "CvDLLPythonIFaceBase.h"
#include "CvDLLWidgetData.h"
#include "CvGameAI.h"
#include "CvGlobals.h"
#include "CvInitCore.h"
#include "CvPlayerAI.h"
#include "CyArgsList.h"
#include "CvTeamAI.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>
#include <set>

namespace oc4::host
{
	thread_local bool g_askedInTalk = false;

	namespace
	{
		using Clock = std::chrono::steady_clock;
		constexpr uint8_t kHelp = 100, kScreen = 101; // (beside Diplomacy::Ask)

		TextManager* g_text = nullptr;
		OrderLimits g_limits;

		CvPlayerAI& playerOf(int p) { return CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(p)); }

		// A deal's two sides, whatever the order of the items.
		using Side = std::multiset<std::pair<int, int>>;
		using Deal = std::pair<Side, Side>;
		struct Proposal
		{
			int turn = 0;
			Deal deal;
		};
		std::map<std::pair<int, int>, std::vector<Proposal>> g_proposals; // (by the player and the AI)

		Side sideOf(const CLinkList<TradeData>& list)
		{
			Side side;
			for (CLLNode<TradeData>* n = list.head(); n; n = list.next(n))
				side.insert({ int(n->m_data.m_eItemType), CvDeal::hasData(n->m_data.m_eItemType) || CvDeal::isGold(n->m_data.m_eItemType) ? n->m_data.m_iData : -1 });
			return side;
		}

		// The help kept a moment: it is asked for at every frame the mouse is there.
		struct Kept
		{
			Clock::time_point until;
			std::wstring text;
		};
		std::mutex g_helpMutex;
		std::map<std::vector<int>, Kept> g_help;

		std::vector<int> g_minds;                     // the player's: leader, about whom, attitude
		std::map<int, std::vector<int>> g_mindsSent;  // the referee's, by seat
		Clock::time_point g_mindsNext;

		bool knows(int seat, int p)
		{
			return p >= 0 && p < GC.getMAX_CIV_PLAYERS() && playerOf(p).isAlive() && (p == seat || playerOf(seat).canContact(PlayerTypes(p)));
		}

		std::vector<std::byte> helpFor(int seat, wire::In& in)
		{
			const int who = in.number();
			CvWidgetDataStruct w{};
			const int type = in.number();
			w.m_eWidgetType = static_cast<WidgetTypes>(type);
			w.m_iData1 = in.number();
			w.m_iData2 = in.number();
			w.m_bOption = in.number() != 0;
			if (type == WIDGET_TRADE_ITEM)
			{
				CLinkList<TradeData> item, none;
				TradeData t;
				setTradeItem(&t, static_cast<TradeableItems>(w.m_iData1), w.m_iData2);
				item.insertAtEnd(t);
				if (!knows(seat, who) || who == seat || playerOf(who).isHuman() || !Asked::sound(seat, who, item, none) || !(Diplomacy::onTheTable(PlayerTypes(who), PlayerTypes(seat), t) || Diplomacy::onTheTable(PlayerTypes(seat), PlayerTypes(who), t)))
					return {};
			}
			else if (!(type == WIDGET_CONTACT_CIV && knows(seat, w.m_iData1)) && !(type == WIDGET_LEADERHEAD && knows(seat, w.m_iData1) && (w.m_iData2 == NO_PLAYER || knows(seat, w.m_iData2))))
				return {};
			CvWStringBuffer text;
			g_diplomacyPlayerOverride = type == WIDGET_TRADE_ITEM ? who : -1;
			g_askedInTalk = type == WIDGET_TRADE_ITEM;
			CvDLLWidgetData::getInstance().parseHelp(text, w);
			g_diplomacyPlayerOverride = -1;
			g_askedInTalk = false;
			wire::Out o(0);
			o << std::wstring(text.getCString());
			return std::move(o.stream.data());
		}
	}

	void Asked::setText(TextManager& text) { g_text = &text; }

	std::wstring Asked::keyed(const std::wstring& text) { return g_text ? g_text->keyed(text) : text; }

	std::wstring Asked::read(const std::wstring& keyed) { return g_text ? g_text->read(keyed) : keyed; }

	std::optional<wire::In> Asked::answered(wire::Out& question)
	{
		auto words = Net::get().ask(question.stream.data());
		if (!words || words->empty())
			return {};
		std::optional<wire::In> in(std::in_place, std::move(*words));
		in->byte(); // (what an Out begins with)
		return in;
	}

	void Asked::help(CvWStringBuffer& text, CvWidgetDataStruct& w)
	{
		const int type = w.m_eWidgetType, me = GC.getInitCore().getActivePlayer();
		const auto other = [&](int p) { return p >= 0 && p < GC.getMAX_CIV_PLAYERS() && p != me && !playerOf(p).isHuman() && knows(me, p); };
		if (!Net::get().shown() || me == NO_PLAYER || !(type == WIDGET_TRADE_ITEM ? gDLL->isDiplomacy() : (type == WIDGET_CONTACT_CIV || type == WIDGET_LEADERHEAD) && other(w.m_iData1)))
			return CvDLLWidgetData::getInstance().parseHelp(text, w);
		wire::Out o(kHelp);
		const std::vector<int> what{ type == WIDGET_TRADE_ITEM ? gDLL->getDiplomacyPlayer() : -1, type, w.m_iData1, w.m_iData2, int(w.m_bOption) };
		for (const int v : what)
			o << v;
		const auto now = Clock::now();
		std::lock_guard lock(g_helpMutex);
		if (const auto it = g_help.find(what); it != g_help.end() && it->second.until > now)
			return text.assign(it->second.text.c_str());
		std::erase_if(g_help, [&](const auto& kept) { return kept.second.until <= now; });
		auto in = answered(o);
		Kept& kept = g_help[what];
		kept.until = Clock::now() + std::chrono::seconds(3);
		kept.text = in ? in->wide() : std::wstring();
		text.assign(kept.text.c_str());
	}

	std::string Asked::screen(int what, int which)
	{
		wire::Out o(kScreen);
		o << what << which;
		const auto words = Net::get().shown() ? Net::get().ask(o.stream.data()) : std::nullopt;
		return words && !words->empty() ? std::string(reinterpret_cast<const char*>(words->data()) + 1, words->size() - 1) : std::string();
	}

	void Asked::answer(const OrderLimits& limits)
	{
		if (g_text)
			g_text->remember();
		g_limits = limits;
		for (const Net::Question& q : Net::get().takeQuestions())
		{
			std::vector<std::byte> words;
			if (!q.words.empty() && q.seat >= 0 && q.seat < GC.getMAX_CIV_PLAYERS() && playerOf(q.seat).isAlive())
			{
				const Told::As as(q.seat);
				if (uint8_t(q.words[0]) == kHelp)
				{
					wire::In in(q.words);
					in.byte();
					words = helpFor(q.seat, in);
				}
				else if (uint8_t(q.words[0]) == kScreen)
				{
					wire::In in(q.words);
					in.byte();
					CyArgsList args;
					args.add(in.number());
					args.add(in.number());
					CvString said;
					const PythonHost::Own own;
					if (gDLL->getPythonIFace()->callFunction("oc4referee", "answer", args.makeFunctionArgs(), &said))
					{
						wire::Out o(0);
						for (const char c : std::string(said.c_str()))
							o.stream.Write(uint8_t(c));
						words = std::move(o.stream.data());
					}
				}
				else
					words = Diplomacy::answer(q.seat, q.words);
			}
			Net::get().answer(q, words);
		}
	}

	bool Asked::sound(int seat, int who, const CLinkList<TradeData>& ours, const CLinkList<TradeData>& theirs)
	{
		// (the order that would make this deal, checked as one: OrderCheck.h)
		std::vector<std::byte> order{ std::byte(Command::Deal) };
		const auto put = [&](int v) {
			for (int i = 0; i < 4; ++i)
				order.push_back(std::byte((unsigned(v) >> (8 * i)) & 0xFF));
		};
		put(seat), put(who);
		for (const auto* list : { &ours, &theirs })
		{
			put(list->getLength());
			for (CLLNode<TradeData>* n = list->head(); n; n = list->next(n))
				put(int(n->m_data.m_eItemType)), put(n->m_data.m_iData), put(n->m_data.m_bOffering), put(n->m_data.m_bHidden);
		}
		return OrderCheck::problem(order, seat, g_limits).empty();
	}

	void Asked::proposed(int seat, const CvDiploParameters& params)
	{
		if (params.getOurOfferList().getLength() + params.getTheirOfferList().getLength() > 0)
			proposed(seat, params.getWhoTalkingTo(), params.getOurOfferList(), params.getTheirOfferList());
	}

	void Asked::proposed(int seat, int who, const CLinkList<TradeData>& ours, const CLinkList<TradeData>& theirs)
	{
		std::vector<Proposal>& all = g_proposals[{ seat, who }];
		all.push_back({ GC.getGame().getGameTurn(), { sideOf(ours), sideOf(theirs) } });
		if (all.size() > 50)
			all.erase(all.begin());
	}

	bool Asked::agreed(int seat, int who, const CLinkList<TradeData>& ours, const CLinkList<TradeData>& theirs)
	{
		// (people do not trade with each other in this engine yet: no window asks the other)
		if (!knows(seat, seat) || !knows(seat, who) || seat == who || playerOf(who).isHuman())
			return false;
		const Deal deal{ sideOf(ours), sideOf(theirs) };
		std::vector<Proposal>& all = g_proposals[{ seat, who }];
		const int turn = GC.getGame().getGameTurn();
		// (an AI's talk may wait for the player's next turn)
		std::erase_if(all, [&](const Proposal& p) { return p.turn < turn - 1; });
		if (const auto it = std::ranges::find(all, deal, &Proposal::deal); it != all.end())
		{
			all.erase(it); // (once)
			return true;
		}
		return playerOf(who).AI_considerOffer(PlayerTypes(seat), &ours, &theirs, 1);
	}

	void Asked::minds()
	{
		const auto now = Clock::now();
		if (now < g_mindsNext)
			return;
		g_mindsNext = now + std::chrono::seconds(1);
		const auto present = Net::get().present();
		std::erase_if(g_mindsSent, [&](const auto& sent) { return !std::ranges::count(present, sent.first); });
		for (const int seat : present)
		{
			std::vector<int> values;
			for (int p = 0; p < GC.getMAX_CIV_PLAYERS(); ++p)
				if (knows(seat, p) && !playerOf(p).isHuman())
					for (int q = 0; q < GC.getMAX_CIV_PLAYERS(); ++q)
						if (q != p && knows(seat, q) && playerOf(p).getTeam() != playerOf(q).getTeam() && playerOf(p).canContact(PlayerTypes(q)))
							values.insert(values.end(), { p, q, int(static_cast<CvPlayer&>(playerOf(p)).AI_getAttitude(PlayerTypes(q))) });
			if (std::vector<int>& sent = g_mindsSent[seat]; sent != values)
				Told::minds(seat, sent = std::move(values));
		}
	}

	void Asked::setMinds(std::vector<int> values) { g_minds = std::move(values); }

	void Asked::applyMinds()
	{
		// The leader's attitude follows from what is not known here; what is missing goes into the part a scenario may add
		// (AI_setAttitudeExtra), the least that gives the attitude the referee told.
		for (size_t i = 0; i + 2 < g_minds.size(); i += 3)
		{
			const int p = g_minds[i], wanted = g_minds[i + 2];
			const auto q = PlayerTypes(g_minds[i + 1]);
			if (p < 0 || p >= GC.getMAX_CIV_PLAYERS() || q < 0 || q >= GC.getMAX_CIV_PLAYERS() || !playerOf(p).isAlive())
				continue;
			CvPlayer& leader = playerOf(p);
			leader.AI_setAttitudeExtra(q, 0);
			const int now = leader.AI_getAttitude(q);
			for (int extra = 1; extra <= 100 && int(leader.AI_getAttitude(q)) != wanted; ++extra)
				leader.AI_setAttitudeExtra(q, now < wanted ? extra : -extra);
			if (int(leader.AI_getAttitude(q)) != wanted)
				leader.AI_setAttitudeExtra(q, 0);
		}
	}
}
