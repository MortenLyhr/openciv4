// Checks what a multiplayer game takes from another player (apps/oc4core/OrderCheck.h): their own
// orders, whole, with numbers the game has; nothing in another's name, cut short, or off a list.

#include "OrderCheck.h"

#include <cstdio>
#include <initializer_list>
#include <vector>

using namespace oc4::host;

namespace
{
	int failures = 0;

	struct Order
	{
		std::vector<std::byte> b;
		Order(Command kind, std::initializer_list<int> numbers)
		{
			b.push_back(std::byte(kind));
			add(numbers);
		}
		Order& add(std::initializer_list<int> numbers)
		{
			for (const int v : numbers)
				for (int i = 0; i < 4; ++i)
					b.push_back(std::byte((unsigned(v) >> (8 * i)) & 0xFF));
			return *this;
		}
		Order& flag(int v)
		{
			b.push_back(std::byte(v));
			return *this;
		}
	};

	OrderLimits limits()
	{
		OrderLimits l;
		l.players = 19, l.teams = 19, l.width = 64, l.height = 40;
		l.techs = 92, l.units = 123, l.buildings = 159, l.projects = 11, l.processes = 3, l.religions = 7, l.corporations = 7, l.victories = 7;
		l.events = 339, l.specialists = 14, l.hurries = 2, l.emphasizes = 6, l.promotions = 54, l.automates = 5, l.builds = 23;
		l.espionageMissions = 18, l.civics = 25, l.civicOptions = 5, l.bonuses = 35, l.options = 22, l.improvements = 25, l.routes = 2;
		return l;
	}

	void check(const char* what, const Order& o, bool good, const OrderLimits& l = limits())
	{
		const std::string_view why = OrderCheck::problem(o.b, 3, l);
		if (why.empty() != good)
		{
			std::printf("FAILED: %s: %.*s\n", what, int(why.size()), why.empty() ? "" : why.data());
			++failures;
		}
	}
	void good(const char* what, const Order& o) { check(what, o, true); }
	void bad(const char* what, const Order& o) { check(what, o, false); }
}

int main()
{
	constexpr Command message = Command::Message;
	good("the turn ended", Order(message, { 3, GAMEMESSAGE_TURN_COMPLETE, 3 }));
	bad("from another seat", Order(message, { 2, GAMEMESSAGE_TURN_COMPLETE, 3 }));
	bad("for another player", Order(message, { 3, GAMEMESSAGE_TURN_COMPLETE, 2 }));
	bad("for nobody", Order(message, { 3, GAMEMESSAGE_TURN_COMPLETE, -1 }));
	bad("with more behind it", Order(message, { 3, GAMEMESSAGE_TURN_COMPLETE, 3, 0 }));
	bad("cut short", Order(message, { 3, GAMEMESSAGE_TURN_COMPLETE }));
	bad("of no message", Order(message, { 3, 4000, 3 }));
	bad("of no kind", Order(Command(99), { 3 }));

	good("a tech", Order(message, { 3, GAMEMESSAGE_RESEARCH, 3, 0 }).flag(1).add({ 91 }));
	good("no tech", Order(message, { 3, GAMEMESSAGE_RESEARCH, 3, 0 }).flag(0).add({ -1 }));
	bad("a tech off the list", Order(message, { 3, GAMEMESSAGE_RESEARCH, 3, 0 }).flag(0).add({ 92 }));
	bad("a tech before the list", Order(message, { 3, GAMEMESSAGE_RESEARCH, 3, 0 }).flag(0).add({ -2 }));
	good("a free tech", Order(message, { 3, GAMEMESSAGE_RESEARCH, 3, 1 }).flag(0).add({ 5 }));
	bad("a free tech that is none", Order(message, { 3, GAMEMESSAGE_RESEARCH, 3, 1 }).flag(0).add({ -1 }));
	bad("a flag neither yes nor no", Order(message, { 3, GAMEMESSAGE_RESEARCH, 3, 0 }).flag(7).add({ 1 }));

	good("a move", Order(message, { 3, GAMEMESSAGE_PUSH_MISSION, 3, 8192, MISSION_MOVE_TO, 63, 39, 0 }).flag(0));
	bad("a move off the map", Order(message, { 3, GAMEMESSAGE_PUSH_MISSION, 3, 8192, MISSION_MOVE_TO, 64, 39, 0 }).flag(0));
	good("a rest, which has no plot", Order(message, { 3, GAMEMESSAGE_PUSH_MISSION, 3, 8192, MISSION_FORTIFY, -1, -1, 0 }).flag(0));
	bad("a building off the list", Order(message, { 3, GAMEMESSAGE_PUSH_MISSION, 3, 8192, MISSION_CONSTRUCT, 159, -1, 0 }).flag(0));
	good("a unit to train", Order(message, { 3, GAMEMESSAGE_PUSH_ORDER, 3, 8192, ORDER_TRAIN, 122 }).flag(0).flag(0).flag(1));
	bad("a unit off the list", Order(message, { 3, GAMEMESSAGE_PUSH_ORDER, 3, 8192, ORDER_TRAIN, 123 }).flag(0).flag(0).flag(1));
	good("a process", Order(message, { 3, GAMEMESSAGE_PUSH_ORDER, 3, 8192, ORDER_MAINTAIN, 2 }).flag(0).flag(0).flag(0));
	good("a promotion", Order(message, { 3, GAMEMESSAGE_DO_COMMAND, 3, 8192, COMMAND_PROMOTION, 53, -1 }).flag(0));
	bad("a promotion off the list", Order(message, { 3, GAMEMESSAGE_DO_COMMAND, 3, 8192, COMMAND_PROMOTION, 54, -1 }).flag(0));
	good("a command of no number", Order(message, { 3, GAMEMESSAGE_DO_COMMAND, 3, 8192, COMMAND_WAKE, -1, -1 }).flag(0));
	good("civics", Order(message, { 3, GAMEMESSAGE_UPDATE_CIVICS, 3, 0, 5, 10, 15, 24 }));
	bad("a civic too few", Order(message, { 3, GAMEMESSAGE_UPDATE_CIVICS, 3, 0, 5, 10, 15 }));
	good("a mod's own message", Order(message, { 3, GAMEMESSAGE_MOD_NET_MESSAGE, 1, 2, 3, 4, -5 }));
	good("a start bought, away from the map", Order(message, { 3, GAMEMESSAGE_ADVANCED_START_ACTION, ADVANCEDSTARTACTION_TECH, 3, -1, -1, 5 }).flag(1));

	good("a specialist more", Order(message, { 3, GAMEMESSAGE_DO_TASK, 3, 8192, TASK_CHANGE_SPECIALIST, 13, 1 }).flag(0).flag(0).flag(0).flag(0));
	good("a specialist fewer", Order(message, { 3, GAMEMESSAGE_DO_TASK, 3, 8192, TASK_CHANGE_SPECIALIST, 13, -1 }).flag(0).flag(0).flag(0).flag(0));
	bad("more specialists than a city has people", Order(message, { 3, GAMEMESSAGE_DO_TASK, 3, 8192, TASK_CHANGE_SPECIALIST, 13, 2000000000 }).flag(0).flag(0).flag(0).flag(0));
	bad("... or fewer", Order(message, { 3, GAMEMESSAGE_DO_TASK, 3, 8192, TASK_CHANGE_SPECIALIST, 13, -2000000000 }).flag(0).flag(0).flag(0).flag(0));
	good("a vote chosen", Order(message, { 3, GAMEMESSAGE_CHOOSE_ELECTION, 3, 2, 7 }));
	good("no vote chosen", Order(message, { 3, GAMEMESSAGE_CHOOSE_ELECTION, 3, -1, 7 }));
	bad("a choice before the list", Order(message, { 3, GAMEMESSAGE_CHOOSE_ELECTION, 3, -2, 7 }));

	good("a deal", Order(Command::Deal, { 3, 5, 1, TRADE_TECHNOLOGIES, 12, 1, 0, 1, TRADE_GOLD, 200, 1, 0 }));
	bad("a deal of a tech off the list", Order(Command::Deal, { 3, 5, 1, TRADE_TECHNOLOGIES, 92, 1, 0, 0 }));
	bad("a deal longer than it is", Order(Command::Deal, { 3, 5, 1000000, TRADE_GOLD, 1, 1, 0, 0 }));
	bad("a deal for less than no gold", Order(Command::Deal, { 3, 5, 1, TRADE_GOLD, -500, 1, 0, 0 }));
	bad("a deal for less than no gold a turn", Order(Command::Deal, { 3, 5, 0, 1, TRADE_GOLD_PER_TURN, -5, 1, 0 }));
	{
		Order many(Command::Deal, { 3, 5, 501 });
		for (int i = 0; i < 501; ++i)
			many.add({ TRADE_GOLD, 1, 1, 0 });
		bad("a deal of more than a talk has", many.add({ 0 }));
	}
	bad("a deal with nobody", Order(Command::Deal, { 3, 19, 0, 0 }));
	good("a talk", Order(Command::DiploEvent, { 3, 5, DIPLOEVENT_JOIN_WAR, 4, -1 }));
	bad("a war with no team", Order(Command::DiploEvent, { 3, 5, DIPLOEVENT_JOIN_WAR, 19, -1 }));
	good("an option", Order(Command::PlayerOption, { 3, 21, 1 }));
	bad("an option off the list", Order(Command::PlayerOption, { 3, 22, 1 }));

	// (a mod's own game core: what is in its messages is not known, whose they are is)
	OrderLimits mod = limits();
	mod.knownMessages = false;
	check("a mod's message", Order(message, { 3, 4000, 1, 2, 3 }), true, mod);
	check("a mod's message of another", Order(message, { 2, 4000, 1, 2, 3 }), false, mod);
	// (... nor how it numbers its trade items and events: AND2 and CoM have four more before
	// TRADE_TECHNOLOGIES, so there this is a tech, 95, for gold, and not a team)
	check("a mod's deal", Order(Command::Deal, { 3, 5, 1, TRADE_PEACE, 95, 1, 0, 1, 4000, 200, 1, 0 }), true, mod);
	check("a mod's deal with nobody", Order(Command::Deal, { 3, 19, 0, 0 }), false, mod);
	check("a mod's deal longer than it is", Order(Command::Deal, { 3, 5, 1000000, TRADE_GOLD, 1, 1, 0, 0 }), false, mod);
	check("a mod's deal of another", Order(Command::Deal, { 2, 5, 0, 0 }), false, mod);
	check("a mod's talk", Order(Command::DiploEvent, { 3, 5, 4000, 95, -1 }), true, mod);
	check("a mod's talk with nobody", Order(Command::DiploEvent, { 3, 19, 4000, 95, -1 }), false, mod);
	check("a mod's talk cut short", Order(Command::DiploEvent, { 3, 5, 4000 }), false, mod);

	if (OrderCheck::problem({}, 3, limits()).empty() || OrderCheck::seatOf({}) != -1)
	{
		std::printf("FAILED: nothing at all\n");
		++failures;
	}
	if (!failures)
		std::printf("orders checked as they should be\n");
	return failures ? 1 : 0;
}
