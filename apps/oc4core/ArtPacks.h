#pragma once
// The art pack OpenCiv4 can lay over the game and any mod: Blue Marble 4.50 by ColdFever (Kai Fiebach),
// https://forums.civfanatics.com/threads/295876/. It holds only pictures and one model, two mouse
// cursors and the interface theme's file of fonts and colours, each in the place of one the game has (looked
// through file by file, 2026-12-23), so each part can be
// turned on and off while a game runs. The parts, by where their files are; what the player reads of
// them is in python/oc4options.py (_ART_PARTS), by the same names.

#include "core/AssetResolver.h"

#include <vector>

namespace oc4::host
{
	inline std::vector<ArtPart> blueMarbleParts()
	{
		return {
			{ "artGround", { "art/terrain/textures/", "art/terrain/water/", "art/terrain/features/floodplain/" } },
			{ "artRivers", { "art/terrain/routes/rivers/", "art/terrain/features/oasis/" } },
			{ "artDetails", { "art/shared/", "art/structures/", "art/terrain/resources/", "art/terrain/routes/railroads/" } },
			{ "artClouds", { "art/terrain/sky/" } },
			// (before the backgrounds, whose folder holds the leaders' buttons)
			{ "artLeaders", { "art/leaderheads/", "art/interface/buttons/" } },
			{ "artCursors", { "res/cursors/" } },
			{ "artTheme", { std::string(AssetResolver::kArtTheme) } },
			{ "artBackgrounds", { "art/interface/" } },
		};
	}
}
