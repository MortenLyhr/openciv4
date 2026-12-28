#pragma once

// Words from another computer on their way into a command line (a game that starts again takes
// the host's address as an argument): what an address may be, and how an argument is quoted.

#include <string>
#include <string_view>

namespace oc4::host
{
	// An address as a host may name one: a name or number with a port, or a link's URL. No space,
	// quote, line break or leading dash, which would make it more than one argument, or an option.
	inline bool plainAddress(std::string_view a)
	{
		if (a.empty() || a.size() > 300 || a.front() == '-')
			return false;
		for (const char c : a)
			if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || std::string_view(".:-_/[]%?=&~+@").find(c) != std::string_view::npos))
				return false;
		return true;
	}

	// A name as a server's lobby may give one for a game (a map script's, a size's): it becomes part
	// of a file's path, so no folder and no way out of one.
	inline bool plainName(std::string_view a)
	{
		if (a.empty() || a.size() > 100 || a.front() == '-' || a.front() == '.')
			return false;
		for (const char c : a)
			if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == ' ' || c == '-' || c == '+' || c == '.' || c == '\''))
				return false;
		return a.find("..") == a.npos;
	}

	// One argument of a Windows command line, as CommandLineToArgvW and the C runtime read it back
	// (documented with CommandLineToArgvW: 2n backslashes and a quote is n backslashes and the end,
	// 2n+1 is n and a quote): whatever the argument holds, it stays one.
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
