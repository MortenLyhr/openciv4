#include "StatePiece.h"

#include <algorithm>
#include <cstring>
#include <format>

namespace oc4::host
{
	namespace
	{
		void put32(std::vector<std::byte>& b, uint32_t v)
		{
			for (int i = 0; i < 4; ++i)
				b.push_back(std::byte((v >> (8 * i)) & 0xFF));
		}

		uint32_t get32(const std::byte* p)
		{
			uint32_t v = 0;
			for (int i = 0; i < 4; ++i)
				v |= uint32_t(p[i]) << (8 * i);
			return v;
		}

		template <class T>
		T as(const std::byte* p)
		{
			T v;
			std::memcpy(&v, p, sizeof(T));
			return v;
		}

		std::string value(char kind, const std::byte* p)
		{
			switch (kind)
			{
			case 'c':
			case 'b': return std::to_string(int(as<uint8_t>(p)));
			case 's': return std::to_string(as<int16_t>(p));
			case 'f': return std::format("{}", as<float>(p));
			case 'd': return std::format("{}", as<double>(p));
			default: return std::to_string(as<int32_t>(p));
			}
		}

		std::string words(const StatePiece::Write& w, const std::byte* p)
		{
			std::string out = "\"";
			for (uint32_t i = 0; i < std::min(w.count, 60u); ++i)
			{
				const char c = char(p[i]);
				out += c >= ' ' && c < 127 ? c : '.';
			}
			return out + (w.count > 60 ? "...\"" : "\"");
		}
	}

	uint32_t StatePiece::sizeOf(char kind)
	{
		switch (kind)
		{
		case 'c':
		case 'b':
		case 't': return 1;
		case 's': return 2;
		case 'd': return 8;
		case 'w': return 0;
		default: return 4;
		}
	}

	void StatePiece::add(char kind, const void* values, uint32_t count, const void* from)
	{
		writes.push_back({ kind, count, from });
		const auto* p = static_cast<const std::byte*>(values);
		if (const size_t size = size_t(sizeOf(kind)) * count)
			bytes.insert(bytes.end(), p, p + size);
	}

	uint64_t StatePiece::mark() const
	{
		// (eight bytes at a time: a late game has megabytes)
		constexpr uint64_t k = 0x9E3779B97F4A7C15ull;
		uint64_t h = (uint64_t(index) << 32 ^ bytes.size()) * k ^ writes.size();
		const auto mix = [&](uint64_t v) {
			h = (h ^ v) * k;
			h ^= h >> 32;
		};
		size_t at = 0;
		for (; at + 8 <= bytes.size(); at += 8)
			mix(as<uint64_t>(bytes.data() + at));
		uint64_t last = 0;
		if (at < bytes.size())
			std::memcpy(&last, bytes.data() + at, bytes.size() - at);
		mix(last);
		return h;
	}

	bool StatePiece::leaveOutReplay()
	{
		static constexpr char kMessage[] = { 'i', 'i', 'i', 'i', 'i', 'w', 'i' };
		constexpr size_t kWrites = std::size(kMessage), kBytes = 6 * 4;
		std::vector<size_t> byteAt(writes.size() + 1);
		for (size_t i = 0; i < writes.size(); ++i)
			byteAt[i + 1] = byteAt[i] + size_t(sizeOf(writes[i].kind)) * writes[i].count;
		// (a message's text comes 6 writes after the count. Other names are in the game's piece too:
		// the longest run of messages it is)
		size_t start = 0, messages = 0;
		for (size_t text = 6; text < writes.size(); ++text)
		{
			const size_t at = text - 6;
			if (writes[text].kind != 'w' || writes[at].kind != 'i' || writes[at].count != 1)
				continue;
			const size_t n = get32(bytes.data() + byteAt[at]);
			if (n <= messages || n > (writes.size() - at - 1) / kWrites)
				continue;
			bool all = true;
			for (size_t i = 0; all && i < n * kWrites; ++i)
			{
				const Write& w = writes[at + 1 + i];
				all = w.kind == kMessage[i % kWrites] && (w.kind == 'w' || w.count == 1);
			}
			if (all)
				start = at, messages = n;
		}
		if (messages == 0)
			return false;
		std::vector<bool> out(writes.size());
		std::fill_n(out.begin() + ptrdiff_t(start), std::min(2 + messages * kWrites, writes.size() - start), true);
		leaveOut(out);
		return true;
	}

	bool StatePiece::leaveOutScriptText()
	{
		const auto text = std::ranges::find(writes, 't', &Write::kind);
		if (text == writes.end())
			return false;
		std::vector<bool> out(writes.size());
		out[size_t(text - writes.begin())] = true;
		leaveOut(out);
		return true;
	}

	void StatePiece::leaveOut(const std::vector<bool>& out)
	{
		size_t from = 0, to = 0, kept = 0;
		for (size_t i = 0; i < writes.size(); ++i)
		{
			const size_t size = size_t(sizeOf(writes[i].kind)) * writes[i].count;
			if (!out[i])
			{
				if (size && to != from)
					std::memmove(bytes.data() + to, bytes.data() + from, size);
				to += size;
				writes[kept++] = writes[i];
			}
			from += size;
		}
		bytes.resize(to);
		writes.resize(kept);
	}

	void StatePiece::clearFiller(uint32_t size, uint32_t from)
	{
		size_t at = 0;
		for (const Write& w : writes)
		{
			if (w.kind == 'c' && w.count == size)
				std::fill(bytes.begin() + ptrdiff_t(at + from), bytes.begin() + ptrdiff_t(at + size), std::byte(0));
			at += size_t(sizeOf(w.kind)) * w.count;
		}
	}

	bool StatePiece::leaveOutRemembered(uint32_t players)
	{
		struct Shape
		{
			char kind;
			uint32_t count; // (0: any)
			bool out;
		};
		const Shape ranks[] = { { 'i', 1, true }, { 'b', 1, true }, { 'i', 3, true }, { 'b', 3, true }, { 'i', 3, true }, { 'b', 3, true }, { 'i', 4, true }, { 'b', 4, true } };
		const Shape closeness[] = { { 'b', 0, false }, { 'i', 3, false }, { 'i', 1, true }, { 'i', 1, true }, { 'i', players, true }, { 'i', 1, true }, { 'i', 1, true },
			{ 'i', 1, false }, { 'i', 1, false } };
		const Shape averages[] = { { 'i', 1, true }, { 'i', 1, true }, { 'i', 1, true }, { 'i', 1, true }, { 'i', 3, true }, { 'i', 4, true }, { 'i', 4, true }, { 'i', 1, true },
			{ 'i', 1, true }, { 'i', 1, true }, { 'i', 0, false }, { 'i', 0, false }, { 'i', players, false } };
		const Shape values[] = { { 'i', 0, true }, { 'i', 0, false }, { 'i', 0, false }, { 'i', players, true } };

		const Shape unit[] = { { 'b', 1, false }, { 'b', 1, false }, { 'b', 1, false }, { 'b', 1, false }, { 'b', 1, true }, { 'b', 1, false }, { 'b', 1, false },
			{ 'i', 1, false }, { 'i', 1, false }, { 'i', 1, false }, { 'i', 1, false }, { 'i', 1, false }, { 'i', 1, false }, { 'i', 1, false }, { 'i', 1, false },
			{ 'i', 4, false }, { 'w', 0, false }, { 't', 0, false } };

		std::vector<bool> out(writes.size());
		const auto fits = [&](const auto& shape, size_t at) {
			if (at + std::size(shape) > writes.size())
				return false;
			for (size_t i = 0; i < std::size(shape); ++i)
				if (writes[at + i].kind != shape[i].kind || (shape[i].count && writes[at + i].count != shape[i].count))
					return false;
			for (size_t i = 0; i < std::size(shape); ++i)
				if (shape[i].out)
					out[at + i] = true;
			return true;
		};
		size_t inRanks = 0, inCloseness = 0;
		bool inAverages = false;
		for (size_t at = 0; at < writes.size(); ++at)
		{
			inRanks += fits(ranks, at) ? 1 : 0;
			inCloseness += fits(closeness, at) ? 1 : 0;
			inAverages = fits(averages, at) || inAverages;
			fits(unit, at);
		}
		const bool inValues = writes.size() >= std::size(values) && fits(values, writes.size() - std::size(values));
		leaveOut(out);
		return inRanks == inCloseness && inAverages && inValues;
	}

	std::vector<std::byte> StatePiece::packed() const
	{
		std::vector<std::byte> b;
		b.reserve(16 + writes.size() * 5 + bytes.size());
		put32(b, index);
		put32(b, uint32_t(turn));
		put32(b, uint32_t(writes.size()));
		for (const Write& w : writes)
		{
			b.push_back(std::byte(w.kind));
			put32(b, w.count);
		}
		b.insert(b.end(), bytes.begin(), bytes.end());
		return b;
	}

	bool StatePiece::unpack(const std::vector<std::byte>& from)
	{
		*this = {};
		if (from.size() < 12)
			return false;
		index = get32(from.data());
		turn = int(get32(from.data() + 4));
		const size_t count = get32(from.data() + 8);
		if (count > (from.size() - 12) / 5)
			return false;
		uint64_t size = 0;
		writes.reserve(count);
		for (size_t i = 0; i < count; ++i)
		{
			const std::byte* p = from.data() + 12 + i * 5;
			const Write w{ char(p[0]), get32(p + 1) };
			if (w.kind == 0 || !std::strchr("cbsifdtw", w.kind))
				return false;
			size += uint64_t(sizeOf(w.kind)) * w.count;
			writes.push_back(w);
		}
		const size_t head = 12 + count * 5;
		if (size != from.size() - head)
			return false;
		bytes.assign(from.begin() + ptrdiff_t(head), from.end());
		return true;
	}

	std::string difference(const StatePiece& host, const StatePiece& mine, const std::function<std::string(const void*)>& place, size_t most)
	{
		if (host.index != mine.index)
			return "two different pieces\n";
		std::string out;
		size_t at = 0, found = 0;
		const size_t both = std::min(host.writes.size(), mine.writes.size());
		size_t i = 0;
		for (; i < both; ++i)
		{
			const StatePiece::Write &h = host.writes[i], &m = mine.writes[i];
			if (h.kind != m.kind || h.count != m.count)
			{
				// (a text of another length, or a list with more in it: what follows no longer pairs up)
				out += std::format("write {}, {}: from here on the two are built differently (the host {} x {}, here {} x {})\n", i, place(m.from), h.kind,
					h.count, m.kind, m.count);
				if (h.kind == 't' && m.kind == 't')
					out += std::format("  the host {}, here {}\n", words(h, host.bytes.data() + at), words(m, mine.bytes.data() + at));
				break;
			}
			const uint32_t one = StatePiece::sizeOf(m.kind);
			const std::byte *a = host.bytes.data() + at, *b = mine.bytes.data() + at;
			at += size_t(one) * m.count;
			if (one == 0 || m.count == 0 || std::memcmp(a, b, size_t(one) * m.count) == 0)
				continue;
			if (++found > most)
				break;
			const std::string where = std::format("write {}, {}", i, place(m.from));
			if (m.kind == 't')
				out += std::format("{}: the host {}, here {}\n", where, words(h, a), words(m, b));
			else
				for (uint32_t k = 0, told = 0; k < m.count && told < 8; ++k)
					if (std::memcmp(a + k * one, b + k * one, one) != 0)
					{
						out += std::format("{}{}: the host {}, here {}\n", where, m.count > 1 ? std::format(" [{} of {}]", k, m.count) : "",
							value(m.kind, a + k * one), value(m.kind, b + k * one));
						++told;
					}
		}
		if (found > most)
			out += "... and more\n";
		else if (i == both && host.writes.size() != mine.writes.size())
			out += std::format("the host has {} writes, here {}\n", host.writes.size(), mine.writes.size());
		return out.empty() ? "no difference found\n" : out;
	}

	std::string asText(const StatePiece& piece, const std::function<std::string(const void*)>& place)
	{
		std::string out;
		size_t at = 0;
		for (const StatePiece::Write& w : piece.writes)
		{
			const std::byte* p = piece.bytes.data() + at;
			out += place(w.from) + " " + w.kind + " ";
			if (w.kind == 't')
				out += words(w, p);
			else if (w.kind != 'w')
				for (uint32_t k = 0; k < w.count; ++k)
					out += (k ? " " : "") + value(w.kind, p + k * StatePiece::sizeOf(w.kind));
			out += '\n';
			at += size_t(StatePiece::sizeOf(w.kind)) * w.count;
		}
		return out;
	}
}
