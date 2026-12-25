// The countdowns and votes for players who dropped out (LostPlayers.h).
#undef NDEBUG
#include "HostVote.h"
#include "TurnClock.h"
#include "LostPlayers.h"
#include <cassert>
#include <cstdio>

using oc4::host::LostPlayers;
using namespace std::chrono_literals;

int main()
{
	const LostPlayers::Time t{};
	using Seats = std::vector<int>;

	// Half is enough: one of two, two of three, two of four.
	assert(LostPlayers::needed(1, 50) == 1 && LostPlayers::needed(2, 50) == 1 && LostPlayers::needed(3, 50) == 2 && LostPlayers::needed(4, 50) == 2);
	assert(LostPlayers::needed(4, 100) == 4 && LostPlayers::needed(5, 1) == 1 && LostPlayers::needed(3, 67) == 3 && LostPlayers::needed(0, 50) == 1);

	// Each has a time of their own.
	LostPlayers a({ 5, 50 });
	a.lost(1, t);
	a.lost(2, t + 60s);
	assert(a.board(t + 60s, { 0, 3 }, 4s) == std::vector<LostPlayers::Row>({ { 1, false, 240, 0 } }));
	assert(a.board(t + 70s, { 0, 3 }, 4s).size() == 2);
	assert(a.takeDue(t + 299s, { 0, 3 }).empty());
	assert(a.takeDue(t + 300s, { 0, 3 }) == Seats{ 1 });
	assert(!a.empty() && a.has(2) && !a.has(1));
	a.back(2);
	assert(a.empty() && a.takeDue(t + 999s, { 0, 3 }).empty());

	// Never by itself, then by votes. Nobody votes twice, for themselves, or after leaving.
	LostPlayers b({ 0, 50 });
	b.lost(1, t);
	assert(b.takeDue(t + 24h, { 0, 2, 3 }).empty() && b.board(t + 24h, { 0, 2, 3 }, 4s)[0].seconds == -1);
	b.vote(1, 1);
	b.vote(2, 1);
	b.vote(2, 1);
	b.vote(2, 5); // (not lost)
	assert(b.board(t + 9s, { 0, 2, 3 }, 4s)[0].votes == 1);
	assert(b.takeDue(t + 9s, { 0, 2, 3 }).empty());
	b.lost(2, t + 10s);
	assert(b.board(t + 10s, { 0, 3 }, 4s)[0].votes == 0 && b.takeDue(t + 10s, { 0, 3 }).empty());
	b.vote(3, 1);
	assert(b.takeDue(t + 11s, { 0, 3 }) == Seats{ 1 } && b.has(2));

	// Back and loading: two minutes at least, but once only; gone again, the time runs on.
	LostPlayers c({ 1, 50 });
	c.lost(1, t);
	c.loading(1, t + 50s);
	assert(c.board(t + 50s, { 0 }, 4s)[0].loading && c.board(t + 50s, { 0 }, 4s)[0].seconds == 120);
	c.lost(1, t + 60s);
	assert(!c.board(t + 60s, { 0 }, 4s)[0].loading && c.board(t + 60s, { 0 }, 4s)[0].seconds == 110);
	c.loading(1, t + 100s);
	assert(c.takeDue(t + 169s, { 0 }).empty() && c.takeDue(t + 170s, { 0 }) == Seats{ 1 });

	// Two players after the host was lost, one of them hosting: alone they wait, however long, until they vote.
	LostPlayers d({ 5, 50 });
	d.lost(0, t);
	assert(!d.enough({ 1 }) && d.enough({ 1, 2 }));
	assert(d.takeDue(t + 24h, { 1 }, false).empty() && d.board(t + 24h, { 1 }, 4s, false)[0].seconds == -1);
	d.vote(1, 0);
	assert(d.takeDue(t + 24h, { 1 }, false) == Seats{ 0 });
	// Who hosts: the votes needed, and the yes of who is to.
	using oc4::host::HostVote;
	using State = HostVote::State;
	const Seats four{ 0, 1, 2, 3 };
	HostVote v;
	assert(v.state(t, four, 50) == State::None && v.start(1, 2, t) && !v.start(3, 1, t));
	assert(v.state(t, four, 50) == State::Open);
	v.say(3, true); // (two of four, but not the one who is to host)
	assert(v.state(t, four, 50) == State::Open && v.state(t + 60s, four, 50) == State::Late);
	v.say(2, true);
	assert(v.state(t, four, 50) == State::Passed && v.state(t, four, 100) == State::Open);
	v.say(2, false); // (the first word counts)
	assert(v.state(t, four, 50) == State::Passed && v.state(t, { 0, 1, 3 }, 50) == State::Left);
	v.close();
	assert(!v.open() && v.start(0, 1, t));
	v.say(1, false);
	assert(v.state(t, four, 50) == State::Refused);
	v.close();
	v.start(0, 1, t);
	v.say(2, false), v.say(3, false);
	assert(v.state(t, four, 50) == State::Open && v.state(t, four, 75) == State::Against);
	v.close();
	// When two play, the host must agree too, whatever the setting says.
	assert(HostVote::needed(2, 1) == 2 && HostVote::needed(3, 50) == 2 && HostVote::needed(3, 1) == 1);
	assert(v.start(1, 1, t) && v.state(t, { 0, 1 }, 1) == State::Open && v.state(t + 60s, { 0, 1 }, 50) == State::Late);
	v.say(0, true);
	assert(v.state(t, { 0, 1 }, 50) == State::Passed);
	v.close();
	v.start(1, 1, t);
	v.say(0, false);
	assert(v.state(t, { 0, 1 }, 1) == State::Against);

	// While the game is paused nobody's time runs.
	{
		LostPlayers p({ 5, 50 });
		p.lost(1, t);
		p.hold(10min);
		assert(p.takeDue(t + 14min, { 0, 2 }).empty() && p.takeDue(t + 15min, { 0, 2 }) == std::vector<int>{ 1 });
	}
	// A turn's time limit: none for the first turn, then so many frames, the same in a game that takes another's state.
	{
		oc4::host::TurnClock c, d;
		const auto slices = [] { return 240; }; // (a minute)
		c.start(false);
		assert(!c.frame(3, slices) && c.secondsLeft() == -1);
		c.start(true), d.start(true);
		for (int i = 0; i < 10000; ++i)
			assert(!c.frame(3, slices));
		assert(c.secondsLeft() == -1 && !c.frame(4, slices) && c.secondsLeft() == 60);
		for (int i = 0; i < 1000; ++i)
			assert(!c.frame(4, slices));
		std::vector<std::byte> state = c.bytes();
		state.push_back(std::byte(7));
		d.take(state);
		assert(state.size() == 1 && state[0] == std::byte(7) && d.secondsLeft() == 27);
		int left = 0;
		while (!c.frame(4, slices))
			assert(!d.frame(4, slices)), ++left;
		assert(d.frame(4, slices) && c.frame(4, slices) && left == 60 * 1000 / 33 - 1000 - 1 && !c.frame(5, slices) && c.secondsLeft() == 60);
		bool refused = false;
		try { d.take(state); } catch (const std::exception&) { refused = true; }
		assert(refused);
	}

	std::puts("ok");
}
