// The game font's icons (ButtonArt, "font:<code>"): one asked for before the game core's layout is
// known has no picture then, and has it once the layout is given. A game started from the menu
// measures such texts while it loads (BUG's scoreboard), and its icons stayed empty for good.
#include "render/ButtonArt.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace oc4;
using namespace oc4::render;

int main()
{
	const auto dir = std::filesystem::temp_directory_path() / ("oc4_font_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	std::filesystem::create_directories(dir / "res" / "fonts");
	// A font made up here: a row of letters 1 high, a magenta line, a row of two icons 2 x 3 with a
	// magenta column between them, the first red, the second green (BGRA, top row first).
	constexpr int w = 5, h = 5;
	std::vector<unsigned char> tga = { 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, w, 0, h, 0, 32, 0x28 };
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x)
		{
			const bool marker = y == 1 || (y > 1 && x == 2);
			if (marker)
				tga.insert(tga.end(), { 255, 0, 255, 255 });
			else if (y == 0)
				tga.insert(tga.end(), { 255, 255, 255, 255 });
			else if (x < 2)
				tga.insert(tga.end(), { 0, 0, 255, 255 });
			else
				tga.insert(tga.end(), { 0, 255, 0, 255 });
		}
	for (const char* name : { "gamefont.tga", "gamefont_75.tga" })
	{
		std::ofstream file(dir / "res" / "fonts" / name, std::ios::binary);
		file.write(reinterpret_cast<const char*>(tga.data()), std::streamsize(tga.size()));
	}
	{
		std::ofstream file(dir / "button.tga", std::ios::binary);
		file.write(reinterpret_cast<const char*>(tga.data()), std::streamsize(tga.size()));
	}
	int failures = 0;
	const auto check = [&](bool ok, const char* what) {
		if (!ok)
		{
			std::printf("FAILED: %s\n", what);
			++failures;
		}
	};
	{
		AssetResolver assets;
		assets.addLayer(dir);
		ButtonArt art(assets);
		check(!art.icon("font:8483") && !art.icon("font75:8484"), "no icon before the layout is known");
		const auto* button = art.icon("button.tga");
		const uint64_t buttonKey = button ? button->key : 0;
		check(buttonKey != 0, "an ordinary picture needs no layout");

		const std::vector<ButtonArt::FontGroup> layout = { { { 8483, 8484 }, 1 } };
		art.setFontLayout(layout);
		const auto* red = art.icon("font:8483");
		const auto* green = art.icon("font75:8484");
		check(red && red->width == 2 && red->height == 3 && red->bgra[2] == 255 && red->bgra[1] == 0, "the first icon, asked for before the layout, is there after it");
		check(green && green->width == 2 && green->height == 3 && green->bgra[1] == 255 && green->bgra[2] == 0, "the small font's second icon too");
		check(art.icon("button.tga") && art.icon("button.tga")->key == buttonKey, "an ordinary picture is kept");

		// (the next game in the same window: the same layout)
		const uint64_t redKey = red ? red->key : 0;
		art.setFontLayout(layout);
		check(art.icon("font:8483") && art.icon("font:8483")->key == redKey, "the same layout again keeps the icons");
		art.setFontLayout({ { { 8484 }, 1 } });
		check(art.icon("font:8484") && art.icon("font:8484")->bgra[1] == 255, "another layout");
	}
	std::filesystem::remove_all(dir);
	if (!failures)
		std::puts("font_icons_test: all passed");
	return failures ? 1 : 0;
}
