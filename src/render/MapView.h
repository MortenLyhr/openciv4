#pragma once

// Draws a game map from MapSnapshots: the terrain textured from the terrain art's blend
// atlases as the original engine does (at every point between four plot centres the
// terrains of those plots, lowest layer first, each from the atlas tile for the corners
// it covers), hills and peaks as height plus their overlay art, feature models (forests,
// jungles, ice) chosen by their neighbours, improvements, resources and roads (laid on
// the terrain, pieces by the neighbours they lead to), the cities' houses and the units,
// animated.

#include "render/MapSnapshot.h"
#include "render/Overlay.h"
#include "render/PlotGrid.h"
#include "render/Renderer.h"

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace oc4::render
{
	class MapView
	{
	public:
		struct Options
		{
			bool grid = false, borders = true, features = true, improvements = true, cities = true, units = true, banners = true;
			bool fog = false;  // as the active team sees the map
			bool flags = true; // the units' flags
			bool healthBars = true, frozen = false, effects = true; // (the game's graphic options: health under the flags, idle figures still, no particles)
			// A city's screen is up: as the original, no units (nor their flags and health) and no
			// city bars on the map; the cities, signs and plots stay.
			bool cityScreen = false;
			bool globeBuildings = true; // the cities' models in the globe view (Globe View Buildings Disabled: none)
			// The camera is in close over a battle (Combat Zoom): as the original, no unit's flag nor
			// health bar anywhere on the map until it backs out (seen in Wine; without Combat Zoom
			// only the fighters' plots lose theirs).
			bool battleZoom = false;
			// The main interface's action buttons: their top edge, in points from the screen's
			// bottom (0: none shown). A selected unit whose plot's centre is under it gets its
			// button's bubble over it, as the original's.
			float bottomPanel = 0;
			// The plots' yield symbols (the yield layer; on a city's screen, its plots' always).
			bool yields = false;
			// The cities whose bars glow: the selected ones, pulsing, and the one whose bar the mouse
			// is on, steady.
			std::vector<std::pair<int, int>> selectedBars;
			std::pair<int, int> hoveredBar{ -1, -1 };
		};

		MapView(Renderer& renderer, const AssetResolver& assets);
		~MapView();

		// Takes over a new state of the game; rebuilds what changed.
		void setMap(const MapSnapshot& snapshot);
		// The fog of war as it ends up, without its fade: for the first map of a game.
		void settleFog();
		bool empty() const;
		// These assets (keys) are other files now (the renderer has their textures already): the
		// ground, the sea and all that is made of their pictures, anew.
		void reloadArt(const std::vector<std::string>& keys);
		// The game is over (back to the main menu): no map until the next game's setMap, which
		// then builds everything anew; what was moving or burning on the old one is gone.
		void clear();
		const MapSnapshot& map() const;

		void update(float dt);
		// An effect set off (its NIF: particles, and what animates in it) at plot (x + fx, y + fy),
		// turned that many degrees and scaled, played rate times its own speed (the effect's
		// fUpdateRate): shown for its time, then its particles die out.
		void triggerEffect(const std::string& nif, int x, int y, float fx, float fy, float degrees, float scale, float rate = 1);
		// Between Renderer::beginFrame and endFrame.
		void draw();
		// The map again, between Renderer::beginInset and endInset (a screen's live picture of a
		// plot): the ground, what stands on it and the cities; as Wine's, no units (nor their
		// flags, health bars, rings), and no particles or bursts. What the main view keeps of its
		// last draw (the figures it hit tests, its effects) stays the main view's.
		void drawInset();
		// The cities' banners and the units' flags, after endFrame.
		void drawOverlay(Overlay& overlay);

		// The minimap's ground, between Renderer::beginInset (with that camera) and endInset: the
		// whole map from straight above, the land, the sea and its features, nothing hidden (the
		// owners' colours, the cities and what is not seen yet lie over it, minimap()). It changes
		// with its key. whole: not turned as the main interface's minimap is.
		void drawMinimapGround();
		// Draws the far picture of the ground again if it is seen and the map has changed (before
		// beginFrame, the globe flat: Renderer::setGlobe({})).
		void renderFarGround();
		Camera minimapCamera(bool whole) const;
		uint64_t minimapGroundKey(bool whole) const;

		// What lies over the minimap's ground at one pixel per plot, north up (BGRA8, the colours
		// times their alpha): owners, cities, black where not seen; `version` changes with it.
		const std::vector<uint8_t>& minimap(uint64_t& version) const;
		// The plots the minimap is moved by until the team's map is centred (MapSnapshot::minimapCentered):
		// its column x shows plot column x + first, its row y plot row y + second (around the map where it wraps).
		std::pair<int, int> minimapShift() const;
		// Until the team's map is centred (with the fog of war on): the plots it has seen, x0, y0, x1, y1
		// inclusive (on an axis the map wraps on, the whole map). The camera keeps near them rather than
		// on the map, so that where the map ends does not show.
		std::optional<std::array<int, 4>> seenBounds() const;
		// The same without the cities, the owners' colours over the terrain that strong (0: the
		// terrain alone), as the screens' own minimaps start from (the military advisor's).
		// unexplored: black with the fog of war on, unless it shows the whole map (a replay's).
		std::vector<uint8_t> territoryMinimap(float alpha, bool wholeMap = false) const;
		// Each terrain's colour there (BGRA8, the average of its plain tile), by terrain type.
		const std::vector<uint32_t>& terrainColors() const;

		Options options;

		// The debug mode's windows (CheatCode = chipotle: the Debug Menu and the Unit Debug Menu).
		struct Debug
		{
			// What the Debug Menu hides, on top of the options.
			bool hideTerrain = false, hideWater = false, hideCulture = false, hideFeatures = false, hideImprovements = false, hideCities = false,
				 hideUnits = false, hideFlags = false, hideBars = false, hideBillboards = false, hideEffects = false, hideSelection = false, hideRoutes = false, hideBonuses = false;
			bool frozen = false; // (Freeze Entities)
			float speed = 1;     // the engine's time: slow motion, paused (0)
		};
		Debug debug;
		// The clips of a unit's figure (its owner << 32 | its id; the figure's place in the formation),
		// in its KFM's order.
		struct DebugClip
		{
			std::string name; // the sequence's
			uint32_t code = 0;
			float length = 0;
			std::vector<std::pair<float, std::string>> textKeys;
		};
		std::vector<DebugClip> debugClips(uint64_t unit, int figure);
		// Plays a clip on it now, once or over and over; figure -1: on all of them, each begun
		// stagger (0 to 1) of its length after the one before.
		void debugPlay(uint64_t unit, int figure, uint32_t code, bool loop, float stagger);
		// How fast the unit's clips run (1: as they are); what was played on another unit ends.
		void debugRate(uint64_t unit, float rate);
		void debugStop();

		// World space: plot (x, y) spans [x, x + 1) * plotSize in X and Y, Z is up; with the Hex Map mod
		// the plots are hexagons. grid() knows where they lie either way (PlotGrid.h): use it for a
		// plot's centre, corners and neighbours and for plot units, not arithmetic with plotSize().
		PlotGrid grid() const;
		float plotSize() const;
		Vec3 worldSize() const;
		float groundHeight(float x, float y) const;
		// Where a point on a plot's side or corner (world x, y of the true grid) is drawn: the
		// culture borders and the grid run through these points. Hexagons: the sides bent a
		// little with the ground, and wholly along a river; squares: the point itself. For
		// marks that stand on the plots' sides.
		std::pair<float, float> sidePoint(float x, float y) const;
		std::optional<std::pair<int, int>> plotAt(Vec3 world) const;
		// The plot of the city whose bar (drawOverlay's last) is at the point, in the overlay's units.
		std::optional<std::pair<int, int>> cityBarAt(float x, float y) const;
		// The plot of the unit whose figure the ray from a to b meets first, as last drawn.
		std::optional<std::pair<int, int>> figureAt(Vec3 a, Vec3 b) const;

		// The plots the game colours in the circle style (PLOT_STYLE_CIRCLE), drawn on the ground
		// under the units from now on.
		struct GroundCircle
		{
			int x = 0, y = 0;
			Color color;
			float alpha = 1;
		};
		void setGroundCircles(std::vector<GroundCircle> circles);

		// Art that could not be loaded, once per asset.
		const std::vector<std::string>& problems() const;

		// The sounds the units' animations call for as they play (their clips' text keys:
		// an audio script's tag), where (plot units).
		void setSoundHandler(std::function<void(const std::string& tag, float x, float y)> handler);

	private:
		void drawScene(bool inset);

		struct Impl;
		std::unique_ptr<Impl> m;
	};
}
