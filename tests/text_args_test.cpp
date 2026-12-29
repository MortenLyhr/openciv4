// Checks the placeholders of the game's texts (apps/oc4core/Text.h): "%s1", "%d3_damage", and the
// same in square brackets, "%[s1_CivName]", as the original's own combat lines write them
// (TXT_KEY_COMBAT_MESSAGE_HIT and the others in Assets/XML/Text/CIV4GameText_Misc1.xml).

#include "Text.h"

#include <cstdio>
#include <string>

using namespace oc4::host;

namespace
{
	int failures = 0;

	void check(const std::wstring& got, const std::wstring& want, const char* what)
	{
		if (got != want)
		{
			std::printf("FAIL %s: got \"%ls\", want \"%ls\"\n", what, got.c_str(), want.c_str());
			++failures;
		}
	}
}

int main()
{
	TextManager t;
	t.add("TXT_KEY_COMBAT_MESSAGE_HIT", L"%[s1_CivName]'s %[s2_UnitName] is hit for %[d3_damage] (%[d4]/%[d5]HP)", L"", L"");
	t.add("TXT_KEY_PLAIN", L"%s1_CivName's %s2 is hit for %d3_damage (%d4/%d5HP)", L"", L"");
	t.add("TXT_KEY_LOOSE", L"100%[ and %[x1] stay, %[s1 too", L"", L"");
	const std::vector<TextManager::Arg> args = { std::wstring(L"Barbarian"), std::wstring(L"Archer"), 30LL, 70LL, 100LL };
	const std::wstring want = L"Barbarian's Archer is hit for 30 (70/100HP)";
	check(t.get(L"TXT_KEY_COMBAT_MESSAGE_HIT", args), want, "bracketed");
	check(t.get(L"TXT_KEY_PLAIN", args), want, "plain");
	check(t.get(L"TXT_KEY_LOOSE", { std::wstring(L"A") }), L"100%[ and %[x1] stay, %[s1 too", "not placeholders");
	if (failures == 0)
		std::printf("text_args: all passed\n");
	return failures == 0 ? 0 : 1;
}
