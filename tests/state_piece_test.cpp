// The pieces of a game's state that players compare (StatePiece.h).
#undef NDEBUG
#include "StatePiece.h"
#include <cassert>
#include <cstdio>
#include <cstring>

using oc4::host::StatePiece;

static void ints(StatePiece& p, std::initializer_list<int> values)
{
	for (const int v : values)
		p.add('i', &v, 1, nullptr);
}

// As CvGame::write has it: things, the names of two cities lost, two seeds, the replay, things.
static StatePiece game(int messages, int gold, bool whole = true, int loaded = 2)
{
	StatePiece p;
	ints(p, { 7, gold, 2 });
	p.add('w', nullptr, 0, nullptr);
	p.add('w', nullptr, 0, nullptr);
	const int seeds[2] = { 11, -22 };
	p.add('i', &seeds[0], 1, nullptr);
	p.add('i', &seeds[1], 1, nullptr);
	ints(p, { messages });
	for (int m = 0; m < messages; ++m)
	{
		ints(p, { m, 1, 10, 12, 0 });
		if (whole)
			p.add('w', nullptr, 0, nullptr);
		ints(p, { 37 });
	}
	ints(p, { loaded, 99 });
	return p;
}

// A player with a city: what it has, and what is only remembered of it.
static StatePiece player(int gold, int remembered)
{
	StatePiece p;
	const auto many = [&](char kind, uint32_t count, int value) {
		const std::vector<int> v(count, value);
		const std::vector<char> b(count, char(value));
		p.add(kind, kind == 'i' ? static_cast<const void*>(v.data()) : b.data(), count, nullptr);
	};
	ints(p, { gold, 1, 2, 3 });
	many('i', 1, remembered), many('b', 1, remembered); // ranks
	many('i', 3, remembered), many('b', 3, remembered), many('i', 3, remembered), many('b', 3, remembered);
	many('i', 4, remembered), many('b', 4, remembered);
	many('b', 8, 1), many('i', 3, 5); // the city's AI
	ints(p, { remembered, remembered }), many('i', 19, remembered), ints(p, { remembered, remembered, 6, 7 });
	for (int i = 0; i < 7; ++i) // a unit
		many('b', 1, i == 4 ? remembered : 0);
	ints(p, { 1, 2, 3, 4, 5, 6, 7, 8 }), many('i', 4, 0);
	p.add('w', nullptr, 0, nullptr);
	p.add('t', "", 0, nullptr);
	ints(p, { 0, 1, 2, 3, 4, 5, 6 }); // the player's AI
	ints(p, { remembered, remembered, remembered, remembered });
	many('i', 3, remembered), many('i', 4, remembered), many('i', 4, remembered), ints(p, { remembered, remembered, remembered });
	many('i', 40, 8), many('i', 40, 9), many('i', 19, 10);
	many('i', 35, remembered), many('i', 90, 11), many('i', 12, 12), many('i', 19, remembered);
	return p;
}

int main()
{
	const auto place = [](const void*) { return std::string("here"); };

	// The same whatever the replay holds; another when anything else differs.
	StatePiece a = game(1, 100), b = game(3, 100, true, 3), c = game(3, 101);
	assert(a.mark() != b.mark());
	for (StatePiece* p : { &a, &b, &c })
		assert(p->leaveOutReplay());
	assert(a.mark() == b.mark() && b.mark() != c.mark());
	assert(a.bytes.size() == 6 * 4 && a.writes.size() == 8);

	// Anything else in the replay's place: kept whole.
	StatePiece odd = game(3, 100, false);
	const uint64_t before = odd.mark();
	assert(!odd.leaveOutReplay() && odd.mark() == before);
	StatePiece none;
	assert(!none.leaveOutReplay());

	// The game's script text (a mod keeps each player's own there) does not count, a later text does.
	const auto scripted = [](const char* first, const char* second) {
		StatePiece p;
		ints(p, { 1 });
		p.add('t', first, uint32_t(std::strlen(first)), nullptr);
		ints(p, { 2 });
		p.add('t', second, uint32_t(std::strlen(second)), nullptr);
		return p;
	};
	StatePiece s = scripted("mine", "both"), t = scripted("yours!", "both"), u = scripted("mine", "other");
	assert(s.mark() != t.mark());
	for (StatePiece* p : { &s, &t, &u })
		assert(p->leaveOutScriptText());
	assert(s.mark() == t.mark() && s.mark() != u.mark() && s.writes.size() == 3);
	assert(!none.leaveOutScriptText());

	// What is only remembered does not count, all else does.
	StatePiece d = player(100, 0), e = player(100, 1), f = player(101, 0);
	assert(d.mark() != e.mark());
	for (StatePiece* p : { &d, &e, &f })
		assert(p->leaveOutRemembered(19));
	assert(d.mark() == e.mark() && d.mark() != f.mark());
	assert(d.writes.size() == 4 + 2 + 2 + (6 + 8 + 1 + 2) + 7 + 3 + 2);

	// The bytes between a list item's members do not count, the members do.
	StatePiece g, h;
	const char orders[2][16] = { { 1, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0, 1, 0, 0, 0 }, { 1, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0, 1, 7, 8, 9 } };
	g.add('c', orders[0], 16, nullptr);
	h.add('c', orders[1], 16, nullptr);
	assert(g.mark() != h.mark());
	h.clearFiller(16, 13);
	assert(g.mark() == h.mark());
	h.clearFiller(16, 12);
	assert(g.mark() != h.mark());

	// What differs.
	assert(difference(b, c, place) == "write 1, here: the host 100, here 101\n");
	const int many[4] = { 1, 2, 3, 4 }, other[4] = { 1, 2, 5, 4 };
	b.add('i', many, 4, nullptr);
	c.add('i', other, 4, nullptr);
	assert(difference(b, c, place).ends_with("write 8, here [2 of 4]: the host 3, here 5\n"));
	b.add('t', "abc", 3, nullptr);
	c.add('t', "abcd", 4, nullptr);
	assert(difference(b, c, place).find("the host \"abc\", here \"abcd\"") != std::string::npos);

	// Over the link and back; nothing broken is taken.
	StatePiece back;
	assert(back.unpack(c.packed()) && back.mark() == c.mark() && back.writes.size() == c.writes.size());
	std::vector<std::byte> bytes = c.packed();
	for (size_t n = 0; n < bytes.size(); ++n)
		assert(!back.unpack({ bytes.begin(), bytes.begin() + ptrdiff_t(n) }));
	bytes[12] = std::byte('?');
	assert(!back.unpack(bytes));
	bytes = c.packed();
	for (int i = 8; i < 12; ++i)
		bytes[size_t(i)] = std::byte(0xFF);
	assert(!back.unpack(bytes));

	// The size, the order and the piece count too.
	StatePiece x, y;
	ints(x, { 0 });
	ints(y, { 0, 0 });
	assert(x.mark() != y.mark());
	y = x;
	y.index = 1;
	assert(x.mark() != y.mark());
	std::puts("ok");
}
