#pragma once
// The start of OpenCiv4's own autosave names: AutoSave_<civilization>_<game>, so that each game
// keeps its own files (Documents\My Games\openciv4\Saves\auto).
//
// The civilization is the active player's short name as the game shows it
// (CvPlayer::getCivilizationShortDescription: the init core's name, else the civilization's own).
// The init core's name alone is empty for most games, and the init core's map seed is not in a
// save (CvInitCore::read/write), so after a load both were empty and every game shared
// AutoSave__00000000_<n>.
//
// The game is told apart by what a save keeps and nothing changes once the game has begun: the map's
// size and each player's civilization, leader and starting plot (CvPlayer::read/write,
// m_iStartingX/Y). The SDK sets starting plots only while it sets a game up (CvGame::assignStartingPlots,
// normalizeStartingPlotLocations); players made later (a colony) have none and are left out. A human's
// starting plot is left out too: BUG's BetterStart moves it on the first turn (BetterStart.py,
// setStartingPlot). The map's plot types were used before and were not enough: the World Builder
// changes them in a game, and so does BetterStart (seen in a game of 2026-12-09, six names in 145 turns).

#include "CvGameCoreDLL.h"
#include "CvGameAI.h"
#include "CvGlobals.h"
#include "CvMap.h"
#include "CvPlayerAI.h"
#include "CvPlot.h"

#include <cstdint>
#include <cwctype>
#include <format>
#include <string>

namespace oc4::host
{
	// FNV-1a over the map's size and its players' civilizations, leaders and starting plots.
	inline std::uint32_t gameHash(const CvMap& map)
	{
		std::uint32_t h = 2166136261u;
		const auto add = [&h](int v) {
			for (int i = 0; i < 4; ++i)
			{
				h ^= std::uint32_t(v >> (8 * i)) & 0xFFu;
				h *= 16777619u;
			}
		};
		add(map.getGridWidth());
		add(map.getGridHeight());
		// (exported calls only: the Windows game core exports nothing else)
		for (int p = 0; p < MAX_PLAYERS; ++p)
		{
			const CvPlayerAI& player = CvPlayerAI::getPlayerNonInl(PlayerTypes(p));
			const CvPlot* start = player.getStartingPlot();
			if (start == nullptr)
				continue;
			add(p);
			add(int(player.getCivilizationType()));
			add(int(player.getLeaderType()));
			if (!player.isHuman())
			{
				add(start->getX());
				add(start->getY());
			}
		}
		return h;
	}

	// AutoSave_<civilization>_<game>, the civilization's name with anything but letters and digits as _.
	inline std::wstring autoSaveStem(const CvGame& game)
	{
		std::wstring civ;
		if (const PlayerTypes active = game.getActivePlayer(); active != NO_PLAYER)
			for (const wchar_t* c = CvPlayerAI::getPlayerNonInl(active).getCivilizationShortDescription(); c && *c; ++c)
				civ += std::iswalnum(*c) ? *c : L'_';
		return std::format(L"AutoSave_{}_{:08X}", civ, gameHash(GC.getMap()));
	}
}
