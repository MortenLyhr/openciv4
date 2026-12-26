#pragma once

// What the game core writes its state into when a StatePiece is made of it (it only writes).

#include "DataStream.h"
#include "StatePiece.h"

#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

#ifdef _MSC_VER
#include <intrin.h>
#define OC4_CALLER _ReturnAddress()
#elif defined(__EMSCRIPTEN__)
#define OC4_CALLER nullptr // (there it takes a whole stack trace, for each of thousands of values)
#else
#define OC4_CALLER __builtin_return_address(0)
#endif

namespace oc4::host
{
	class StateStream : public MemoryStream
	{
	public:
		StatePiece piece;

		unsigned int GetPosition() const override { return static_cast<unsigned int>(piece.bytes.size()); }

		unsigned int WriteString(const wchar*) override { return wide(OC4_CALLER); }
		unsigned int WriteString(const std::wstring&) override { return wide(OC4_CALLER); }
		unsigned int WriteString(const char* s) override { return text(s ? s : "", s ? std::strlen(s) : 0, OC4_CALLER); }
		unsigned int WriteString(const std::string& s) override { return text(s.data(), s.size(), OC4_CALLER); }
		unsigned int WriteString(int count, std::string values[]) override
		{
			for (int i = 0; i < count; ++i)
				text(values[i].data(), values[i].size(), OC4_CALLER);
			return 0;
		}
		unsigned int WriteString(int count, std::wstring[]) override
		{
			for (int i = 0; i < count; ++i)
				wide(OC4_CALLER);
			return 0;
		}

#define OC4_WRITES(type, kind)                                                                           \
	void Write(type value) override { put(kind, &value, 1, OC4_CALLER); }                                \
	void Write(int count, const type values[]) override { put(kind, values, count, OC4_CALLER); }
		OC4_WRITES(char, 'c')
		OC4_WRITES(byte, 'c')
		OC4_WRITES(bool, 'b')
		OC4_WRITES(short, 's')
		OC4_WRITES(unsigned short, 's')
		OC4_WRITES(int, 'i')
		OC4_WRITES(unsigned int, 'i')
		OC4_WRITES(long, 'i')
		OC4_WRITES(unsigned long, 'i')
		OC4_WRITES(float, 'f')
		OC4_WRITES(double, 'd')
#undef OC4_WRITES
		using FDataStreamBase::Write;

	private:
		unsigned int wide(const void* from)
		{
			piece.add('w', nullptr, 0, from);
			return 0;
		}
		unsigned int text(const char* s, size_t size, const void* from)
		{
			piece.add('t', s, uint32_t(size), from);
			return static_cast<unsigned int>(size);
		}
		template <class T>
		void put(char kind, const T* values, int count, const void* from)
		{
			if constexpr (std::is_same_v<T, long> || std::is_same_v<T, unsigned long>)
			{
				// (4 bytes, as in a save, whatever a long is here)
				std::vector<uint32_t> four(size_t(std::max(count, 0)));
				for (size_t i = 0; i < four.size(); ++i)
					four[i] = static_cast<uint32_t>(values[i]);
				piece.add(kind, four.data(), uint32_t(four.size()), from);
			}
			else
				piece.add(kind, values, uint32_t(std::max(count, 0)), from);
		}
	};
}
