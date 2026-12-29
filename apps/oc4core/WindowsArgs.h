#pragma once

// How one argument of a Windows command line is quoted, so that it stays one whatever it holds.

#include <string>
#include <string_view>

namespace oc4::host
{
	// As CommandLineToArgvW and the C runtime read it back (documented with CommandLineToArgvW: 2n
	// backslashes and a quote is n backslashes and the end, 2n+1 is n and a quote).
	inline std::wstring quotedForWindows(std::wstring_view arg)
	{
		std::wstring out = L"\"";
		size_t slashes = 0;
		for (const wchar_t c : arg)
		{
			if (c == L'\\')
				++slashes;
			else
			{
				if (c == L'"')
					out.append(slashes + 1, L'\\'); // (those before it once more, and one for the quote)
				slashes = 0;
			}
			out += c;
		}
		out.append(slashes, L'\\'); // (before the closing quote: doubled)
		return out + L'"';
	}
}
