#include "PlayerView.h"

#include "CvGameCoreDLL.h"
#include "CvArea.h"
#include "CvCityAI.h"
#include "CvGameAI.h"
#include "CvGlobals.h"
#include "CvInitCore.h"
#include "CvMap.h"
#include "CvPlayerAI.h"
#include "CvPlot.h"
#include "CvSelectionGroupAI.h"
#include "CvStatistics.h"
#include "CvTeamAI.h"
#include "CvUnitAI.h"
#include "CvEventReporter.h"
#include "FFreeListTrashArray.h"

#include "DataStream.h"

#include <zlib.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <deque>
#include <format>
#include <initializer_list>
#include <map>
#include <set>
#include <stdexcept>
#include <unordered_map>

// (Making a view reads the game core's players, cities and units one by one, which its library on Windows does not export. A player's
// program there does without; a referee runs elsewhere.)
#ifndef _WIN32
#define OC4_REFEREE 1
#endif

namespace oc4::host
{
	namespace
	{
		using Bytes = std::vector<std::byte>;

		// A stream that also knows where each of the game core's writes begins (the numbers below are the places in its write functions).
		class Tape : public MemoryStream
		{
		public:
			struct Mark
			{
				size_t at;
				uint32_t count;
			};
			std::vector<Mark> marks;
			struct Enough
			{
			};
			size_t most = size_t(-1); // (writes wanted: the next one ends it)

			void mark(int count)
			{
				if (marks.size() >= most && !m_string)
					throw Enough{};
				if (!m_string) // (a string's length is written as a number: one mark for all of it)
					marks.push_back({ data().size(), uint32_t(std::max(count, 0)) });
			}
			size_t at(size_t m) const { return m < marks.size() ? marks[m].at : data().size(); }
			size_t width(size_t m) const { return marks[m].count ? (at(m + 1) - at(m)) / marks[m].count : 0; } // (of one number there)
			template <class T>
			T get(size_t m, size_t i = 0) const
			{
				const std::byte* p = data().data() + at(m) + i * width(m);
				if (m >= marks.size() || i >= marks[m].count)
					throw std::runtime_error("player view: read past a write's end");
				int64_t v = 0;
				switch (width(m))
				{
				case 1: v = int8_t(*p); break;
				case 2: { int16_t w; std::memcpy(&w, p, 2); v = w; break; }
				case 4: { int32_t w; std::memcpy(&w, p, 4); v = w; break; }
				default: throw std::runtime_error("player view: not a number at " + std::to_string(m));
				}
				return T(v);
			}
			template <class T>
			void set(size_t m, T value, size_t i = 0)
			{
				const int64_t v = int64_t(value);
				const size_t n = m < marks.size() ? width(m) : 0;
				if (i >= (m < marks.size() ? marks[m].count : 0) || (n != 1 && n != 2 && n != 4))
					throw std::runtime_error("player view: not a number at " + std::to_string(m));
				std::memcpy(data().data() + at(m) + i * n, &v, n); // (little-endian)
			}
			void clear(size_t m) { std::fill(data().begin() + ptrdiff_t(at(m)), data().begin() + ptrdiff_t(at(m + 1)), std::byte{}); }
			void append(Bytes& out, size_t from, size_t to) const { out.insert(out.end(), data().begin() + ptrdiff_t(at(from)), data().begin() + ptrdiff_t(at(to))); }

			using MemoryStream::Write;
#define OC4_TAPE(type)                                                                                  \
	void Write(type v) override { mark(1), MemoryStream::Write(v); }                                \
	void Write(int n, const type v[]) override { mark(n), MemoryStream::Write(n, v); }
			OC4_TAPE(char)
			OC4_TAPE(byte)
			OC4_TAPE(bool)
			OC4_TAPE(short)
			OC4_TAPE(unsigned short)
			OC4_TAPE(int)
			OC4_TAPE(unsigned int)
			OC4_TAPE(long)
			OC4_TAPE(unsigned long)
			OC4_TAPE(float)
			OC4_TAPE(double)
#undef OC4_TAPE
			void again() { data().clear(), marks.clear(), Rewind(); }
			template <class F>
			unsigned int text(int n, const F& write)
			{
				mark(n);
				const bool before = std::exchange(m_string, true);
				const unsigned int r = write();
				m_string = before;
				return r;
			}
			unsigned int WriteString(const wchar* s) override { return text(1, [&] { return MemoryStream::WriteString(s); }); }
			unsigned int WriteString(const char* s) override { return text(1, [&] { return MemoryStream::WriteString(s); }); }
			unsigned int WriteString(const std::string& s) override { return text(1, [&] { return MemoryStream::WriteString(s); }); }
			unsigned int WriteString(const std::wstring& s) override { return text(1, [&] { return MemoryStream::WriteString(s); }); }
			unsigned int WriteString(int n, std::string v[]) override { return text(n, [&] { return MemoryStream::WriteString(n, v); }); }
			unsigned int WriteString(int n, std::wstring v[]) override { return text(n, [&] { return MemoryStream::WriteString(n, v); }); }
		
		private:
			bool m_string = false;
		};

		template <class T>
		Tape taped(T& thing)
		{
			Tape t;
			thing.write(&t);
			return t;
		}

		// Its first writes only: a whole map or player is much more than a view needs of them.
		template <class T>
		Tape begun(T& thing, size_t writes)
		{
			Tape t;
			t.most = writes;
			try
			{
				thing.write(&t);
			}
			catch (const Tape::Enough&)
			{
			}
			return t;
		}

		// Made up by hand, so read back: a fault here would only show at the player's, as a game that cannot be read.
		template <class T>
		Bytes checked(Bytes made, const char* what)
		{
			T again;
			MemoryStream in(made);
			again.read(&in);
			if (in.overrun() || in.GetSizeLeft() != 0)
				throw std::runtime_error(std::format("player view: a {} of {} bytes reads {}", what, made.size(), in.overrun() ? "past its end" : std::format("with {} left", in.GetSizeLeft())));
			return made;
		}

		void put(Bytes& out, int v)
		{
			const auto* p = reinterpret_cast<const std::byte*>(&v);
			out.insert(out.end(), p, p + 4);
		}
		void putChar(Bytes& out, char v) { out.push_back(std::byte(v)); }
		void add(Bytes& out, const Bytes& more) { out.insert(out.end(), more.begin(), more.end()); }

		constexpr size_t kMostUnpacked = size_t(256) << 20; // (a state: a huge game's is 20 MB)

#ifdef OC4_REFEREE
		CvPlayerAI& player(int p) { return CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(p)); }
		CvTeamAI& team(int t) { return CvTeamAI::getTeamNonInl(static_cast<TeamTypes>(t)); }

		// A list of the game core's with these things in it (FFreeListTrashArray), each in the place its number says.
		using Listed = std::vector<std::pair<int, Bytes>>;
		Bytes listOf(Listed things)
		{
			std::ranges::sort(things, {}, [](const auto& t) { return t.first & FLTA_INDEX_MASK; });
			const int last = things.empty() ? -1 : things.back().first & FLTA_INDEX_MASK;
			const int slots = things.empty() ? 0 : int(std::bit_ceil(unsigned(std::max(last + 1, 8))));
			int id = FLTA_MAX_BUCKETS;
			std::vector<int> next(size_t(slots), FFreeList::INVALID_INDEX);
			std::vector<bool> taken(size_t(slots), false);
			for (const auto& t : things)
			{
				taken[size_t(t.first & FLTA_INDEX_MASK)] = true;
				id = std::max(id, (t.first & FLTA_ID_MASK) + FLTA_MAX_BUCKETS);
			}
			int head = FFreeList::INVALID_INDEX, free = 0;
			for (int i = last; i >= 0; --i)
				if (!taken[size_t(i)])
					next[size_t(i)] = std::exchange(head, i), ++free;
			Bytes out;
			for (const int v : { slots, last, head, free, id })
				put(out, v);
			for (const int v : next)
				put(out, v);
			put(out, int(things.size()));
			for (const auto& t : things)
				add(out, t.second);
			return out;
		}

		// A unit that hides whose it is (a privateer) is shown to others as the barbarians', as CvUnit::getVisualOwner has it, and so it
		// has a number of its own among theirs: always the same one, as long as it does not meet one of theirs with that place.
		struct Veiled
		{
			std::map<std::pair<int, int>, int> units, groups; // (its true owner and number: its number there)
			int made = 0;

			template <class List>
			int numberOf(std::map<std::pair<int, int>, int>& all, int owner, int id, const List& taken)
			{
				const auto it = all.find({ owner, id });
				if (it != all.end() && !taken(it->second & FLTA_INDEX_MASK))
					return it->second;
				std::set<int> used;
				for (const auto& [key, number] : all)
					used.insert(number & FLTA_INDEX_MASK);
				int place = 32;
				while (used.contains(place) || taken(place))
					++place;
				if (place >= FLTA_MAX_BUCKETS)
					throw std::runtime_error("player view: too many units");
				return all[{ owner, id }] = FLTA_MAX_BUCKETS * (100000 + ++made) + place;
			}
		};
		Veiled g_veiled;

		bool veiled(const CvUnit& u, TeamTypes from) { return u.plot() && u.getVisualOwner(from) != u.getOwner(); }

		std::pair<int, int> veil(const CvUnit& u)
		{
			std::set<int> places;
			int at = 0;
			for (CvUnit* b = player(BARBARIAN_PLAYER).firstUnit(&at); b; b = player(BARBARIAN_PLAYER).nextUnit(&at))
				places.insert(b->getID() & FLTA_INDEX_MASK);
			return { int(BARBARIAN_PLAYER), g_veiled.numberOf(g_veiled.units, u.getOwner(), u.getID(), [&](int place) { return places.contains(place); }) };
		}

		int veiledGroup(const CvSelectionGroup& g)
		{
			std::set<int> places;
			int at = 0;
			for (CvSelectionGroup* b = player(BARBARIAN_PLAYER).firstSelectionGroup(&at); b; b = player(BARBARIAN_PLAYER).nextSelectionGroup(&at))
				places.insert(b->getID() & FLTA_INDEX_MASK);
			return g_veiled.numberOf(g_veiled.groups, g.getOwner(), g.getID(), [&](int place) { return places.contains(place); });
		}

		class View
		{
		public:
			View(const SaveFile& whole, int player) : m_whole(whole), me(seat(player)), mine(static_cast<TeamTypes>(oc4::host::player(player).getTeam())) {}

			SaveFile make()
			{
				lookAround();
				SaveFile out;
				out.modFolder = m_whole.modFolder;
				out.initCore = initCore();
				// (the map before the players: it finds what of theirs is seen)
				const Bytes map = this->map();
				out.gameData = game();
				note("map", out.gameData.size());
				for (const auto& [at, what] : m_plotsAt)
					note(what, out.gameData.size() + at);
				add(out.gameData, map);
				for (int t = 0; t < MAX_TEAMS; ++t)
					note("team " + std::to_string(t), out.gameData.size()), add(out.gameData, teamOf(t));
				for (int p = 0; p < MAX_PLAYERS; ++p)
					note("player " + std::to_string(p), out.gameData.size()), add(out.gameData, playerOf(p));
				note("statistics", out.gameData.size());
				add(out.gameData, statistics());
				if (static const char* where = std::getenv("OC4_SPIKE_PLACES"); where) // (which part begins where: tools/spike/places.py)
					if (FILE* f = std::fopen(where, "w"))
						std::fputs(m_places.c_str(), f), std::fclose(f);
				return out;
			}

		private:
			static int seat(int player)
			{
				if (player < 0 || player >= MAX_CIV_PLAYERS || !oc4::host::player(player).isEverAlive())
					throw std::runtime_error("player view: nobody plays there");
				return player;
			}

			const SaveFile& m_whole;
			const int me;
			const TeamTypes mine;
			std::set<int> m_met;   // (teams)
			std::set<int> m_known; // (players this one knows of)
			struct Network
			{
				int id;
				std::vector<int> plots;
			};
			std::map<int, std::map<int, Network>> m_networks; // (by player, then by the true number)
			std::string m_places;
			std::vector<std::pair<size_t, std::string>> m_plotsAt;
			void note(const std::string& what, size_t at) { m_places += std::to_string(at) + " " + what + "\n"; }

			static CvMap& theMap() { return GC.getMap(); }
			bool ours(int p) const { return p >= 0 && oc4::host::player(p).getTeam() == mine; }
			bool met(int p) const { return ours(p) || m_met.contains(int(oc4::host::player(p).getTeam())); }
			bool knownTeam(int t) const
			{
				return std::ranges::any_of(m_known, [&](int p) { return int(oc4::host::player(p).getTeam()) == t; });
			}
			bool sees(const CvUnit& u) const { return ours(u.getOwner()) || (u.plot() && u.plot()->isVisible(mine, false) && !u.isInvisible(mine, false)); }
			// (how a unit is called here: whose it is and its number)
			std::pair<int, int> called(const CvUnit& u) const { return veiled(u, mine) ? veil(u) : std::pair{ int(u.getOwner()), u.getID() }; }
			bool sees(const CvCity& c) const { return ours(c.getOwner()) || c.isRevealed(mine, false); }

			void lookAround()
			{
				const Tape own = taped(team(mine));
				for (int t = 0; t < MAX_TEAMS; ++t)
					if (own.get<bool>(37, size_t(t)))
						m_met.insert(t);
				for (int p = 0; p < MAX_PLAYERS; ++p)
				{
					CvPlayerAI& pl = oc4::host::player(p);
					if (!pl.isEverAlive())
						continue;
					bool known = ours(p) || pl.isBarbarian() || m_met.contains(int(pl.getTeam()));
					int it = 0;
					for (CvUnit* u = pl.firstUnit(&it); u && !known; u = pl.nextUnit(&it))
						known = sees(*u) && !veiled(*u, mine);
					for (CvCity* c = pl.firstCity(&it); c && !known; c = pl.nextCity(&it))
						known = sees(*c);
					if (known)
						m_known.insert(p);
				}
				for (int i = 0; i < theMap().numPlots(); ++i)
					if (const int o = ownerOf(*theMap().plotByIndex(i)); o >= 0)
						m_known.insert(o);
				// This side's trade networks, by the plots in sight only, and numbered by them
				// (their true plots, numbers and order tell of roads and coasts out of sight).
				for (int i = 0; i < theMap().numPlots(); ++i)
				{
					const CvPlot& plot = *theMap().plotByIndex(i);
					if (!plot.isRevealed(mine, false) || !plot.isVisible(mine, false))
						continue;
					for (int p = 0; p < MAX_PLAYERS; ++p)
						if (const CvPlotGroup* g = ours(p) ? plot.getPlotGroup(static_cast<PlayerTypes>(p)) : nullptr)
						{
							const int n = int(m_networks[p].size());
							Network& net = m_networks[p].try_emplace(g->getID(), Network{ FLTA_MAX_BUCKETS * (n + 1) + n, {} }).first->second;
							net.plots.push_back(i);
						}
				}
			}

			int ownerOf(const CvPlot& plot) const
			{
				return !plot.isRevealed(mine, false) ? -1 : plot.isVisible(mine, false) ? int(plot.getOwner()) : int(plot.getRevealedOwner(mine, false));
			}

			Bytes initCore()
			{
				CvInitCore ic;
				ic.init(NO_GAMEMODE);
				MemoryStream in(m_whole.initCore);
				ic.read(&in);
				// (with them and the map script anybody makes the same map)
				ic.setSyncRandSeed(0);
				ic.setMapRandSeed(0);
				ic.setGamePassword(CvWString());
				ic.setAdminPassword(CvWString(), false);
				for (int p = 0; p < MAX_CIV_PLAYERS; ++p)
				{
					const auto id = static_cast<PlayerTypes>(p);
					if (p != me) // (as every program of the game has them now)
						ic.setCivPassword(id, CvWString(), false), ic.setEmail(id, CvString()), ic.setSmtpHost(id, CvString());
					if (!m_known.contains(p))
					{
						ic.resetPlayer(id);                                              // (as a place no civilization has)
						ic.setLeaderName(id, CvWString(std::format(L"Player {}", p + 1))); // (asked for when a link breaks: their leader is a secret)
						// (scripts ask what a civilization is called without looking whether there is one: BUG at each load, of player 0)
						const CvWString unknown(L"TXT_KEY_UNKNOWN");
						ic.setCivDescription(id, unknown), ic.setCivShortDesc(id, unknown), ic.setCivAdjective(id, unknown);
					}
				}
				ic.setSlotStatus(static_cast<PlayerTypes>(me), SS_TAKEN);
				MemoryStream out;
				ic.write(&out);
				return out.data();
			}

			Bytes game()
			{
				CvGameAI& g = GC.getGame();
				Tape t = taped(g);
				constexpr size_t kEnd = 55; // (what comes after the religions' slots)
				if (t.get<int>(0) != 1 || t.get<int>(5) != g.getTurnSlice() || t.marks[35].count != MAX_PLAYERS || t.marks[40].count != MAX_TEAMS)
					throw std::runtime_error("player view: this game core writes the game otherwise");
				t.set<int>(8, 0);
				t.set<int>(5, 0), t.set<int>(6, 0); // (they go on with each frame, and only the host's count)
				t.set<int>(30, -1);
				ranks(t, 35, 36, 37, MAX_PLAYERS, [&](int p) { return met(p); });
				ranks(t, 38, 39, 40, MAX_TEAMS, [&](int id) { return id == int(mine) || m_met.contains(id); });
				t.clear(41);
				t.clear(42);
				for (int b = 0; b < GC.getNumBuildingClassInfos(); ++b) // (wonders are told to all, how many barracks there are is not)
					if (!isWorldWonderClass(static_cast<BuildingClassTypes>(b)))
						t.set<int>(43, 0, size_t(b));
				for (int project = 0; project < GC.getNumProjectInfos(); ++project) // (and so with projects)
					if (!isWorldProject(static_cast<ProjectTypes>(project)))
						t.set<int>(44, 0, size_t(project));
				Bytes out;
				t.append(out, 0, 34);
				put(out, 0); // (the scripts' text)
				t.append(out, 35, kEnd);
				size_t m = kEnd;
				const auto cities = [&](int count) { // (holy cities, headquarters)
					for (int i = 0; i < count; ++i, m += 2)
					{
						const CvCity* c = getCity(IDInfo(static_cast<PlayerTypes>(t.get<int>(m)), t.get<int>(m + 1)));
						put(out, c && sees(*c) ? t.get<int>(m) : -1);
						put(out, c && sees(*c) ? t.get<int>(m + 1) : FFreeList::INVALID_INDEX);
					}
				};
				cities(GC.getNumReligionInfos());
				cities(GC.getNumCorporationInfos());
				for (const bool cities : { true, false }) // (great people born: told to all. Cities destroyed: their names, wherever they were)
				{
					const size_t from = m;
					m += 1 + size_t(t.get<int>(m));
					cities ? put(out, 0) : t.append(out, from, m);
				}
				// the deals this team has a part in
				Listed deals;
				int it = 0;
				for (CvDeal* d = g.firstDeal(&it); d; d = g.nextDeal(&it))
					if (ours(d->getFirstPlayer()) || ours(d->getSecondPlayer()))
						deals.push_back({ d->getID(), taped(*d).data() });
				add(out, listOf(std::move(deals)));
				// Three lists in a row; the first is passed over, of the others only what this team has a vote in.
				skipDeals(t, m, g.getNumDeals());
				add(out, votes(t, m, true));
				add(out, votes(t, m, false));
				put(out, 0), put(out, 0); // (the random numbers: the map's, the game's)
				m += 2;
				const int messages = t.get<int>(m++);
				if (messages < 0 || size_t(messages) != g.getNumReplayMessages())
					throw std::runtime_error("player view: the replay is not where it was looked for");
				Bytes told;
				int count = 0;
				for (int i = 0; i < messages; ++i, m += 7)
					if (ours(t.get<int>(m + 4)))
						t.append(told, m, m + 7), ++count;
				put(out, count);
				add(out, told);
				t.append(out, m, m + 1);
				++m;
				for (const size_t size : { size_t(2 + NUM_YIELD_TYPES), size_t(3) }) // (yields and costs of single plots)
				{
					const int all = t.get<int>(m++);
					Bytes known;
					int n = 0;
					for (int i = 0; i < all; ++i, m += size)
						if (const CvPlot* p = theMap().plot(t.get<int>(m), t.get<int>(m + 1)); p && p->isRevealed(mine, false))
							t.append(known, m, m + size), ++n;
					put(out, n);
					add(out, known);
				}
				t.append(out, m, t.marks.size());
				return out;
			}

			static void skipDeals(const Tape& t, size_t& m, int expected)
			{
				const int slots = t.get<int>(m);
				m += 5 + size_t(slots);
				const int count = t.get<int>(m++);
				if (count != expected)
					throw std::runtime_error("player view: the deals are not where they were looked for");
				for (int i = 0; i < count; ++i)
				{
					m += 5;
					for (int side = 0; side < 2; ++side)
						m += 1 + size_t(t.get<int>(m));
				}
			}
			Bytes votes(const Tape& t, size_t& m, bool selections) const
			{
				m += 5 + size_t(t.get<int>(m));
				const int count = t.get<int>(m++);
				Listed some;
				for (int i = 0; i < count; ++i)
				{
					const size_t from = m;
					m += selections ? 3 + 5 * size_t(t.get<int>(m + 2)) : 7;
					const int source = t.get<int>(from + 1);
					if (source < 0 || source >= GC.getNumVoteSourceInfos())
						throw std::runtime_error("player view: the votes are not where they were looked for");
					Bytes one;
					t.append(one, from, m);
					if (team(mine).isVotingMember(static_cast<VoteSourceTypes>(source)))
						some.push_back({ t.get<int>(from), std::move(one) });
				}
				return listOf(std::move(some));
			}

			// Those not known: no score, and behind all others.
			template <class Known>
			static void ranks(Tape& t, size_t order, size_t rank, size_t score, int count, const Known& known)
			{
				std::vector<int> all, now; // (each once: before the first turn's scores the table has player 0 in every place)
				for (int i = 0; i < 2 * count; ++i)
					if (const int who = i < count ? t.get<int>(order, size_t(i)) : i - count; who >= 0 && who < count && !std::ranges::count(all, who))
						all.push_back(who);
				for (const bool first : { true, false })
					for (const int who : all)
						if (known(who) == first)
							now.push_back(who);
				std::stable_sort(std::ranges::find_if_not(now, known), now.end());
				for (int i = 0; i < count; ++i)
				{
					t.set<int>(order, now[size_t(i)], size_t(i));
					t.set<int>(rank, i, size_t(now[size_t(i)]));
					if (!known(i))
						t.set<int>(score, 0, size_t(i));
				}
			}

			Bytes map()
			{
				CvMap& map = theMap();
				const int plots = map.numPlots(), w = map.getGridWidth(), h = map.getGridHeight();
				// What lies on a plot never seen: made up from the nearest one seen, so that nothing shows where the known land ends.
				std::vector<int> like(size_t(plots), -1);
				std::deque<int> todo;
				for (int i = 0; i < plots; ++i)
					if (map.plotByIndex(i)->isRevealed(mine, false))
						like[size_t(i)] = i, todo.push_back(i);
				const auto around = [&](int i, const auto& f) {
					for (int d = 0; d < 8; ++d)
						if (const CvPlot* n = plotDirection(i % w, i / w, static_cast<DirectionTypes>(d)))
							f(map.plotNum(n->getX(), n->getY()));
				};
				while (!todo.empty())
				{
					const int i = todo.front();
					todo.pop_front();
					around(i, [&](int n) {
						if (like[size_t(n)] < 0)
							like[size_t(n)] = like[size_t(i)], todo.push_back(n);
					});
				}
				// The areas of that map (the true ones would tell which coasts belong together, and how large the land is).
				std::vector<int> area(size_t(plots), -1);
				struct Area
				{
					bool water;
					int tiles = 0, seen = 0, units = 0, cities = 0;
					int own = -1; // (a plot of this player's in it)
				};
				std::vector<Area> areas;
				const auto water = [&](int i) { return map.plotByIndex(like[size_t(i)])->isWater(); };
				for (int i = 0; i < plots; ++i)
				{
					if (area[size_t(i)] >= 0)
						continue;
					const int id = int(areas.size());
					areas.push_back({ water(i) });
					area[size_t(i)] = id;
					todo.push_back(i);
					while (!todo.empty())
					{
						const int k = todo.front();
						todo.pop_front();
						++areas.back().tiles;
						const CvPlot& plot = *map.plotByIndex(k);
						if (plot.isRevealed(mine, false))
							++areas.back().seen;
						if (plot.getPlotCity() && plot.getPlotCity()->getOwner() == me)
							++areas.back().cities, areas.back().own = k;
						for (int u = 0; u < plot.getNumUnits(); ++u)
							areas.back().units += plot.getUnitByIndex(u)->getOwner() == me;
						around(k, [&](int n) {
							if (area[size_t(n)] < 0 && water(n) == areas.back().water)
								area[size_t(n)] = id, todo.push_back(n);
						});
					}
				}
				Tape head;
				{
					Tape t = begun(map, 12);
					t.set<int>(4, 0); // (plots owned)
					t.set<int>(7, 0); // (rivers)
					t.clear(10);
					t.clear(11);
					head = std::move(t);
				}
				if (head.get<int>(1) != w || head.get<int>(2) != h)
					throw std::runtime_error("player view: this game core writes the map otherwise");
				Bytes out;
				head.append(out, 0, 12);
				const auto id = [](int a) { return FLTA_MAX_BUCKETS * (a + 1) + a; };
				for (int i = 0; i < plots; ++i)
				{
					m_plotsAt.push_back({ out.size(), "plot " + std::to_string(i % w) + "," + std::to_string(i / w) + (map.plotByIndex(i)->isRevealed(mine, false) ? map.plotByIndex(i)->isVisible(mine, false) ? " seen" : " fog" : " dark") });
					add(out, plotOf(i, *map.plotByIndex(like[size_t(i)]), id(area[size_t(i)])));
				}
				m_plotsAt.push_back({ out.size(), "areas" });
				Listed listed;
				for (int a = 0; a < int(areas.size()); ++a)
				{
					CvArea made;
					made.init(id(a), areas[size_t(a)].water);
					Tape t = taped(made);
					t.set<int>(2, areas[size_t(a)].tiles);
					t.set<int>(20, areas[size_t(a)].seen, size_t(mine));
					t.set<int>(10, areas[size_t(a)].units, size_t(me));
					t.set<int>(12, areas[size_t(a)].cities, size_t(me));
					if (areas[size_t(a)].own >= 0)
					{
						const Tape real = taped(*map.plotByIndex(areas[size_t(a)].own)->area());
						for (const size_t m : { 13, 14, 15, 16, 17 }) // (what this player's buildings do for the area)
							t.set<int>(m, real.get<int>(m, size_t(me)), size_t(me));
					}
					listed.push_back({ id(a), t.data() });
				}
				add(out, listOf(std::move(listed)));
				return out;
			}

			// An array only some players or teams of which count: the others' as if there were nothing.
			template <class T, class Mine>
			static void only(Bytes& out, const Tape& t, size_t& m, T none, const Mine& isMine, bool keep = true)
			{
				const int count = t.get<char>(m);
				bool any = false;
				Bytes values(size_t(count) * sizeof(T));
				for (int i = 0; i < count; ++i)
				{
					const T v = keep && isMine(i) ? t.get<T>(m + 1, size_t(i)) : none;
					any = any || v != none;
					std::memcpy(values.data() + size_t(i) * sizeof(T), &v, sizeof(T));
				}
				putChar(out, any ? char(count) : char(0));
				if (any)
					add(out, values);
				m += count ? 2 : 1;
			}

			Bytes plotOf(int index, const CvPlot& like, int area)
			{
				CvPlot& plot = *theMap().plotByIndex(index);
				const bool known = plot.isRevealed(mine, false), seen = known && plot.isVisible(mine, false);
				static Tape t; // (used again and again: a large map has ten thousand plots, and nearly all the time went into room for them)
				t.again();
				plot.write(&t);
				const int owner = ownerOf(plot);
				const bool own = seen && ours(owner);
				t.set<int>(3, area);
				for (const size_t m : { 8, 9, 10, 11, 12 })
					t.clear(m);
				t.clear(14);
				if (!own)
					for (const size_t m : { 5, 6, 7, 35 })
						t.clear(m);
				const CvCity* city = plot.getPlotCity();
				if (!known)
				{
					// (a river at its south or east side is at the side of a plot that may be known)
					const auto riverOf = [&](int dx, int dy) {
						const CvPlot* n = plotXY(plot.getX(), plot.getY(), dx, dy);
						return n && n->isRevealed(mine, false);
					};
					if (!riverOf(0, -1))
						t.clear(16), t.set<int>(28, -1);
					if (!riverOf(1, 0))
						t.clear(17), t.set<int>(27, -1);
					t.clear(4);
					t.clear(13);
					t.clear(15);
					t.clear(18);
					t.clear(19);
					t.set<int>(20, -1);
					t.set<int>(21, like.isWater() ? int(PLOT_OCEAN) : int(PLOT_LAND));
					t.set<int>(22, int(like.getTerrainType()));
					for (const size_t m : { 23, 24, 25, 26 })
						t.set<int>(m, -1);
				}
				else
				{
					t.set<int>(20, owner);
					t.set<int>(24, int(plot.getBonusType(mine)));
					if (!seen)
					{
						t.set<int>(25, int(plot.getRevealedImprovementType(mine, false)));
						t.set<int>(26, int(plot.getRevealedRouteType(mine, false)));
					}
				}
				const auto nobody = [&](size_t m) { t.set<int>(m, -1), t.set<int>(m + 1, FFreeList::INVALID_INDEX); };
				if (!known || !city || !sees(*city))
					nobody(29);
				for (const size_t m : { 31, 33 })
					if (!own || !ours(t.get<int>(m)))
						nobody(m);
				Bytes out;
				t.append(out, 0, 36);
				const auto isTeam = [&](int i) { return i == int(mine); };
				const auto isOurs = [&](int i) { return ours(i); };
				size_t m = 36;
				only<int>(out, t, m, 0, [](int) { return true; }, seen); // (culture)
				only<short>(out, t, m, 0, isOurs, false);                // (what a city here is worth to each)
				only<char>(out, t, m, 0, isOurs);
				if (t.get<char>(m))
					for (int p = 0; p < MAX_PLAYERS; ++p)
					{
						const auto of = m_networks.find(p);
						const int was = t.get<int>(m + 1, size_t(p));
						t.set<int>(m + 1, seen && of != m_networks.end() && of->second.contains(was) ? of->second.at(was).id : -1, size_t(p));
					}
				only<int>(out, t, m, -1, isOurs, seen);
				only<short>(out, t, m, 0, isTeam);
				only<short>(out, t, m, 0, isTeam);
				only<short>(out, t, m, 0, isTeam);
				only<char>(out, t, m, -1, isTeam);
				only<bool>(out, t, m, false, [](int) { return true; }, known);
				only<bool>(out, t, m, false, isTeam);
				only<short>(out, t, m, -1, isTeam);
				only<short>(out, t, m, -1, isTeam);
				put(out, 0); // (the scripts' text)
				++m;
				const int builds = t.get<int>(m);
				if (seen)
					t.append(out, m, m + (builds ? 2 : 1));
				else
					put(out, 0);
				m += builds ? 2 : 1;
				for (const bool culture : { true, false }) // (which cities' culture reaches here, by player; who sees what is hidden, by team)
				{
					const int count = t.get<char>(m++);
					Bytes some;
					bool any = false;
					for (int i = 0; i < count; ++i)
					{
						const size_t from = m;
						m += t.get<int>(m) ? 2 : 1;
						if (culture ? ours(i) : isTeam(i))
							t.append(some, from, m), any = any || m - from > 1;
						else
							put(some, 0);
					}
					putChar(out, any ? char(count) : char(0));
					if (any)
						add(out, some);
				}
				const int units = t.get<int>(m++);
				if (units != plot.getNumUnits() || m + size_t(units) != t.marks.size())
					throw std::runtime_error("player view: this game core writes a plot otherwise: " + std::to_string(index) + " units " + std::to_string(units) + "/" + std::to_string(plot.getNumUnits()) + " at " + std::to_string(m) + " of " + std::to_string(t.marks.size()));
				Bytes there;
				int count = 0;
				for (int i = 0; i < units; ++i, ++m)
					if (const CvUnit& u = *plot.getUnitByIndex(i); sees(u))
					{
						const auto [owner, id] = called(u);
						if (t.at(m + 1) - t.at(m) != 8)
							throw std::runtime_error("player view: this game core writes a plot's units otherwise");
						put(there, owner), put(there, id), ++count;
					}
				put(out, count);
				add(out, there);
				return out;
			}

			// What of one thing's fixed part is real, the rest from an empty one.
			static void take(Tape& empty, const Tape& real, std::initializer_list<size_t> which)
			{
				for (const size_t m : which)
				{
					const size_t size = real.at(m + 1) - real.at(m);
					if (size != empty.at(m + 1) - empty.at(m))
						throw std::runtime_error("player view: the two are not laid out alike");
					std::memcpy(empty.data().data() + empty.at(m), real.data().data() + real.at(m), size);
				}
			}

			Bytes teamOf(int id)
			{
				CvTeamAI& real = team(id);
				if (id == int(mine))
					return taped(real).data();
				static const Tape nobody = [] {
				CvTeamAI empty;
				// (as no team: a team that is reset is wiped out of every other's memory, the game's own teams')
				empty.reset(NO_TEAM);
					return taped(empty);
				}();
				Tape t = nobody;
				t.set<int>(27, id);
				if (!knownTeam(id))
					return t.data();
				const Tape r = taped(real);
				if (r.get<int>(27) != id)
					throw std::runtime_error("player view: this game core writes a team otherwise");
				take(t, r, { 1, 2, 3, 26, 36 });
				for (int other = 0; other < MAX_TEAMS; ++other)
					if (knownTeam(other))
						for (const size_t m : { 37, 38, 39, 40, 41, 42, 43 })
							t.set<bool>(m, r.get<bool>(m, size_t(other)), size_t(other));
				if (!m_met.contains(id))
					return t.data();
				// The Foreign Advisor shows whether they trade techs and gold, and which techs they have that this player could
				// research: this much is no secret (CvForeignAdvisor.py, drawRelations' pages of techs and bonuses).
				if (!real.isBarbarian())
					take(t, r, { 5, 6 }); // (their people and land: the Victory screen has the largest rival's, CvVictoryScreen.py)
				for (const size_t m : { 10, 11 })
					t.set<int>(m, std::min(r.get<int>(m), 1));
				constexpr size_t kTechs = 56; // (in a team with no projects, as `t`: each has marks of its own in `r`)
				size_t techs = kTechs;
				for (int p = 0; p < GC.getNumProjectInfos(); ++p)
					techs += size_t(r.get<int>(46, size_t(p)));
				if (t.marks[kTechs].count != uint32_t(GC.getNumTechInfos()) || r.marks[techs].count != uint32_t(GC.getNumTechInfos()))
					throw std::runtime_error("player view: a team's techs are not where they were looked for");
				for (int tech = 0; tech < GC.getNumTechInfos(); ++tech)
					if (r.get<bool>(techs, size_t(tech)) && oc4::host::player(me).canResearch(static_cast<TechTypes>(tech)))
						t.set<bool>(kTechs, true, size_t(tech));
				return t.data();
			}

			Bytes cityOf(CvCity& real)
			{
				CvCityAI empty;
				empty.reset(real.getID(), real.getOwner(), real.getX(), real.getY());
				empty.AI_reset();
				Tape t = taped(empty);
				const Tape r = taped(real);
				if (r.get<int>(1) != real.getID() || r.get<int>(97) != int(real.getOwner()) || r.marks[150].count != uint32_t(GC.getNumBuildingInfos()))
					throw std::runtime_error("player view: this game core writes a city otherwise");
				if (real.getEspionageVisibility(mine)) // (spied out: this player may open it as their own; not what its AI is about to do)
				{
					Tape all, plain;
					real.CvCity::write(&all);
					empty.CvCity::write(&plain);
					const size_t end = all.marks.size();
					if (!std::equal(all.data().begin(), all.data().end(), r.data().begin()) || !std::equal(plain.data().begin(), plain.data().end(), t.data().begin()))
						throw std::runtime_error("player view: this game core writes a city otherwise");
					Tape open = r;
					for (const size_t m : { 124, 125 }) // (who else knows of it)
						for (int id = 0; id < MAX_TEAMS; ++id)
							open.set<bool>(m, id == int(mine), size_t(id));
					Bytes out;
					open.append(out, 0, 127);
					put(out, 0); // (the scripts' text)
					open.append(out, 128, end);
					t.append(out, plain.marks.size(), t.marks.size());
					return out;
				}
				take(t, r, { 0, 1, 2, 3, 6, 7, 8, 20, 70, 81, 83, 97, 98, 99, 100, 153, 154 });
				t.set<bool>(124, true, size_t(mine));
				if (real.plot()->isVisible(mine, false))
					take(t, r, { 89, 120 });
				for (int b = 0; b < GC.getNumBuildingInfos(); ++b) // (wonders are seen from outside, and their making is told to all)
					if (isWorldWonderClass(static_cast<BuildingClassTypes>(GC.getBuildingInfo(static_cast<BuildingTypes>(b)).getBuildingClassType())))
						t.set<int>(150, r.get<int>(150, size_t(b)), size_t(b));
				Bytes out;
				t.append(out, 0, 126);
				r.append(out, 126, 127); // (its name)
				t.append(out, 127, t.marks.size());
				return out;
			}

			Bytes unitOf(CvUnit& real)
			{
				Tape t = taped(static_cast<CvUnitAI&>(real)); // (write() is not virtual)
				if (t.get<int>(1) != real.getID() || t.get<int>(65) != int(real.getOwner()))
					throw std::runtime_error("player view: this game core writes a unit otherwise");
				for (const size_t m : { 6, 9, 11, 12, 14, 21, 49 })
					t.clear(m);
				t.set<int>(3, -1);
				for (const size_t m : { 7, 8, 16, 17 })
					t.set<int>(m, INVALID_PLOT_COORD);
				t.clear(60);
				if (const CvUnit* against = real.getCombatUnit(); against && veiled(*against, mine))
				{
					const auto [owner, id] = called(*against);
					t.set<int>(69, owner), t.set<int>(70, id);
				}
				if (veiled(real, mine))
				{
					const auto [owner, id] = called(real);
					t.set<int>(1, id), t.set<int>(2, veiledGroup(*real.getGroup())), t.set<int>(65, owner), t.set<int>(66, -1);
					t.set<int>(71, -1), t.set<int>(72, FFreeList::INVALID_INDEX);
				}
				else if (const CvUnit* on = real.getTransportUnit(); on && (!sees(*on) || veiled(*on, mine)))
					t.set<int>(71, -1), t.set<int>(72, FFreeList::INVALID_INDEX);
				Bytes out;
				t.append(out, 0, 75);
				put(out, 0);
				t.append(out, 76, t.marks.size() - 4);
				put(out, 0), put(out, 0), put(out, int(NO_UNITAI)), put(out, -1); // (CvUnitAI's)
				return out;
			}

			// A group of units with only those seen in it, and without what it is about to do.
			Bytes groupOf(CvSelectionGroup& real, bool hidden) // (of one with both, those who hide whose they are, or the others)
			{
				CvSelectionGroupAI empty;
				empty.reset(hidden ? veiledGroup(real) : real.getID(), hidden ? BARBARIAN_PLAYER : real.getOwner());
				empty.AI_reset();
				const Tape t = taped(empty);
				Bytes out, units;
				int count = 0;
				for (CLLNode<IDInfo>* n = real.headUnitNode(); n; n = real.nextUnitNode(n))
					if (const CvUnit* u = getUnit(n->m_data); u && sees(*u) && veiled(*u, mine) == hidden)
					{
						const auto [owner, id] = called(*u);
						put(units, owner), put(units, id);
						++count;
					}
				t.append(out, 0, 7);
				put(out, count);
				add(out, units);
				t.append(out, 8, t.marks.size());
				return out;
			}

			// This player (or one of its team): all of it, but for the trade networks.
			Bytes own(int p, CvPlayerAI& real)
			{
				const Tape t = taped(real);
				size_t m = 146 + size_t(GC.getNumCivicOptionInfos() + GC.getNumSpecialistInfos() + GC.getNumImprovementInfos());
				for (int list = 0; list < 3; ++list) // (units' cycle, research, names of cities)
					m += 1 + size_t(t.get<int>(m));
				const size_t from = m;
				m += 5 + size_t(t.get<int>(m));
				const int count = t.get<int>(m++);
				if (count != real.getNumPlotGroups())
					throw std::runtime_error("player view: the trade networks are not where they were looked for");
				Listed nets;
				for (int i = 0; i < count; ++i)
				{
					const size_t at = m;
					m += 5 + size_t(t.get<int>(m + 4));
					const auto net = m_networks[p].find(t.get<int>(at + 1));
					if (net == m_networks[p].end())
						continue;
					Bytes one;
					t.append(one, at, at + 1);
					put(one, net->second.id);
					t.append(one, at + 2, at + 4);
					put(one, int(net->second.plots.size()));
					for (const int plot : net->second.plots)
						put(one, theMap().plotByIndex(plot)->getX()), put(one, theMap().plotByIndex(plot)->getY());
					nets.push_back({ net->second.id, std::move(one) });
				}
				Bytes out;
				t.append(out, 0, from);
				add(out, listOf(std::move(nets)));
				// The cities, without who else has found them, looks into them or lives close by; and in the units no name of a
				// unit that hides whose it is.
				const auto header = [&](int things) {
					const size_t head = m;
					m += 5 + size_t(t.get<int>(m));
					if (t.get<int>(m++) != things)
						throw std::runtime_error("player view: the cities or units are not where they were looked for");
					t.append(out, head, m);
				};
				header(real.getNumCities());
				static Tape city;
				int it = 0;
				for (CvCity* c = real.firstCity(&it); c; c = real.nextCity(&it))
				{
					city.again();
					c->CvCity::write(&city);
					const size_t ai = city.marks.size();
					city.again();
					static_cast<CvCityAI*>(c)->write(&city); // (not virtual)
					const size_t size = city.data().size();
					if (city.marks[ai + 16].count != MAX_PLAYERS || city.marks[124].count != MAX_TEAMS || city.marks[125].count != MAX_TEAMS ||
						t.at(m) + size > t.data().size() || std::memcmp(t.data().data() + t.at(m), city.data().data(), size) != 0)
						throw std::runtime_error("player view: this game core writes a city otherwise");
					for (const size_t who : { size_t(124), size_t(125) })
						for (int id = 0; id < MAX_TEAMS; ++id)
							if (id != int(mine))
								city.set<bool>(who, false, size_t(id));
					city.clear(ai + 16);
					add(out, city.data());
					m += city.marks.size();
				}
				header(real.getNumUnits());
				for (CvUnit* u = real.firstUnit(&it); u; u = real.nextUnit(&it))
					if (const CvUnit* against = u->getCombatUnit(); against && veiled(*against, mine))
					{
						Tape unit = taped(static_cast<CvUnitAI&>(*u));
						const auto [owner, id] = called(*against);
						unit.set<int>(69, owner), unit.set<int>(70, id);
						add(out, unit.data());
						m += unit.marks.size();
					}
					else
					{
						static const size_t each = taped(static_cast<CvUnitAI&>(*u)).marks.size(); // (all of them have the same parts)
						if (t.get<int>(m + 1) != u->getID())
							throw std::runtime_error("player view: this game core writes a unit otherwise");
						t.append(out, m, m + each);
						m += each;
					}
				t.append(out, m, t.marks.size());
				return out;
			}

			Bytes playerOf(int p)
			{
				CvPlayerAI& real = oc4::host::player(p);
				if (ours(p))
					return own(p, real);
				static const Tape nobody = [] {
					CvPlayerAI empty;
					empty.reset(NO_PLAYER); // (as teamOf's)
					return taped(empty);
				}();
				Tape t = nobody;
				t.set<int>(102, p);
				if (!m_known.contains(p))
					return t.data();
				t.set<int>(103, int(real.getLeaderType())); // (the leader there is: one who has another's mind, with Random Personalities, is no news to them)
				const Tape r = begun(real, 146 + size_t(GC.getNumCivicOptionInfos()));
				if (r.get<int>(102) != p || r.get<int>(6) != real.getGold() || r.marks[121].count != MAX_TEAMS)
					throw std::runtime_error("player view: this game core writes a player otherwise");
				take(t, r, { 0, 9, 12, 76, 93, 94, 95, 97, 99, 100, 102, 104, 105, 106, 123 });
				if (const CvCity* capital = real.getCapitalCity(); capital && sees(*capital))
					take(t, r, { 83 });
				// (each civic, then the yields by specialist and improvement; two queues and the cities' names, empty; and then the lists)
				size_t m = 146;
				for (int c = 0; c < GC.getNumCivicOptionInfos(); ++c, ++m)
					if (met(p))
						take(t, r, { m });
				m += size_t(GC.getNumSpecialistInfos() + GC.getNumImprovementInfos()) + 3;
				constexpr size_t kEmptyList = 6;
				for (size_t i = 0; i < 5 * kEmptyList; ++i)
					if (const int v = t.get<int>(m + i); t.marks[m + i].count != 1 || (i % kEmptyList == 0 || i % kEmptyList == 5) && v != 0)
						throw std::runtime_error("player view: a player's lists are not where they were looked for");
				Listed cities, units, groups;
				int it = 0;
				for (CvCity* c = real.firstCity(&it); c; c = real.nextCity(&it))
					if (sees(*c))
						cities.push_back({ c->getID(), checked<CvCityAI>(cityOf(*c), "city") });
				for (int from = 0; from < MAX_PLAYERS; ++from)
				{
					// (the barbarians have besides their own those that hide whose they are)
					if (from != p && (p != BARBARIAN_PLAYER || ours(from)))
						continue;
					std::set<int> together;
					CvPlayerAI& owner = oc4::host::player(from);
					for (CvUnit* u = owner.firstUnit(&it); u; u = owner.nextUnit(&it))
						if (const bool hidden = veiled(*u, mine); hidden == (from != p) && sees(*u))
						{
							units.push_back({ called(*u).second, checked<CvUnitAI>(unitOf(*u), "unit") });
							if (CvSelectionGroup* g = u->getGroup(); g && together.insert(g->getID()).second)
								groups.push_back({ hidden ? veiledGroup(*g) : g->getID(), checked<CvSelectionGroupAI>(groupOf(*g, hidden), "group") });
						}
				}
				Bytes out;
				t.append(out, 0, m + kEmptyList);
				add(out, listOf(std::move(cities)));
				add(out, listOf(std::move(units)));
				add(out, listOf(std::move(groups)));
				// (then the events, three queues, and the histories: the Info screen draws them of everybody met, CvInfoScreen.py)
				const size_t histories = m + 5 * kEmptyList + 3;
				t.append(out, m + 4 * kEmptyList, histories);
				if (!m_met.contains(int(real.getTeam())) || real.isBarbarian() || !graphs(p))
					t.append(out, histories, t.marks.size());
				else
				{
					int (CvPlayer::*const of[])(int) const = { &CvPlayer::getScoreHistory, &CvPlayer::getEconomyHistory, &CvPlayer::getIndustryHistory, &CvPlayer::getAgricultureHistory,
						&CvPlayer::getPowerHistory, &CvPlayer::getCultureHistory };
					for (const auto history : of)
					{
						Bytes turns;
						int count = 0;
						for (int turn = GC.getGame().getStartTurn(); turn <= GC.getGame().getGameTurn(); ++turn)
							if (const int v = (real.*history)(turn))
								put(turns, turn), put(turns, v), ++count;
						put(out, count);
						add(out, turns);
					}
					t.append(out, histories + std::size(of), t.marks.size());
				}
				return out;
			}

			// Whether the Info screen shows this player that one's graphs (CvInfoScreen.py, showScreen).
			bool graphs(int p) const
			{
				const CvGame& g = GC.getGame();
				if (g.isOption(GAMEOPTION_NO_ESPIONAGE) || g.getGameState() == GAMESTATE_OVER || g.getGameState() == GAMESTATE_EXTENDED)
					return true;
				int mission = -1;
				for (int i = 0; i < GC.getNumEspionageMissionInfos(); ++i)
					if (GC.getEspionageMissionInfo(static_cast<EspionageMissionTypes>(i)).isSeeDemographics())
						mission = i;
				return mission < 0 || oc4::host::player(me).canDoEspionageMission(static_cast<EspionageMissionTypes>(mission), static_cast<PlayerTypes>(p), nullptr, -1, nullptr);
			}

			Bytes statistics()
			{
				Tape t = [] { Tape all; CvEventReporter::getInstance().writeStatistics(&all); return all; }();
				Bytes out;
				t.append(out, 0, 3);
				size_t m = 3;
				for (int p = 0; p < MAX_PLAYERS; ++p)
				{
					const bool has = oc4::host::player(p).isEverAlive();
					if (has && ours(p))
						t.append(out, m, m + 13);
					else if (has && m_known.contains(p))
					{
						for (size_t i = 2; i < 13; ++i)
							if (i != 4) // (the leader)
								t.clear(m + i);
						t.set<int>(m + 3, -1);
						t.append(out, m, m + 13);
					}
					m += has ? 13 : 0;
				}
				if (m != t.marks.size())
					throw std::runtime_error("player view: this game core writes the statistics otherwise");
				return out;
			}
		};
#endif
	}

#ifdef OC4_REFEREE
	bool canReferee() { return true; }

	SaveFile playerView(const SaveFile& whole, int player) { return View(whole, player).make(); }

	std::pair<int, int> unitFor(int seat, int owner, int id, bool hides)
	{
		const std::pair<int, int> nobody{ -1, -1 }, itself{ owner, id };
		if (owner < 0 || owner >= MAX_PLAYERS)
			return nobody;
		const TeamTypes from = player(seat).getTeam();
		if (const CvUnit* u = player(owner).getUnit(id))
			return veiled(*u, from) ? veil(*u) : itself;
		if (!hides || player(owner).getTeam() == from) // (dead already)
			return itself;
		const auto it = g_veiled.units.find({ owner, id });
		return it != g_veiled.units.end() ? std::pair{ int(BARBARIAN_PLAYER), it->second } : nobody;
	}

	bool connected(int a, int b) { return player(a).canTradeNetworkWith(static_cast<PlayerTypes>(b)); }

	void throwDice(unsigned a, unsigned b)
	{
		GC.getGame().getSorenRand().reseed(a);
		GC.getGame().getMapRand().reseed(b);
	}
#else
	bool canReferee() { return false; }
	SaveFile playerView(const SaveFile&, int) { throw std::runtime_error("a hidden game's referee cannot run on Windows yet"); }
	bool connected(int, int) { return false; }
	std::pair<int, int> unitFor(int, int, int, bool) { return { -1, -1 }; }
	void throwDice(unsigned, unsigned) {}
#endif

	std::vector<std::byte> flat(const SaveFile& view)
	{
		Bytes out;
		put(out, int(view.initCore.size()));
		add(out, view.initCore);
		add(out, view.gameData);
		return out;
	}

	SaveFile unflat(const std::vector<std::byte>& data, const std::string& modFolder)
	{
		int size = 0;
		if (data.size() >= 4)
			std::memcpy(&size, data.data(), 4);
		if (size <= 0 || size_t(size) + 4 > data.size())
			throw std::runtime_error("player view: not a state");
		SaveFile out;
		out.modFolder = modFolder;
		out.initCore.assign(data.begin() + 4, data.begin() + 4 + size);
		out.gameData.assign(data.begin() + 4 + size, data.end());
		return out;
	}

	std::vector<std::byte> stateDelta(const std::vector<std::byte>& before, const std::vector<std::byte>& now)
	{
		constexpr size_t kBlock = 32;
		const auto hashOf = [](const std::byte* p) {
			uint64_t h = 0;
			for (size_t i = 0; i < kBlock; i += 8)
			{
				uint64_t v;
				std::memcpy(&v, p + i, 8);
				h = (h ^ v) * 0x9E3779B97F4A7C15ull;
				h ^= h >> 32;
			}
			return h;
		};
		std::unordered_map<uint64_t, uint32_t> places;
		places.reserve(before.size() / kBlock * 2);
		for (size_t i = 0; i + kBlock <= before.size(); i += kBlock)
			places.try_emplace(hashOf(before.data() + i), uint32_t(i));
		Bytes out;
		put(out, int(now.size()));
		size_t at = 0, fresh = 0;
		ptrdiff_t shift = 0; // (where what comes next was before: most often right after what came last)
		const auto same = [&](size_t a, size_t b) {
			size_t n = 0;
			while (a + n < before.size() && b + n < now.size() && before[a + n] == now[b + n])
				++n;
			return n;
		};
		while (at < now.size())
		{
			size_t from = 0, length = 0;
			if (const ptrdiff_t guess = ptrdiff_t(at) + shift; guess >= 0 && size_t(guess) < before.size())
				from = size_t(guess), length = same(from, at);
			if (length < 12 && at + kBlock <= now.size())
				if (const auto it = places.find(hashOf(now.data() + at)); it != places.end())
					if (const size_t n = same(it->second, at); n >= kBlock)
						from = it->second, length = n;
			if (length < 12)
			{
				++at;
				continue;
			}
			put(out, int(at - fresh));
			out.insert(out.end(), now.begin() + ptrdiff_t(fresh), now.begin() + ptrdiff_t(at));
			put(out, int(from)), put(out, int(length));
			shift = ptrdiff_t(from) - ptrdiff_t(at);
			at += length;
			fresh = at;
		}
		put(out, int(at - fresh));
		out.insert(out.end(), now.begin() + ptrdiff_t(fresh), now.end());
		put(out, 0), put(out, 0);
		return out;
	}

	std::vector<std::byte> applyDelta(const std::vector<std::byte>& before, const std::vector<std::byte>& delta)
	{
		size_t at = 0;
		const auto number = [&] {
			uint32_t v = 0;
			if (at + 4 > delta.size())
				throw std::runtime_error("player view: a change cut short");
			std::memcpy(&v, delta.data() + at, 4);
			at += 4;
			return size_t(v);
		};
		const size_t size = number();
		if (size > kMostUnpacked)
			throw std::runtime_error("player view: a state too large");
		Bytes out;
		out.reserve(size);
		const auto room = [&](size_t more) {
			if (more > size - out.size())
				throw std::runtime_error("player view: a change of another state");
		};
		while (at < delta.size())
		{
			const size_t fresh = number();
			if (fresh > delta.size() - at)
				throw std::runtime_error("player view: a change cut short");
			room(fresh);
			out.insert(out.end(), delta.begin() + ptrdiff_t(at), delta.begin() + ptrdiff_t(at + fresh));
			at += fresh;
			const size_t from = number(), length = number();
			if (from > before.size() || length > before.size() - from)
				throw std::runtime_error("player view: a change of another state");
			room(length);
			out.insert(out.end(), before.begin() + ptrdiff_t(from), before.begin() + ptrdiff_t(from + length));
		}
		if (out.size() != size)
			throw std::runtime_error("player view: a change of another state");
		return out;
	}

	std::vector<std::byte> packed(const std::vector<std::byte>& data)
	{
		uLongf size = compressBound(uLong(data.size()));
		Bytes out(4 + size);
		const uint32_t whole = uint32_t(data.size());
		std::memcpy(out.data(), &whole, 4);
		if (compress2(reinterpret_cast<Bytef*>(out.data() + 4), &size, reinterpret_cast<const Bytef*>(data.data()), uLong(data.size()), 3) != Z_OK)
			throw std::runtime_error("player view: could not pack");
		out.resize(4 + size);
		return out;
	}

	std::vector<std::byte> unpacked(const std::vector<std::byte>& data)
	{
		uint32_t whole = 0;
		if (data.size() < 4)
			throw std::runtime_error("player view: nothing to unpack");
		std::memcpy(&whole, data.data(), 4);
		if (whole > kMostUnpacked)
			throw std::runtime_error("player view: too large");
		Bytes out(whole);
		uLongf size = whole;
		if (uncompress(reinterpret_cast<Bytef*>(out.data()), &size, reinterpret_cast<const Bytef*>(data.data() + 4), uLong(data.size() - 4)) != Z_OK || size != whole)
			throw std::runtime_error("player view: could not unpack");
		return out;
	}
}
