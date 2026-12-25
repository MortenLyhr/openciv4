// Checks the counting of the turns the AI plays for the player (apps/oc4core/Watch.h): a number of
// turns, without an end, paused, one turn at a time.

#include "Watch.h"

#include <cstdio>

using oc4::host::Watch;

namespace
{
	int failures = 0;

	void check(bool ok, const char* what)
	{
		if (!ok)
		{
			std::printf("FAILED: %s\n", what);
			++failures;
		}
	}
}

int main()
{
	{
		Watch w;
		check(!w.on() && !w.runs() && !w.paused(), "nothing at first");
		check(!w.turnBegan(), "the player's own turns end nothing");
		w.pause(true);
		w.step();
		check(!w.on() && !w.runs() && !w.paused(), "no pause and no step while the player plays");
	}
	{
		Watch w;
		w.start(3);
		check(w.on() && w.runs() && w.turnsLeft() == 3, "started for three turns");
		check(!w.turnBegan() && !w.turnBegan() && w.turnsLeft() == 1, "two of them gone");
		check(w.turnBegan(), "the third one is the last");
		w.stop();
		check(!w.on() && !w.turnBegan(), "stopped");
	}
	{
		Watch w;
		w.start(1);
		check(w.turnBegan(), "one turn: back at the next");
	}
	{
		Watch w;
		w.start(0);
		bool back = false;
		for (int i = 0; i < 1000; ++i)
			back = back || w.turnBegan();
		check(!back && w.on() && w.turnsLeft() == 0, "without an end");
		w.start(-5);
		check(w.on() && w.turnsLeft() == 0, "a negative number is none");
	}
	{
		Watch w;
		w.start(10);
		w.pause(true);
		check(w.on() && w.paused() && !w.runs(), "paused");
		w.step();
		check(w.runs() && !w.paused(), "one turn: it goes on");
		check(!w.turnBegan() && w.paused() && !w.runs() && w.turnsLeft() == 9, "... to the next, then waits again");
		w.pause(false);
		check(w.runs() && !w.turnBegan() && w.runs(), "resumed: turn after turn");
		w.step();
		check(!w.turnBegan() && w.paused(), "a step while it runs ends in a pause");
		w.step();
		w.pause(true);
		check(!w.runs(), "paused in the middle of a step");
		w.start(2);
		check(w.runs(), "started again: not paused");
	}
	{
		Watch w;
		const auto t = Watch::Clock::now();
		w.start(0, false);
		check(w.runs(t), "slowly: the first turn at once");
		w.turnBegan(t);
		check(w.on() && !w.paused() && !w.runs(t) && w.runs(t + Watch::kTurn), "... the next one a while after");
		w.setFast(true);
		check(w.fast() && w.runs(t), "as fast as it can: no wait");
		w.setFast(false);
		w.step();
		check(w.runs(t), "one turn asked for: no wait");
		w.start(0, false);
		w.pause(true);
		check(w.paused() && !w.runs(t + Watch::kTurn), "a game to watch: paused at first");
		w.step();
		check(w.runs(t) && !w.turnBegan(t) && w.paused(), "... one turn of it, then it waits again");
		w.pause(false);
		check(!w.fast() && w.runs(t + Watch::kTurn), "... resumed: slowly");
		w.stop();
		w.setFast(true);
		check(!w.fast(), "nothing to hurry while the player plays");
	}
	if (!failures)
		std::printf("watch: ok\n");
	return failures ? 1 : 0;
}
