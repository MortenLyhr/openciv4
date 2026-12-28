#pragma once

// What a hidden game's referee and its players write to each other (Told.h, Asked.h), a value after the other.

#include "DataStream.h"

#include "CvGameCoreDLL.h"
#include "CvStructs.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <string>
#include <vector>

namespace oc4::host::wire
{
	using Bytes = std::vector<std::byte>;

	// A unit's IDInfo, made without IDInfo's constructor. The SDK has that inline, but on Windows MSVC may call the game core's
	// exported one instead, and a mod's core need not export it (AdvCiv's does not). Its two fields, in their order.
	inline IDInfo idInfo(int owner, int id)
	{
		struct Fields { PlayerTypes eOwner; int iID; };
		static_assert(sizeof(Fields) == sizeof(IDInfo));
		return std::bit_cast<IDInfo>(Fields{ PlayerTypes(owner), id });
	}

	struct Out
	{
		MemoryStream stream;
		explicit Out(uint8_t what) { stream.Write(what); }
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
			return idInfo(owner, number());
		}
	};
}
