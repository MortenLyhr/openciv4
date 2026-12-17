// Checks where the game's fonts are looked for (Theme::fontFolders): the original ships Sylfaen in
// Resource/Civ4 (and Resource/Fonts, Assets/res/Fonts), and a game installed in a Wine prefix has
// the Windows fonts it ran with in drive_c/windows/Fonts. A fake install is laid out here.

#include "render/Font.h"
#include "render/TextLayout.h"
#include "render/Theme.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <vector>

using namespace oc4::render;
namespace fs = std::filesystem;

namespace
{
	int failures = 0;

	void check(bool ok, const char* what)
	{
		if (!ok)
		{
			std::printf("FAILED: %s\n", what);
			++failures;
		}
	}

	// The widths the original gives these texts (CyInterface.determineWidth, logged on Windows 11; Wine's differ): in
	// <font=1>, 2, 3, 4, 2b, 3b and 4b, Sylfaen at 12, 14, 16 and 22 px. Only where Sylfaen is: on
	// Windows, or in the folder named on the command line (the game's Resource/Civ4).
	void originalWidths(const char* folder)
	{
		static const struct
		{
			const wchar_t* text;
			int widths[7];
		} kLogged[] = {
			{ L"The Apostolic Palace", { 102, 118, 138, 193, 138, 158, 213 } },
			{ L"The United Nations", { 94, 112, 129, 180, 130, 147, 198 } },
			{ L"Diplomatic Victory", { 94, 106, 129, 176, 124, 147, 194 } },
			{ L"U.N. Secretary General", { 116, 133, 152, 213, 155, 174, 235 } },
			{ L"Roman Empire", { 73, 84, 98, 137, 96, 110, 149 } },
			{ L"MMMMMMMMMM", { 110, 130, 150, 200, 140, 160, 210 } },
			{ L"iiiiiiiiii", { 30, 30, 50, 60, 40, 60, 70 } },
		};
		static constexpr struct
		{
			float size;
			bool bold;
		} kFonts[] = { { 12, false }, { 14, false }, { 16, false }, { 22, false }, { 14, true }, { 16, true }, { 22, true } };
#ifndef _WIN32
		if (!folder)
		{
			std::printf("text widths: not checked (no folder with Sylfaen given)\n");
			return;
		}
#endif
		Fonts fonts;
		if (folder)
			fonts.addFolders({ folder });
		for (const auto& line : kLogged)
			for (size_t i = 0; i < std::size(kFonts); ++i)
			{
				const std::wstring text = line.text;
				const std::vector<TextSpan> spans{ { 0, text.size(), TextStyle{ kFonts[i].size, kFonts[i].bold } } };
				const float width = layOut(fonts, L"Sylfaen", text, spans, {}, 4096).width;
				if (width != float(line.widths[i]))
				{
					std::printf("FAILED: \"%ls\" at %g%s is %g wide, %d in the original\n", line.text, kFonts[i].size, kFonts[i].bold ? " bold" : "", width, line.widths[i]);
					++failures;
				}
			}

		// The "m" of "Amount" at 14 px, pixel by pixel as the original draws it (a picture of the Financial
		// Advisor's help on Windows 11): whole pixels for the stems, the curves smoothed.
		static constexpr uint8_t F = 255, kLetter[6][11] = {
			{ F, F, 151, 227, 227, 130, 151, 227, 227, 120, 0 },
			{ 0, F, 139, 0, 108, F, 139, 0, 108, 213, 0 },
			{ 0, F, 0, 0, 0, F, 0, 0, 0, F, 0 },
			{ 0, F, 0, 0, 0, F, 0, 0, 0, F, 0 },
			{ 0, F, 0, 0, 0, F, 0, 0, 0, F, 0 },
			{ F, F, F, 0, F, F, F, 0, F, F, F },
		};
		const Fonts::Glyph m = fonts.glyph(fonts.face(L"Sylfaen", false, false), U'm');
		const Fonts::Bitmap b = fonts.rasterize(m.face, m.index, 14, 0, true);
		int wrong = b.top == -6 ? 0 : 66;
		for (int y = 0; y < 6; ++y)
			for (int x = 0; x < 11; ++x)
			{
				const int column = x - b.left;
				const bool inside = column >= 0 && column < b.width && y < b.height;
				wrong += (inside ? b.alpha[size_t(y) * size_t(b.width) + size_t(column)] : 0) != kLetter[y][x];
			}
		if (wrong)
		{
			std::printf("FAILED: %d of 66 pixels of the \"m\" at 14 px differ from the original's\n", wrong);
			++failures;
		}
	}
}

int main(int argc, char** argv)
{
	const fs::path tmp = fs::temp_directory_path() / "oc4_game_fonts_test";
	fs::remove_all(tmp);
	const fs::path wineFonts = tmp / "drive_c" / "windows" / "Fonts";
	const fs::path civ4 = tmp / "drive_c" / "Program Files" / "Civ4";
	const fs::path bts = civ4 / "Beyond the Sword";
	for (const fs::path& p : { wineFonts, civ4 / "Assets" / "res" / "Fonts", civ4 / "Resource" / "Civ4", civ4 / "Resource" / "Fonts",
			 bts / "Assets", bts / "Resource" / "Themes" })
		fs::create_directories(p);

	Theme theme;
	theme.load({ bts / "Assets", civ4 / "Assets" }); // (no Civ4.thm: the folders are known all the same)
	const std::vector<fs::path> folders = theme.fontFolders();
	const auto at = [&](const fs::path& p) { return std::ranges::find(folders, p) - folders.begin(); };
	const long n = long(folders.size());
	check(n == 4, "four folders (the missing ones left out, the prefix's once)");
	check(at(civ4 / "Resource" / "Civ4") < n, "the theme's Resource/Civ4 (sylfaen*.ttf)");
	check(at(civ4 / "Resource" / "Fonts") < n, "Resource/Fonts");
	check(at(civ4 / "Assets" / "res" / "Fonts") < n, "Assets/res/Fonts");
	check(at(wineFonts) == n - 1, "the Wine prefix's windows/Fonts, last");

	// Not in a Wine prefix: only the game's own.
	fs::rename(tmp / "drive_c", tmp / "c");
	Theme plain;
	plain.load({ tmp / "c" / "Program Files" / "Civ4" / "Assets" });
	check(plain.fontFolders().size() == 3, "no prefix: the game's three folders");

	fs::remove_all(tmp);
	originalWidths(argc > 1 ? argv[1] : nullptr);
	if (failures == 0)
		std::printf("game fonts: ok\n");
	return failures == 0 ? 0 : 1;
}
