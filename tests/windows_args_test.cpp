// An argument of a Windows command line stays one argument (apps/oc4core/WindowsArgs.h).

#include "WindowsArgs.h"

#include <cstdio>

using namespace oc4::host;

int main()
{
	int failures = 0;
	const auto check = [&](const char* what, bool right) {
		if (!right)
			std::printf("FAILED: %s\n", what), ++failures;
	};
	check("plain", quotedForWindows(L"a b") == L"\"a b\"");
	check("a quote inside", quotedForWindows(L"a\" --x \"b") == L"\"a\\\" --x \\\"b\"");
	check("a backslash at the end", quotedForWindows(L"C:\\dir\\") == L"\"C:\\dir\\\\\"");
	check("backslashes before a quote", quotedForWindows(L"a\\\\\"b") == L"\"a\\\\\\\\\\\"b\"");
	check("a path as ever", quotedForWindows(L"C:\\My Games\\x.sav") == L"\"C:\\My Games\\x.sav\"");
	if (failures)
		return 1;
	std::printf("arguments kept as one\n");
	return 0;
}
