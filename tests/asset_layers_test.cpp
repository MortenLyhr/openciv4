// Checks the order AssetResolver::listByLayer gives files across layers (src/core/AssetResolver.h):
// the lowest layer first, each layer's in key order, a file a higher layer replaces listed once,
// at its higher layer. Civ4 reads xml/text in this order and keeps a key's last text, so
// "civ4gametext_bts.xml" (BtS) must come after "civ4gametextinfos.xml" (the base game), though
// its name sorts first.

#include "core/AssetResolver.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using oc4::AssetResolver;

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

	void touch(const fs::path& p)
	{
		fs::create_directories(p.parent_path());
		std::ofstream(p) << "<x/>";
	}
}

int main()
{
	const fs::path root = fs::temp_directory_path() / "oc4_asset_layers_test";
	fs::remove_all(root);
	const fs::path mod = root / "Mod/Assets", bts = root / "Beyond the Sword/Assets", base = root / "Assets";
	touch(base / "XML/Text/CIV4GameTextInfos.xml");
	touch(base / "XML/Text/CIV4GameText_Help.xml");
	touch(bts / "XML/Text/CIV4GameText_BTS.xml");
	touch(bts / "XML/Text/CIV4GameText_Events_BTS.xml");
	touch(mod / "XML/Text/BUG_CIV4GameText.xml");
	touch(mod / "XML/Text/CIV4GameText_Events_BTS.xml"); // replaces BtS's file of that name

	AssetResolver assets;
	assets.addLayer(mod); // highest first, as forInstall adds them
	assets.addLayer(bts);
	assets.addLayer(base);

	std::vector<std::string> keys;
	std::vector<size_t> layers;
	for (const auto& loc : assets.listByLayer(".xml"))
	{
		keys.push_back(loc.key);
		layers.push_back(loc.layer);
	}
	const std::vector<std::string> want{
		"xml/text/civ4gametext_help.xml", "xml/text/civ4gametextinfos.xml", // the base game
		"xml/text/civ4gametext_bts.xml", // BtS
		"xml/text/bug_civ4gametext.xml", "xml/text/civ4gametext_events_bts.xml", // the mod
	};
	check(keys == want, "lowest layer first, each layer in key order");
	check(layers == std::vector<size_t>{ 2, 2, 1, 0, 0 }, "a file a higher layer replaces is listed once, at that layer");
	if (keys != want)
		for (const auto& k : keys)
			std::printf("  %s\n", k.c_str());

	// list() keeps its plain key order.
	std::vector<std::string> plain;
	for (const auto& loc : assets.list(".xml"))
		plain.push_back(loc.key);
	check(plain.size() == 5 && plain.front() == "xml/text/bug_civ4gametext.xml" && plain.back() == "xml/text/civ4gametextinfos.xml", "list() in key order");

	// An art pack over the mod: only pictures and models under Art/, only of its parts, only while on.
	touch(mod / "Art/Terrain/Water/water.dds");
	touch(base / "Art/Terrain/Sky/sky.dds");
	const fs::path pack = root / "Pack";
	for (const char* f : { "Art/Terrain/Water/Water.dds", "Art/Terrain/Sky/Sky.dds", "Art/Other/x.dds", "Art/Terrain/Water/a.py", "XML/Text/CIV4GameTextInfos.xml", "Python/a.dds" })
		touch(pack / "CustomAssets" / f);
	for (const char* f : { "CustomAssets/res/Cursors/Pointer.ani", "CustomAssets/res/Cursors/Pointer.dds", "CustomAssets/Resource/Themes/Civ4/Civ4Theme_Common.thm",
			 "Resource/Themes/Civ4/Civ4Theme_Common.thm", "Resource/Civ4.thm", "Assets/res/Cursors/Pointer.ani" })
		touch(pack / f);
	touch(base / "res/Cursors/Pointer.ani");
	AssetResolver over;
	for (const auto& layer : { mod, bts, base })
		over.addLayer(layer);
	over.addArtPack(pack, { { "water", { "art/terrain/water/" } }, { "sky", { "art/terrain/sky/" } }, { "none", { "art/none/" } }, { "bad", { "xml/", "python/", "resource/civ4.thm" } },
		{ "cursors", { "res/cursors/" } }, { "theme", { std::string(AssetResolver::kArtTheme) } } });
	const auto from = [&](const char* name) {
		const auto at = over.locate(name);
		return at && at->file.string().find("Pack") != std::string::npos;
	};
	check(over.artPartsThere() == (3 | 16 | 32) && over.artParts() == 0, "the parts it has files of, all off");
	check(!from("Art/Terrain/Water/water.dds") && over.locate("Art/Terrain/Water/water.dds"), "off: the mod's own");
	check(over.setArtParts(1) == std::vector<std::string>{ "art/terrain/water/water.dds" }, "turned on: what changed");
	check(from("art\\terrain\\water\\WATER.dds") && !from("Art/Terrain/Sky/sky.dds"), "one part on, over the mod's");
	check(over.setArtParts(1).empty(), "nothing changed");
	check(over.setArtParts(0xCF).size() == 1 && over.artParts() == 3 && from("Art/Terrain/Sky/sky.dds"), "both on; no parts it has not");
	check(!over.locate("Art/Terrain/Water/a.py") && !over.locate("Art/Other/x.dds") && !over.locate("Python/a.dds"), "nothing but its parts' pictures");
	check(!from("XML/Text/CIV4GameTextInfos.xml") && over.listByLayer(".xml").size() == 5, "no XML of it");
	check(!from("res/Cursors/Pointer.ani") && over.artTheme().empty(), "the game's cursor and theme while theirs are off");
	over.setArtParts(3 | 16 | 32);
	check(from("res\\Cursors\\pointer.ani") && !over.locate("res/Cursors/Pointer.dds"), "its cursors");
	check(over.artTheme() == pack / "Resource/Themes/Civ4/Civ4Theme_Common.thm" && !over.locate("Resource/Themes/Civ4/Civ4Theme_Common.thm"), "its theme, and as no asset");
	over.setArtParts(3);
	check(over.setArtParts(0).size() == 2 && !from("Art/Terrain/Water/water.dds"), "off again");

	fs::remove_all(root);
	if (failures == 0)
		std::printf("asset_layers: all checks passed\n");
	return failures == 0 ? 0 : 1;
}
