// Checks what an order needs beyond its numbers (apps/oc4core/OrderRules.h): the choice the game
// gave, the leader's agreement.

#include "OrderRules.h"

#include <cstdio>

using namespace oc4::host;

namespace
{
	int failures = 0;
	void check(const char* what, bool right)
	{
		if (!right)
			std::printf("FAILED: %s\n", what), ++failures;
	}
	void good(const char* what, std::string_view why) { check(what, why.empty()); }
	void bad(const char* what, std::string_view why) { check(what, !why.empty()); }
}

int main()
{
	// free techs
	Owed o;
	bad("a free tech nobody gave", researchProblem({ 1, o.freeTech(3), true }));
	o.freeTechs(3, 2);
	check("another player's is not this one's", !o.freeTech(2) && !o.freeTech(-1) && !o.freeTech(64));
	good("a free tech the game gave", researchProblem({ 2, o.freeTech(3), true }));
	bad("one that cannot be researched", researchProblem({ 2, o.freeTech(3), false }));
	o.tookFreeTech(3);
	o.tookFreeTech(3);
	bad("a third of two", researchProblem({ 1, o.freeTech(3), true }));
	good("research as ever", researchProblem({ 0, false, false }));
	good("research from a script", researchProblem({ -1, false, false }));

	// religions
	check("no religion nobody gave", !o.hasReligion(3, 4));
	o.religion(3, 4);
	check("the one the game gave", o.hasReligion(3, 4) && !o.hasReligion(2, 4) && !o.hasReligion(3, 5));
	o.tookReligion(3, 4);
	check("once", !o.hasReligion(3, 4));

	// wars
	bad("peace by one side", warProblem({ false, true, false }));
	good("a war", warProblem({ true, true, false }));
	bad("a war under a peace treaty", warProblem({ true, false, false }));
	good("on a vassal that refused", warProblem({ true, false, true }));

	// talks
	const TalkEvents e{ 1, 2, 3, 4, 5, 6, 7, 8 };
	bad("an event for another person", talkProblem(0, e, { false, true, true, true }));
	good("a first meeting", talkProblem(0, e, { true, false, false, true }));
	bad("help nobody asked for", talkProblem(e.giveHelp, e, { true, false, false, true }));
	o.asked({ 5, 3, Ask::Help, -1, { { 0, 100 } }, {} });
	o.asked({ 5, 3, Ask::JoinWar, 7, {}, {} });
	check("asked", o.wasAsked(5, 3, Ask::Help, -1) && !o.wasAsked(5, 2, Ask::Help, -1) && !o.wasAsked(6, 3, Ask::Help, -1) && !o.wasAsked(5, 3, Ask::Tribute, -1));
	check("a war on the team named", o.wasAsked(5, 3, Ask::JoinWar, 7) && !o.wasAsked(5, 3, Ask::JoinWar, 8));
	good("help asked for", talkProblem(e.giveHelp, e, { true, o.wasAsked(5, 3, Ask::Help, -1), false, true }));
	o.tookAsked(5, 3, Ask::Help, -1);
	bad("the same help again", talkProblem(e.giveHelp, e, { true, o.wasAsked(5, 3, Ask::Help, -1), false, true }));
	bad("a war that may not be declared", talkProblem(e.joinWar, e, { true, true, false, false }));
	bad("research told to a stranger", talkProblem(e.researchTech, e, { true, false, false, true }));
	good("research told to a vassal", talkProblem(e.researchTech, e, { true, false, true, true }));
	bad("a city pointed out to a stranger", talkProblem(e.targetCity, e, { true, false, false, true }));

	// deals
	bad("a deal with a person", dealProblem({ false, true, true, true }));
	bad("a deal the leader refuses", dealProblem({ true, true, false, false }));
	good("a deal the leader takes", dealProblem({ true, true, false, true }));
	bad("a deal for what is not there", dealProblem({ true, false, true, true }));
	o.asked({ 5, 3, Ask::Other, -1, { { 0, 50 } }, { { 2, 9 }, { 2, 4 } } });
	check("the leader's own offer", o.wasOffered(5, 3, { { 0, 50 } }, { { 2, 4 }, { 2, 9 } }));
	check("not a larger one", !o.wasOffered(5, 3, { { 0, 50 } }, { { 2, 4 }, { 2, 9 }, { 2, 1 } }) && !o.wasOffered(5, 3, {}, { { 2, 4 }, { 2, 9 } }) && !o.wasOffered(5, 2, { { 0, 50 } }, { { 2, 4 }, { 2, 9 } }));
	check("nothing for nothing is no offer", !o.wasOffered(5, 3, {}, {}));
	good("a deal the leader came with", dealProblem({ true, true, o.wasOffered(5, 3, { { 0, 50 } }, { { 2, 9 }, { 2, 4 } }), false }));

	o.tookOffered(5, 3, { { 0, 50 } }, { { 2, 4 }, { 2, 9 } });
	check("an offer is taken once", !o.wasOffered(5, 3, { { 0, 50 } }, { { 2, 9 }, { 2, 4 } }));

	// what a joining player's game is told: all that is owed, and no greeting
	Owed told;
	told.asked({ 5, 3, Ask::Other, -1, {}, {} });
	told.asked({ 5, 3, Ask::Tribute, -1, { { 0, 9 } }, {}, "as saved" });
	told.freeTechs(3, 2);
	told.religion(3, 4);
	check("handed on", told.talks().size() == 1 && told.talks()[0].whole == "as saved" && told.freeTechs(3) == 2 && told.freeTechs(99) == 0 && told.religions().size() == 1);

	for (int i = 0; i < 500; ++i)
		o.asked({ 5, 3, Ask::Help, i, {}, {} }), o.religion(1, i), o.freeTechs(1, 1000);
	check("what is kept has an end", !o.wasAsked(5, 3, Ask::Help, 0) && o.wasAsked(5, 3, Ask::Help, 499) && o.talks().size() <= 64 && o.freeTechs(1) <= 1000);

	if (failures)
		return 1;
	std::printf("orders ruled as they should be\n");
	return 0;
}
