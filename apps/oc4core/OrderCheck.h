#pragma once

// Is an order from another player one this game may run? A player's program may be changed, or be
// another version: the game core uses an order's numbers as they come, as places in its lists
// ("GET_PLAYER(m_ePlayer)", "GC.getTechInfo(...)"), so a wrong one ends every player's game, and
// the player it names is taken on trust. Checked here, before the game core sees it: that it is
// the sender's own order, whole, and that its numbers are in the lists.
//
// The messages' layouts are the open game core's (CvMessageData.cpp, SetFromBuffer), what their
// numbers mean its CvCity::doTask, CvUnit::doCommand, CvSelectionGroup's missions and
// CvPlayer::handleDiploEvent. What a rule of the game forbids (a tech the player cannot research, a
// deal the other side would not take) is the game core's to say: this only keeps it from harm.

#include "CvEnums.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace oc4::host
{
	// An order's first byte.
	enum class Command : uint8_t
	{
		Message = 1,   // a game core message (CvMessageData)
		DiploEvent,    // a talk's event
		Deal,          // a deal the talk made
		KillDeal,      // a deal cancelled
		PlayerOption,  // one of the player's options
		MakeAI,        // a player who left: the AI plays on
		Heal,          // the host's alone: after this frame every game takes the host's state (GameSession::update)
	};

	// How many of each the game has (-1: not known, any number of 0 or more passes).
	struct OrderLimits
	{
		int players = -1, teams = -1, width = -1, height = -1;
		int techs = -1, units = -1, buildings = -1, projects = -1, processes = -1, religions = -1, corporations = -1, victories = -1;
		int events = -1, specialists = -1, hurries = -1, emphasizes = -1, promotions = -1, automates = -1, builds = -1;
		int espionageMissions = -1, civics = -1, civicOptions = -1, bonuses = -1, options = -1, improvements = -1, routes = -1;
		// (a mod's own game core may have laid its messages out otherwise, and numbers its trade items
		// and talk events otherwise: AND2 and CoM have four more trade items before
		// TRADE_TECHNOLOGIES. Then only the sender, the players named and the lengths are checked.)
		bool knownMessages = true;
	};

	class OrderCheck
	{
	public:
		// The most specialists one order may add to or take from a city.
		static constexpr int kMostCitizens = 1000, kMostTrades = 500;

		// Why the order may not run ("" it may). `seat`: the player it must be from.
		static std::string_view problem(std::span<const std::byte> order, int seat, const OrderLimits& limits)
		{
			OrderCheck c{ order, seat, limits };
			c.run();
			return c.m_why;
		}

		// The seat an order says it is from (-1: too short to say).
		static int seatOf(std::span<const std::byte> order)
		{
			OrderLimits none;
			OrderCheck c{ order, -1, none };
			c.m_at = 1;
			const int seat = c.i32();
			return c.m_why.empty() ? seat : -1;
		}

	private:
		OrderCheck(std::span<const std::byte> order, int seat, const OrderLimits& limits) : m_b(order), m_seat(seat), m_n(limits) {}

		void run()
		{
			if (m_b.empty())
				return fail("empty");
			m_at = 1;
			if (i32() != m_seat || m_seat < 0)
				return fail("from another player");
			if (!in(m_seat, m_n.players))
				return fail("no such player");
			switch (Command(uint8_t(m_b[0])))
			{
			case Command::Message:
			{
				const int type = i32();
				if (m_n.knownMessages)
					message(type);
				return;
			}
			case Command::DiploEvent:
			{
				need(i32(), m_n.players, "no such player");
				const int event = i32(), a = i32(), b = i32();
				(void)b;
				if (!m_n.knownMessages)
					return end();
				need(event, NUM_DIPLOEVENT_TYPES, "no such event");
				if (event == DIPLOEVENT_JOIN_WAR || event == DIPLOEVENT_STOP_TRADING)
					need(a, m_n.teams, "no such team");
				else if (event == DIPLOEVENT_RESEARCH_TECH)
					need(a, m_n.techs, "no such tech");
				else if (event == DIPLOEVENT_TARGET_CITY)
					need(a, m_n.players, "no such player");
				return end();
			}
			case Command::Deal:
				need(i32(), m_n.players, "no such player");
				trades();
				trades();
				return end();
			case Command::KillDeal:
				i32();
				return end();
			case Command::PlayerOption:
				need(i32(), m_n.options, "no such option");
				i32();
				return end();
			case Command::MakeAI: // (the host's alone to give: Net)
				return end();
			}
			fail("no such order");
		}

		void trades()
		{
			const int n = i32();
			if (n < 0 || m_at + size_t(n) * 16 > m_b.size())
				return fail("cut short");
			if (n > kMostTrades) // (every game asks the leader about each: no talk has near as many)
				return fail("more than a deal has");
			for (int i = 0; i < n && m_why.empty(); ++i)
			{
				const int item = i32(), data = i32();
				i32();
				i32();
				if (!m_n.knownMessages)
					continue;
				switch (item)
				{
				// (a sum below nothing would take from the one it is given to)
				case TRADE_GOLD: case TRADE_GOLD_PER_TURN: need(data, -1, "no such sum"); break;
				case TRADE_TECHNOLOGIES: need(data, m_n.techs, "no such tech"); break;
				case TRADE_RESOURCES: need(data, m_n.bonuses, "no such resource"); break;
				case TRADE_PEACE: case TRADE_WAR: case TRADE_EMBARGO: need(data, m_n.teams, "no such team"); break;
				case TRADE_CIVIC: need(data, m_n.civics, "no such civic"); break;
				case TRADE_RELIGION: need(data, m_n.religions, "no such religion"); break;
				default: need(item, NUM_TRADEABLE_HEADINGS, "no such trade");
				}
			}
		}

		void message(int type)
		{
			// (the two whose player is not first)
			if (type == GAMEMESSAGE_MOD_NET_MESSAGE)
			{
				for (int i = 0; i < 5; ++i)
					i32();
				return end();
			}
			const int action = type == GAMEMESSAGE_ADVANCED_START_ACTION ? i32() : 0;
			if (i32() != m_seat)
				return fail("for another player");
			switch (type)
			{
			case GAMEMESSAGE_EXTENDED_GAME: case GAMEMESSAGE_AUTO_MOVES: case GAMEMESSAGE_TURN_COMPLETE:
				break;
			case GAMEMESSAGE_PUSH_ORDER:
			{
				i32();
				const int order = i32(), what = i32();
				need(order, NUM_ORDER_TYPES, "no such order");
				need(what, order == ORDER_TRAIN ? m_n.units : order == ORDER_CONSTRUCT ? m_n.buildings : order == ORDER_CREATE ? m_n.projects : m_n.processes, "nothing such to make");
				flags(3);
				break;
			}
			case GAMEMESSAGE_POP_ORDER:
				i32();
				i32();
				break;
			case GAMEMESSAGE_DO_TASK:
			{
				i32();
				const int task = i32(), a = i32(), b = i32();
				need(task, NUM_TASK_TYPES, "no such task");
				switch (task)
				{
				case TASK_GIFT: need(a, m_n.players, "no such player"); break;
				case TASK_SET_EMPHASIZE: need(a, m_n.emphasizes, "no such emphasis"); break;
				case TASK_CHANGE_SPECIALIST:
					// (CvCity::alterSpecialistCount does one round of its loop for each: one order with
					// a huge count would stop every game. No city has kMostCitizens people.)
					need(a, m_n.specialists, "no such specialist");
					if (b < -kMostCitizens || b > kMostCitizens)
						fail("more specialists than a city has people");
					break;
				case TASK_CHANGE_WORKING_PLOT: case TASK_CLEAR_WORKING_OVERRIDE: need(a, NUM_CITY_PLOTS, "no such plot of the city"); break;
				case TASK_HURRY: need(a, m_n.hurries, "no such hurry"); break;
				case TASK_RALLY_PLOT: plot(a, b); break;
				default: break;
				}
				flags(4);
				break;
			}
			case GAMEMESSAGE_UPDATE_CIVICS:
				for (int i = 0; i < m_n.civicOptions; ++i)
					need(i32(), m_n.civics, "no such civic");
				if (m_n.civicOptions < 0)
					return;
				break;
			case GAMEMESSAGE_RESEARCH:
			{
				// (a free tech, the first number over 0: CvNetResearch::Execute gives it with no look at the
				// list, so "none" would be set as had before the list's start)
				const int free = i32();
				flags(1);
				const int tech = i32();
				if (free > 0)
					need(tech, m_n.techs, "no such tech");
				else
					orNone(tech, m_n.techs, "no such tech");
				break;
			}
			case GAMEMESSAGE_ESPIONAGE_CHANGE:
				need(i32(), m_n.teams, "no such team");
				i32();
				break;
			case GAMEMESSAGE_ADVANCED_START_ACTION:
			{
				const int x = i32(), y = i32(), what = i32();
				need(action, ADVANCEDSTARTACTION_AUTOMATE + 1, "no such action");
				if (x != -1 || y != -1)
					plot(x, y);
				if (action == ADVANCEDSTARTACTION_UNIT)
					orNone(what, m_n.units, "no such unit");
				else if (action == ADVANCEDSTARTACTION_BUILDING)
					orNone(what, m_n.buildings, "no such building");
				else if (action == ADVANCEDSTARTACTION_IMPROVEMENT)
					orNone(what, m_n.improvements, "no such improvement");
				else if (action == ADVANCEDSTARTACTION_ROUTE)
					orNone(what, m_n.routes, "no such route");
				else if (action == ADVANCEDSTARTACTION_TECH)
					orNone(what, m_n.techs, "no such tech");
				flags(1);
				break;
			}
			case GAMEMESSAGE_CONVERT:
				orNone(i32(), m_n.religions, "no such religion");
				break;
			case GAMEMESSAGE_EMPIRE_SPLIT:
				i32();
				break;
			case GAMEMESSAGE_FOUND_RELIGION:
				need(i32(), m_n.religions, "no such religion");
				need(i32(), m_n.religions, "no such religion");
				break;
			case GAMEMESSAGE_LAUNCH_SPACESHIP:
				need(i32(), m_n.victories, "no such victory");
				break;
			case GAMEMESSAGE_EVENT_TRIGGERED:
				orNone(i32(), m_n.events, "no such event");
				i32();
				break;
			case GAMEMESSAGE_JOIN_GROUP:
				i32();
				i32();
				break;
			case GAMEMESSAGE_PUSH_MISSION:
			{
				i32();
				const int mission = i32(), a = i32(), b = i32();
				i32();
				need(mission, NUM_MISSION_TYPES, "no such mission");
				pushMission(mission, a, b);
				flags(1);
				break;
			}
			case GAMEMESSAGE_AUTO_MISSION:
				i32();
				break;
			case GAMEMESSAGE_DO_COMMAND:
			{
				i32();
				const int command = i32(), a = i32();
				i32();
				need(command, NUM_COMMAND_TYPES, "no such command");
				if (command == COMMAND_PROMOTION)
					need(a, m_n.promotions, "no such promotion");
				else if (command == COMMAND_UPGRADE)
					need(a, m_n.units, "no such unit");
				else if (command == COMMAND_AUTOMATE)
					need(a, m_n.automates, "no such automation");
				else if (command == COMMAND_LOAD_UNIT)
					need(a, m_n.players, "no such player");
				flags(1);
				break;
			}
			case GAMEMESSAGE_PERCENT_CHANGE:
				i32();
				need(i32(), NUM_COMMERCE_TYPES, "no such commerce");
				break;
			case GAMEMESSAGE_CHANGE_VASSAL:
				need(i32(), m_n.teams, "no such team");
				flags(2);
				break;
			case GAMEMESSAGE_CHOOSE_ELECTION:
				// (the choice: -1 is none. CvGame::addVoteTriggered refuses -1 and numbers too large,
				// and reads aVoteOptions with any other, so a smaller one reads before its start.)
				if (i32() < -1)
					fail("no such choice");
				i32();
				break;
			case GAMEMESSAGE_DIPLO_VOTE:
				i32();
				i32();
				break;
			case GAMEMESSAGE_CHANGE_WAR:
				need(i32(), m_n.teams, "no such team");
				flags(1);
				break;
			case GAMEMESSAGE_PING:
			{
				const int x = i32(), y = i32();
				plot(x, y);
				break;
			}
			default:
				return fail("no such message");
			}
			end();
		}

		void pushMission(int mission, int a, int b)
		{
			switch (mission)
			{
			case MISSION_MOVE_TO: case MISSION_ROUTE_TO: case MISSION_AIRLIFT: case MISSION_NUKE: case MISSION_RECON: case MISSION_PARADROP:
			case MISSION_AIRBOMB: case MISSION_RANGE_ATTACK: case MISSION_AIRSTRIKE:
				plot(a, b);
				break;
			case MISSION_MOVE_TO_UNIT: need(a, m_n.players, "no such player"); break;
			case MISSION_SPREAD: need(a, m_n.religions, "no such religion"); break;
			case MISSION_SPREAD_CORPORATION: need(a, m_n.corporations, "no such corporation"); break;
			case MISSION_JOIN: need(a, m_n.specialists, "no such specialist"); break;
			case MISSION_CONSTRUCT: need(a, m_n.buildings, "no such building"); break;
			case MISSION_BUILD: need(a, m_n.builds, "no such build"); break;
			case MISSION_ESPIONAGE: orNone(a, m_n.espionageMissions, "no such mission"); break;
			default: break;
			}
		}

		void fail(std::string_view why)
		{
			if (m_why.empty())
				m_why = why;
		}
		int i32()
		{
			if (m_at + 4 > m_b.size())
			{
				m_at = m_b.size();
				fail("cut short");
				return 0;
			}
			uint32_t v = 0;
			for (int i = 0; i < 4; ++i)
				v |= uint32_t(m_b[m_at + size_t(i)]) << (8 * i);
			m_at += 4;
			return int(v);
		}
		void flags(int n)
		{
			for (int i = 0; i < n; ++i)
			{
				if (m_at >= m_b.size())
					return fail("cut short");
				if (uint8_t(m_b[m_at++]) > 1)
					return fail("not a yes or no");
			}
		}
		void end()
		{
			if (m_at != m_b.size())
				fail("too long");
		}
		static bool in(int v, int n) { return v >= 0 && (n < 0 || v < n); }
		void need(int v, int n, std::string_view why)
		{
			if (!in(v, n))
				fail(why);
		}
		void orNone(int v, int n, std::string_view why)
		{
			if (v != -1)
				need(v, n, why);
		}
		void plot(int x, int y)
		{
			need(x, m_n.width, "off the map");
			need(y, m_n.height, "off the map");
		}

		std::span<const std::byte> m_b;
		int m_seat;
		const OrderLimits& m_n;
		size_t m_at = 0;
		std::string_view m_why;
	};
}
