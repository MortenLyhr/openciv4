// Checks words from another computer on their way into a command line (apps/oc4core/SafeWords.h).

#include "SafeWords.h"

#include <cstdio>

using namespace oc4::host;

int main()
{
	int failures = 0;
	const auto check = [&](const char* what, bool right) {
		if (!right)
			std::printf("FAILED: %s\n", what), ++failures;
	};
	check("a name and a port", plainAddress("games.example.com:2056"));
	check("a number", plainAddress("192.168.1.20:2056") && plainAddress("[fe80::1%25en0]:2056"));
	check("a link", plainAddress("wss://server.example/api/v1/games/12/link?seat=3&as=player"));
	check("none", !plainAddress(""));
	check("a quote", !plainAddress("host\" --python-home \"\\\\share\\x"));
	check("a space", !plainAddress("host --load x"));
	check("a line break", !plainAddress("host\n--load\nx") && !plainAddress("host\r"));
	check("an option", !plainAddress("--python-home"));
	check("too long", !plainAddress(std::string(301, 'a')));

	check("a map's name", plainName("Team_Battleground") && plainName("Inland_Sea") && plainName("Earth2") && plainName("Terra"));
	check("a path is no name", !plainName("../../Saves/x") && !plainName("a/b") && !plainName("a\\b") && !plainName("C:x") && !plainName("..") && !plainName("") && !plainName("--load"));

	check("plain", quotedForWindows(L"a b") == L"\"a b\"");
	check("a quote inside", quotedForWindows(L"a\" --x \"b") == L"\"a\\\" --x \\\"b\"");
	check("a backslash at the end", quotedForWindows(L"C:\\dir\\") == L"\"C:\\dir\\\\\"");
	check("backslashes before a quote", quotedForWindows(L"a\\\\\"b") == L"\"a\\\\\\\\\\\"b\"");
	check("a path as ever", quotedForWindows(L"C:\\My Games\\x.sav") == L"\"C:\\My Games\\x.sav\"");
	if (failures)
		return 1;
	std::printf("words kept as one\n");
	return 0;
}
