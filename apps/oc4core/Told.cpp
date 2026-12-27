#include "Told.h"

#include "DataStream.h"
#include "Diplomacy.h"
#include "Interface.h"
#include "Net.h"

#include "CvArtFileMgr.h"
#include "CvDiploParameters.h"
#include "CvGameAI.h"
#include "CvGlobals.h"
#include "CvInitCore.h"
#include "CvMap.h"
#include "CvPlayerAI.h"
#include "CvPlot.h"
#include "CvPopupInfo.h"
#include "CvTalkingHeadMessage.h"
#include "CvUnit.h"

#include <algorithm>
#include <deque>
#include <map>
#include <optional>

namespace oc4::host
{
	namespace
	{
		using Bytes = std::vector<std::byte>;
		enum What : uint8_t { Message = 1, Logged, Popup, Talk, Sound, Walk, Fight, Act, Found };
		constexpr size_t kMost = 4000; // (of a player who is away: the oldest go)

		std::map<int, std::deque<Bytes>> g_told; // by seat, of those who are or were in the game

		CvPlayerAI& playerOf(int p) { return CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(p)); }

		struct Out
		{
			MemoryStream stream;
			explicit Out(What what) { stream.Write(uint8_t(what)); }
			Out& operator<<(int v) { return stream.Write(v), *this; }
			Out& operator<<(float v) { return stream.Write(v), *this; }
			Out& operator<<(const std::string& s)
			{
				*this << int(s.size());
				for (const char c : s)
					stream.Write(uint8_t(c));
				return *this;
			}
			Out& operator<<(const std::wstring& s)
			{
				*this << int(s.size());
				for (const wchar_t c : s)
					*this << int(c);
				return *this;
			}
			Out& operator<<(const IDInfo& unit) { return *this << int(unit.eOwner) << unit.iID; }
		};

		struct In
		{
			MemoryStream stream;
			explicit In(Bytes b) : stream(std::move(b)) {}
			uint8_t byte()
			{
				uint8_t v = 0;
				stream.Read(&v);
				return v;
			}
			int number()
			{
				int v = 0;
				stream.Read(&v);
				return v;
			}
			float real()
			{
				float v = 0;
				stream.Read(&v);
				return v;
			}
			size_t count() { return size_t(std::clamp(number(), 0, int(stream.data().size()))); }
			std::string text()
			{
				std::string s(count(), 0);
				for (char& c : s)
					c = char(byte());
				return s;
			}
			std::wstring wide()
			{
				std::wstring s(count(), 0);
				for (wchar_t& c : s)
					c = wchar_t(number());
				return s;
			}
			IDInfo unit()
			{
				const int owner = number();
				return IDInfo(PlayerTypes(owner), number());
			}
		};

		void put(int seat, Bytes b)
		{
			if (const auto it = g_told.find(seat); it != g_told.end())
			{
				it->second.push_back(std::move(b));
				if (it->second.size() > kMost)
					it->second.pop_front();
			}
		}

		bool here(int seat) { return g_told.contains(seat) && std::ranges::count(Net::get().present(), seat); }

		Bytes ofMessage(What what, const CvTalkingHeadMessage& m, bool force)
		{
			Out o(what);
			o << m.getTurn() << m.getLength() << std::wstring(m.getDescription()) << std::string(m.getSound().c_str()) << int(m.getMessageType()) << std::string(m.getIcon().c_str())
			  << int(m.getFlashColor()) << m.getX() << m.getY() << int(m.getOffScreenArrows()) << int(m.getOnScreenArrows()) << int(m.getFromPlayer()) << int(m.getTarget()) << int(force);
			return std::move(o.stream.data());
		}

		void takeWaiting(int seat) // (what waits in the game, as in a save)
		{
			auto& popups = const_cast<CvPopupQueue&>(playerOf(seat).getPopups());
			for (CvPopupInfo* info : popups)
			{
				Out o(Popup);
				o << 0;
				info->write(o.stream);
				put(seat, std::move(o.stream.data()));
				delete info;
			}
			popups.clear();
			while (CvDiploParameters* talk = playerOf(seat).popFrontDiplomacy())
			{
				Out o(Talk);
				talk->write(o.stream);
				put(seat, std::move(o.stream.data()));
				delete talk;
			}
		}
	}

	bool Told::referee() { return Net::hides() && Net::get().isHost(); }

	void Told::enters(int seat, bool fresh)
	{
		auto& told = g_told[seat];
		if (fresh)
		{
			told.clear();
			for (const CvTalkingHeadMessage& m : playerOf(seat).getGameMessages())
				put(seat, ofMessage(Logged, m, false));
		}
		takeWaiting(seat);
	}

	void Told::message(int seat, const CvTalkingHeadMessage& m, bool force)
	{
		put(seat, ofMessage(Message, m, force));
	}

	bool Told::popup(int seat, const CvPopupInfo& info, bool front)
	{
		if (!here(seat))
			return false;
		Out o(Popup);
		o << int(front);
		info.write(o.stream);
		put(seat, std::move(o.stream.data()));
		return true;
	}

	bool Told::talk(int seat, const CvDiploParameters& params)
	{
		if (!here(seat))
			return false;
		Out o(Talk);
		params.write(o.stream);
		put(seat, std::move(o.stream.data()));
		return true;
	}

	void Told::sound(const char* script, int id, int type, float x, float y, float z)
	{
		const int seat = GC.getInitCore().getActivePlayer();
		if (!here(seat))
			return;
		Out o(Sound);
		o << std::string(script ? script : "") << id << type << x << y << z;
		put(seat, std::move(o.stream.data()));
	}

	Told::As::As(int seat)
	{
		if (!referee() || seat < 0 || seat >= GC.getMAX_CIV_PLAYERS() || !here(seat))
			return;
		m_on = true;
		m_before = GC.getInitCore().getActivePlayer();
		GC.getInitCore().setActivePlayer(PlayerTypes(seat));
	}

	Told::As::~As()
	{
		if (m_on)
			GC.getInitCore().setActivePlayer(m_before);
	}

	namespace
	{
		std::optional<PlayerTypes> g_before; // (who was at the screen as the fight began)
	}

	void Told::fightBegins()
	{
		if (!referee() || g_before || GC.getInitCore().getActivePlayer() != NO_PLAYER)
			return;
		for (const int seat : Net::get().present())
		{
			int at = 0;
			for (CvUnit* u = playerOf(seat).firstUnit(&at); u; u = playerOf(seat).nextUnit(&at))
				// (setCombatUnit has just been called for both, and the length of the fight is not set yet)
				if (u->getCombatUnit())
				{
					g_before = GC.getInitCore().getActivePlayer();
					GC.getInitCore().setActivePlayer(PlayerTypes(seat));
					return;
				}
		}
	}

	void Told::over()
	{
		if (g_before)
			GC.getInitCore().setActivePlayer(*std::exchange(g_before, {}));
	}

	void Told::gather()
	{
		over();
		const auto seen = Entities::takeSeen();
		if (seen.walks.empty() && seen.battles.empty() && seen.actions.empty() && seen.foundings.empty())
			return;
		for (const auto& [seat, list] : g_told)
		{
			const TeamTypes team = playerOf(seat).getTeam();
			const auto sees = [&](int x, int y) {
				const CvPlot* plot = GC.getMap().plot(x, y);
				return plot && plot->isVisible(team, false);
			};
			const auto unitSeen = [&](const IDInfo& id) {
				const CvUnit* u = id.eOwner >= 0 ? playerOf(id.eOwner).getUnit(id.iID) : nullptr;
				return u && (u->getTeam() == team || !u->isInvisible(team, false));
			};
			for (const Entities::Movement& w : seen.walks)
			{
				if (!unitSeen(w.unit) || w.plots.empty())
					continue;
				size_t from = w.plots.size(); // (the end of the walk, as far as it is seen)
				while (from > 0 && sees(w.plots[from - 1].first, w.plots[from - 1].second))
					--from;
				if (w.plots.size() - from < 2)
					continue;
				Out o(Walk);
				o << w.unit << w.seconds << int(w.plots.size() - from);
				for (; from < w.plots.size(); ++from)
					o << w.plots[from].first << w.plots[from].second;
				put(seat, std::move(o.stream.data()));
			}
			for (const Entities::Battle& b : seen.battles)
			{
				if (!sees(b.defenderX, b.defenderY))
					continue;
				Out o(Fight);
				o << b.attacker << b.defender << b.attackerX << b.attackerY << b.defenderX << b.defenderY << b.firstStrikes[0] << b.firstStrikes[1] << b.slices << b.held << b.collateral
				  << int(b.surrender) << int(b.rounds.size());
				for (const auto& r : b.rounds)
					o << int(r.ranged) << r.killed[0] << r.killed[1] << r.alive[0] << r.alive[1];
				put(seat, std::move(o.stream.data()));
			}
			for (const Entities::Action& a : seen.actions)
			{
				if (!sees(a.targetX, a.targetY) || !unitSeen(a.unit))
					continue;
				Out o(Act);
				o << a.unit << a.mission << a.targetX << a.targetY << a.effect << a.seconds;
				put(seat, std::move(o.stream.data()));
			}
			for (const Entities::Founding& f : seen.foundings)
			{
				if (!sees(f.x, f.y))
					continue;
				Out o(Found);
				o << f.x << f.y << f.owner << f.direction << int(f.figures.size());
				for (const CvArtInfoUnit* art : f.figures)
					o << std::string(art->getTag());
				put(seat, std::move(o.stream.data()));
			}
		}
	}

	std::vector<std::byte> Told::take(int seat)
	{
		Bytes all;
		const auto it = g_told.find(seat);
		if (it == g_told.end())
			return all;
		for (const Bytes& b : it->second)
		{
			for (int i = 0; i < 4; ++i)
				all.push_back(std::byte(b.size() >> (8 * i)));
			all.insert(all.end(), b.begin(), b.end());
		}
		it->second.clear();
		return all;
	}

	void Told::untake(int seat, std::vector<std::byte> told)
	{
		auto& list = g_told[seat];
		size_t place = 0;
		for (size_t at = 0; at + 4 <= told.size();)
		{
			size_t size = 0;
			for (int i = 0; i < 4; ++i)
				size |= size_t(told[at++]) << (8 * i);
			list.insert(list.begin() + std::ptrdiff_t(place++), Bytes(told.begin() + std::ptrdiff_t(at), told.begin() + std::ptrdiff_t(at + size)));
			at += size;
		}
	}

	void Told::play(const std::vector<std::byte>& told, Interface& ui, Diplomacy& diplomacy)
	{
		const PlayerTypes me = GC.getInitCore().getActivePlayer();
		if (me == NO_PLAYER)
			return;
		Entities::Seen seen;
		int count[10]{};
		for (size_t at = 0; at + 4 <= told.size();)
		{
			size_t size = 0;
			for (int i = 0; i < 4; ++i)
				size |= size_t(told[at++]) << (8 * i);
			if (size > told.size() - at)
				return;
			In in(Bytes(told.begin() + std::ptrdiff_t(at), told.begin() + std::ptrdiff_t(at + size)));
			at += size;
			const What what = What(in.byte());
			++count[std::min(int(what), 9)];
			switch (what)
			{
			case Message:
			case Logged:
			{
				const int turn = in.number(), length = in.number();
				const std::wstring text = in.wide();
				const std::string sound = in.text();
				const auto type = InterfaceMessageTypes(in.number());
				const std::string icon = in.text();
				const auto colour = ColorTypes(in.number());
				const int x = in.number(), y = in.number();
				const bool off = in.number() != 0, on = in.number() != 0;
				const int from = in.number(), target = in.number();
				const bool force = in.number() != 0;
				if (what == Message && type != MESSAGE_TYPE_COMBAT_MESSAGE && type != MESSAGE_TYPE_QUEST)
				{
					ui.addMessage(me, force, length, text.c_str(), sound.empty() ? nullptr : sound.c_str(), type, icon.empty() ? nullptr : icon.c_str(), colour, x, y, off, on);
					break;
				}
				CvTalkingHeadMessage m(turn, length, text.c_str(), sound.c_str(), type, icon.c_str(), colour, x, y, off, on);
				m.setFromPlayer(PlayerTypes(from));
				m.setTarget(ChatTargetTypes(target));
				playerOf(me).addMessage(m);
				ui.dirtyTurnLog(me);
				break;
			}
			case Popup:
			{
				const bool front = in.number() != 0;
				auto* info = new CvPopupInfo();
				info->read(in.stream);
				ui.addPopup(info, me, false, front);
				break;
			}
			case Talk:
			{
				auto* params = new CvDiploParameters(NO_PLAYER);
				params->read(in.stream);
				diplomacy.begin(params, me);
				break;
			}
			case Sound:
			{
				const std::string script = in.text();
				const int id = in.number(), type = in.number();
				const float x = in.real(), y = in.real(), z = in.real();
				script.empty() ? ui.playGeneralSound(id, type, NiPoint3(x, y, z)) : ui.playGeneralSound(script.c_str(), NiPoint3(x, y, z));
				break;
			}
			case Walk:
			{
				Entities::Movement w;
				w.unit = in.unit();
				w.seconds = in.real();
				for (size_t n = in.count(); n > 0; --n)
				{
					const int x = in.number();
					w.plots.push_back({ x, in.number() });
				}
				seen.walks.push_back(std::move(w));
				break;
			}
			case Fight:
			{
				Entities::Battle b;
				b.attacker = in.unit(), b.defender = in.unit();
				for (int* v : { &b.attackerX, &b.attackerY, &b.defenderX, &b.defenderY, &b.firstStrikes[0], &b.firstStrikes[1], &b.slices, &b.held, &b.collateral })
					*v = in.number();
				b.surrender = in.number() != 0;
				for (size_t n = in.count(); n > 0; --n)
				{
					auto& r = b.rounds.emplace_back();
					r.ranged = in.number() != 0;
					for (int* v : { &r.killed[0], &r.killed[1], &r.alive[0], &r.alive[1] })
						*v = in.number();
				}
				seen.battles.push_back(std::move(b));
				break;
			}
			case Act:
			{
				Entities::Action a;
				a.unit = in.unit();
				a.mission = in.number(), a.targetX = in.number(), a.targetY = in.number();
				a.effect = in.text();
				a.seconds = in.real();
				seen.actions.push_back(std::move(a));
				break;
			}
			case Found:
			{
				Entities::Founding f;
				f.x = in.number(), f.y = in.number(), f.owner = in.number(), f.direction = in.number();
				for (size_t n = in.count(); n > 0; --n)
					if (const CvArtInfoUnit* art = CvArtFileMgr::GetInstance().getUnitArtInfo(in.text().c_str()))
						f.figures.push_back(art);
				seen.foundings.push_back(std::move(f));
				break;
			}
			default:
				return;
			}
		}
		if (!told.empty())
			std::printf("  told: %d messages (%d of the log), %d windows, %d talks, %d sounds, %d walks, %d fights, %d actions, %d foundings\n", count[Message], count[Logged],
				count[Popup], count[Talk], count[Sound], count[Walk], count[Fight], count[Act], count[Found]);
		Entities::show(std::move(seen));
	}
}
