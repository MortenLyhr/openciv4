#pragma once

// What the map view draws, as plain data: the host fills it from the game core (only
// through what the DLL exports) and the view never sees the game's classes. The art
// part changes with the game's content, the rest every turn.
//
// Plain C++20 with the standard library only: the host includes it with the SDK's
// headers and settings.

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace oc4::render
{
	struct Color
	{
		float r = 1, g = 1, b = 1;
	};

	// CvArtInfoTerrain. The blend texture is an atlas of square tiles, 4 per row: slot 1
	// is the top left one. A plot's corners are drawn from the tile chosen by the mask of
	// corners covered by this terrain (bit 0 top left, 1 top right, 2 bottom right, 3 bottom
	// left); mask 15 is the plain terrain.
	struct TerrainArt
	{
		std::string blend, grid, detail; // asset paths
		int layerOrder = 0;
		bool water = false;
		std::array<std::vector<std::pair<int, int>>, 16> slots; // per mask: (1-based slot, degrees clockwise)
	};

	// CvArtInfoFeature: per variety the model pieces by the mask of neighbours (DirectionTypes
	// bits) that have the same feature.
	struct FeatureArt
	{
		enum class Tiling : uint8_t
		{
			None, Trees, HalfTiling, PlotTiling
		};
		struct Piece
		{
			int connections = 0;
			std::vector<std::pair<std::string, int>> models; // (NIF path, RotationTypes)
		};
		Tiling tiling = Tiling::None;
		float scale = 1;
		std::vector<std::vector<Piece>> varieties;
	};

	// CvRouteModelInfo: a piece of a route for a plot whose neighbours in `connections`
	// (DirectionTypes bits) have routes, turned by one of `rotations` (degrees clockwise).
	struct RouteArt
	{
		int route = -1;
		std::string nif;
		int connections = 0;
		std::vector<int> rotations;
	};

	// CvRiverModelInfo: a piece of river at a plot corner whose edges in `connections`
	// (DirectionTypes bits of N, E, S, W) have river, turned by one of `rotations`. Deltas
	// end a river at the coast.
	struct RiverArt
	{
		enum class Delta : uint8_t
		{
			None, Straight, Clockwise, CounterClockwise
		};
		std::string nif;
		int connections = 0;
		Delta delta = Delta::None;
		std::vector<int> rotations;
		// The culture borders' tiles at this piece's corner (BorderFile): the line along its banks.
		std::string border;
	};

	// A model with its animations (CvArtInfoAsset and its scalable subclasses).
	struct ModelArt
	{
		std::string nif, kfm;
		float scale = 1;
		// Units: the blob shadow under a node (CvArtInfoUnit::getShadowNIF and the like).
		std::string shadow, shadowNode;
		float shadowScale = 1;
		bool ranged = false; // units: CvArtInfoUnit::getActAsRanged (their fortify is the ranged one)
		float battleDistance = 0.35f; // units: CvArtInfoUnit::getBattleDistance (how far back it shoots from)
		bool operator==(const ModelArt&) const = default;
	};

	// A piece the plot LSystem (CIV4PlotLSystem.xml) lays out on a plot: a model (into
	// MapSnapshot::models), or one node of it laid on the ground (a farm's crops), at an
	// offset from the plot's centre (plots), turned (radians, counterclockwise).
	struct PlotPiece
	{
		int model = -1;
		std::string node; // empty: the whole model, standing
		float x = 0, y = 0, yaw = 0, scale = 1;
		bool standing = false; // (a node: stands on the ground as a house, not laid on it as crops)
		float cut = 0; // trees within this many plots of it go (bCutTrees, fCenterCut); 0: none
		std::string contourNode;  // (szForceContourNode: the node of the piece drawn as contour geometry, unlit)
		bool partOfBonus = false; // (bIsPartOfBonus: it is the plot's resource, whose own model is then not drawn)
	};

	// A generic house of the city LSystem (CIV4CityLSystem.xml): one node of a NIF that
	// holds a set of them ("1x1_01"), covering width x height lots of the city's layout.
	struct CityHouseArt
	{
		std::string nif, node; // (no node: the whole model)
		int width = 1, height = 1;
	};

	// Walls built around a city (the LSystem's WallBuilder): posts, and wall pieces 1, 2 and
	// 4 posts' distances long ("%1" in the name is 01, 02, 04). No gate: the art defines have no
	// gate mask, and the original under Wine draws none in any era (#123).
	struct CityWallView
	{
		std::string post, wall;
	};

	// A building the city shows (CvCity::getVisibleBuildings) with the lots its art takes.
	struct CityBuildingView
	{
		int model = -1; // into MapSnapshot::models
		int width = 1, height = 1;
		bool water = false; // harbours, lighthouses and the like: on the shore, not on lots
		float scale = 1;    // the LSystem's for it
	};

	struct PlayerView
	{
		Color primary, secondary;
		std::string flagDecal;
		bool whiteFlag = false; // a full-colour flag instead of a two-colour alpha mask
		int flagModel = -1; // era's flag model and animation, into MapSnapshot::models
		bool alive = false;
		std::string name, civilization;
		int score = 0, cities = 0;
		bool barbarian = false;
	};

	struct PlotView
	{
		int16_t terrain = -1, feature = -1, owner = -1;
		int16_t improvement = -1, bonus = -1, route = -1; // (the resource as the active team knows it)
		uint8_t yields[3]{}; // food, production, commerce (YieldTypes) of a plot the active team has seen
		bool cityWorkable = false; // the selected city can work this plot
		bool cityDark = false; // darkened while a city's screen is up: not that city's land (CvPlot::updateFog)
		bool worked = false; // a citizen works it, as the active team sees (CvPlot::isVisibleWorked)
		uint8_t featureVariety = 0;
		bool water = false, hills = false, peak = false;
		bool revealed = true, visible = true; // to the active team
		bool riverSouth = false, riverEast = false; // a river along the plot's south / east edge
		int8_t riverSouthFlow = -1, riverEastFlow = -1; // where each flows to (CardinalDirectionTypes; -1 not known)
		uint8_t bonusState = 0; // the resource's look (CvPlot::getVisibleBonusState): 1 not improved, 2 improved, 3 improved and worked
		uint8_t improvementState = 0; // the improvement's (CvPlot::getVisibleImprovementState): 2 not worked, 3 worked (its KFM's NotWorked / On)
		int16_t layout = -1; // what the plot LSystem lays out on it instead of the improvement's art: into MapSnapshot::plotLayouts
	};

	struct UnitView
	{
		struct MoveStep
		{
			int x = 0, y = 0;
		};
		int id = -1; // the owner's unit id: the view follows a unit from plot to plot
		int x = 0, y = 0;
		int owner = -1;
		int shownOwner = -1; // whose it looks to the active team (getVisualOwner: a hidden nationality's, the barbarians')
		int direction = 4; // DirectionTypes the unit faces (south)
		std::vector<MoveStep> moveSteps; // the plots it walked through since the last snapshot, in order
		float moveSeconds = 0; // how long the walk through them takes (0: as long as their plots make it)
		std::vector<int> models; // one per figure of the formation still alive, into MapSnapshot::models
		int formation = 1;       // the formation's figures at full health
		// Where each of them stands (CIV4FormationInfos.xml: the formation for the unit's entity
		// event, its type and its number of figures): x to the right, y back, in half plots; the
		// way it faces (radians, pi: ahead). Empty: no formation fits.
		struct Spot
		{
			float x = 0, y = 0, facing = 3.14159265f;
		};
		std::vector<Spot> spots;
		std::optional<Spot> leaderSpot, towerSpot; // (with spots: the formation's general and siege tower)
		// More figures, into MapSnapshot::models (none: -1): the great general leading it (its era's
		// warlord: beside the formation, it strikes with it and falls with its last), and, an
		// attacker the game core gave a siege tower (walls, a city attack bonus), the tower before it.
		int leader = -1, siegeTower = -1;
		bool mech = false;       // a mechanized unit (CvUnitInfo::isMechUnit): lit by the mech units' light
		int count = 1;           // units on the plot
		// The plot's other units, under the shown one (the original draws only its centre unit):
		// they are on the plot when one of them is shown, not where they were last seen.
		struct Hidden
		{
			int owner = -1, id = -1;
			bool resting = false;
		};
		std::vector<Hidden> hidden;
		float health = 1;
		float healthBar = 0; // its health bar's length in the original's units (its strength now)
		std::string button; // the shown unit's button art (the unit layer's icons)
		bool selected = false;   // the player has selected units there
		bool enemy = false;      // an enemy in the active team's land (the red ring under it: the enemy glow)
		bool promotionReady = false; // enough experience and at least one promotion it can take
		// ... and how the head of them can move (the selection ring's dots): 2 it has not moved
		// yet, 1 it has but can go on, 0 it cannot; -1 another player's.
		int moves = -1;
		bool resting = false;    // fortified, asleep, on sentry or healing: it fortifies, then stays so
		int battle = -1;         // fighting: into MapSnapshot::battles
		bool attacking = false;  // ... as the attacker
		// Working (a worker building): the first of its animation categories (ANIMCAT_*_BEGIN:
		// irrigate 50, build 53, mine 56, chop 59, shovel 62, railroad 65; then the work, its
		// pause); -1 none.
		int work = -1;
		// A settler that founded a city (it is gone from the game): seconds since, as captured;
		// it plays its founding (ANIMCAT_FOUND) once.
		float founded = -1;
		// An action it shows (a mission's animation): how it acts (1 pillaging: its melee
		// strikes; 2 a ranged or an air strike, bombarding: its ranged strike; 3 captured: it
		// heals; 5 a plane intercepted on its way: it flies there and back, hit, and strikes nothing;
		// 6 a plane intercepting another: it flies out to meet it and back, dropping nothing;
		// 4 intercepting a plane from the ground: its anti-air strike, at the plane over the
		// plot it aims at), seconds since it began, as captured, how long it lasts, the plot it aims at
		// and the effect there (a CIV4EffectInfos type; none: empty).
		int action = -1;
		float actionSince = 0, actionLength = 0;
		int actionX = -1, actionY = -1;
		std::string actionEffect;
		bool air = false; // a plane: its missions are flown to their plot and back
		// How high it idles over its plot, world units (a plot is 180): a plane's GlobalDefines
		// AIR_IDLE_HEIGHT, unless its art acts as a land unit (bActAsLand: the tactical nuke stands
		// on the ground); 0 for the rest.
		float idleHeight = 0;
		bool sea = false; // a ship: in a battle both ships come alongside each other
		// The flag's medallions: one a unit seen on the plot (up to 7), its state as
		// Medallions.kfm's (1 can move, 2 cannot, 3 white: not selected, 4 moved, can go on).
		std::vector<uint8_t> medallions;
	};

	// A battle the game shows (its CvBattleDefinition): the game holds it for `slices` of its
	// updates, kBattleSliceSeconds each while it is on: setup (the attacker steps up), six a
	// round (both sides strike; those killed in it die), then its end. A slice is one of the
	// original's game updates, 4 a second (measured in Wine: 0.255 s; an axeman's two-round battle
	// of 20 slices lasts 5.1 s there).
	constexpr float kBattleSliceSeconds = 0.25f;
	constexpr int kBattleSetupSlices = 4, kBattleRoundSlices = 6;
	// The attackers run up at the start of the battle's setup (its first slices: CvUnit.cpp's
	// BATTLE_TURNS_SETUP), in 0.45 s, then wait for the first round; to fight hand to hand this far
	// across (in plots: a little short of the defenders' places, as the original's stop). Seen in
	// Wine, the films of backlog #133 (cb01, cb02, cb03, No Combat Zoom on): the attackers reach
	// their foes 0.4 to 0.5 s after they set off; they took the whole second of the setup here.
	constexpr float kBattleRunUp = 0.45f, kBattleCloseIn = 0.7f;
	struct BattleRoundView
	{
		bool ranged = false;
		int killed[2]{}, alive[2]{}; // attacker, defender: figures killed in it, alive after it
	};
	struct BattleView
	{
		uint64_t serial = 0;  // each battle its own
		float elapsed = 0;    // seconds since it began, when captured
		int slices = 0;
		int attackerX = 0, attackerY = 0, defenderX = 0, defenderY = 0;
		std::vector<BattleRoundView> rounds;
		// attacker, defender: its first strikes that hit (the game core counts a ranged unit's
		// only); the battle's first rounds are the one with more's alone.
		int firstStrikes[2]{};
		int collateral = 0; // the defender's plot's other units hit too (collateral damage): blasts there
		bool surrender = false; // the defender gives itself up (it cannot defend): no rounds, it surrenders and fades out
	};

	struct CityView
	{
		int x = 0, y = 0;
		int owner = -1;
		int population = 0;
		bool capital = false;
		std::string name;       // as the game's city bar shows it (with turns to grow)
		std::string production; // what it builds (turns), if the active player may see it: markup
		std::string productionArt; // the production symbol (getCityBillboardProductionIcon); the active team's cities only
		std::string icons;      // the line of icons over the bar (buildCityBillboardIconString): markup
		bool ownTeam = false;   // the active team's, or one its spies see: the bar shows what it builds
		float foodStored = -1, foodRate = 0, productionStored = -1, productionRate = 0; // bar fractions, -1: not shown
		// The game's colours of the population's circle and number (getCityBillboardSizeIconColors) and of the bars.
		Color sizeDot, sizeText, foodBar{ 0.35f, 0.85f, 0.25f }, productionBar{ 0.35f, 0.55f, 0.95f };
		// What the original lays out on the city's lots: its visible buildings, highest
		// priority first, and as many generic houses from its era's and style's set.
		std::vector<CityBuildingView> buildings;
		std::vector<CityWallView> walls;
		int generics = 0;
		int houseSet = -1; // into MapSnapshot::houseSets
		int paving = -1;   // into MapSnapshot::cityHouses: the paving of its lots in pairs (2x2), for its era
		// The effects the game core shows over it (CvCity::getVisibleEffects: an occupied city's
		// fire, an angry one's smoke, an unhealthy one's fumes, fireworks): CIV4EffectInfos types.
		std::vector<std::string> effects;
	};

	struct MapSnapshot
	{
		// Content (art); `artGeneration` changes when it does.
		uint64_t artGeneration = 0;
		int flagGlow = -1; // selected unit's flag highlight, into models
		// The medallions over a flag (Art/Units/Flag/Medallions.nif): one a unit on the plot, up to
		// 7, white, or for the selected units how they can move; into models.
		int flagMedallions = -1;
		struct { float x = -0.667f, y = 0; } flagOffset; // GlobalDefines, relative to half a plot
		// Each unit's figure's scale with the single unit graphics option on (GlobalDefines'
		// SINGLE_UNIT_GFX_EXTRA_SCALE), else 1.
		float singleUnitScale = 1;
		// CIV4DetailManager's FLAG_SCALE: camera distance, model scale multiplier.
		std::vector<std::pair<float, float>> flagScale{ { 700, 0.6f }, { 1500, 0.7f }, { 3000, 0.9f }, { 5000, 1.2f } };
		// CIV4DetailManager's UNIT_SCALE: camera distance, the units' figures' scale multiplier (they
		// grow as the camera moves away; GlobalDefines' ALLOW_UNIT_SCALE_ADJUST_ON_ZOOM).
		std::vector<std::pair<float, float>> unitScale{ { 700, 1.0f }, { 1500, 1.3f }, { 3000, 1.6f }, { 5000, 2.0f } };
		// A unit's health bar (CIV4DetailManager's UNIT_HEALTH_BILLBOARD_* by camera distance): its
		// scale (how thick it is), its height over the ground, and how far from the plot's middle
		// towards the camera it stands (less: behind it).
		std::vector<std::pair<float, float>> healthScale{ { 700, 3 }, { 2500, 2 } }, healthZ{ { 700, 80 }, { 5000, 70 } },
			healthRadius{ { 700, 0 }, { 2000, -60 }, { 5000, -80 } };
		std::vector<TerrainArt> terrains;  // by TerrainTypes
		int hillTerrain = -1, peakTerrain = -1; // graphical terrains drawn over hills and peaks
		std::vector<FeatureArt> features; // by FeatureTypes
		std::vector<int> improvements, bonuses; // by ImprovementTypes / BonusTypes: into models, -1 none
		std::vector<uint8_t> improvementsByRiver; // by ImprovementTypes: 1 for one that needs a river beside it (bRequiresRiverSide: the watermill), whose model stands at the river
		std::vector<std::string> bonusButtons;  // by BonusTypes: their button art (the resource layer's icons)
		std::array<std::vector<std::string>, 3> yieldIcons; // each yield's stack textures, by count minus one
		int maxYieldStack = 5;
		std::vector<RouteArt> routes;
		std::vector<RiverArt> rivers;
		std::vector<ModelArt> models;      // referenced by units, cities, improvements and bonuses
		// The effects models carry on their nodes (a camp's fire, a mine's smoke: CIV4AttachableInfos,
		// "ATTACH:<node>:<type>" in a NIF's user properties): by type, their NIF and scale.
		struct Attachable
		{
			std::string type, nif;
			float scale = 1;
			// (effects: one that flies, bIsProjectile, a KFM of its own: from where a clip sets it off
			// to what it aims at, fSpeed world units a second (a plot is 180), then its explosion)
			bool projectile = false;
			float speed = 0;
			// (effects: how much faster than its own time it plays, fUpdateRate)
			float rate = 1;
		};
		std::vector<Attachable> attachables;
		// The Great Wall (a building that is an area border obstacle) as the engine laid it when it
		// was built: lines along plot edges, by their corners (a plot's corner x, y is its
		// south-west one), a closed loop or pieces that end at the coast. Drawn with segments
		// (ART_GREAT_WALL_SEGMENT) and towers (ART_GREAT_WALL_POST) along them.
		struct WallChain
		{
			bool closed = false;
			std::vector<std::array<int, 2>> corners;
		};
		std::vector<WallChain> greatWall;
		Attachable greatWallSegment, greatWallPost;
		// Bridges where a route crosses a river between two plots (ROUTE_BRIDGE; RAILROAD_BRIDGE
		// where both have railroads, route type railroadRoute).
		Attachable routeBridge, railroadBridge;
		int railroadRoute = -1;
		// The effects (CIV4EffectInfos) the figures' animations set off by type ("Effect:<node>:<type>").
		std::vector<Attachable> effects;
		// The city layout: generic houses, the sets of them per era and art style (indices into
		// cityHouses), the layout's size in plots and its turn (CIV4DetailManager).
		std::vector<CityHouseArt> cityHouses;
		std::vector<std::vector<int>> houseSets;
		// What the plot LSystem lays out on plots (PlotView::layout): farms.
		std::vector<std::vector<PlotPiece>> plotLayouts;
		float cityLayoutSize = 0.72f, cityTwist = -0.7853982f;
		float cityTreeCut = 1.0f; // CITY_TREECUT_SCALE: the trees in a circle so many plots across round a city's middle go

		// The map. World units as the game's (PLOT_SIZE per plot); heights of hills and peaks
		// in plots (CvLandscapeInfo).
		int width = 0, height = 0;
		bool wrapX = false, wrapY = false;
		// The plots are hexagons (the Hex Map mod: GlobalDefinesAlt's HEX_MAP = 1), not squares: pointy-top,
		// one plot wide, odd rows half a plot east (core/HexGrid.h, render/PlotGrid.h).
		bool hex = false;
		// The team's map is centred (CvGame::shouldCenterMinimap: Calendar, Stonehenge). Until it is,
		// the minimap shows what the team has seen in its middle, at its own scale: it does not tell
		// how big the world is nor where in it the team is.
		bool minimapCentered = true;
		float plotSize = 120, hillScale = 0.13f, peakScale = 0.44f;
		// The water plane (CIV4WaterPlaneInfos): its texture, the texture's scale (texture units a
		// world unit) and scroll rates (texture units a frame, at 30 a second), its alpha over the sea floor.
		struct WaterPlane
		{
			std::string texture;
			float scale = 0.0020822511f, rateU = 0.000150003f, rateV = 0.000029169f, alpha = 0.5f;
		} water;
		// The camera (GlobalDefines, CAMERA_*): its field of view across the screen (FIELD_OF_VIEW,
		// which BUG's slider sets), its distances from the ground it looks at, and the pitches it
		// tilts between, in degrees below the horizon: the lower one at the closest zoom, the upper
		// one (straight down) from the smallest of the farthest zooms out.
		float cameraFov = 42, cameraMinDistance = 700, cameraStartDistance = 2200, cameraTopDistance = 7000, cameraCityDistance = 3500;
		// The globe view (CIV4DetailManager): DF_GLOBE_TERRAIN's last key, the camera distance past
		// which the globe view is up (the map's own ground gone); DF_GLOBE_MORPH's keys, from which
		// distance the flat map bends into the globe, all round at that share of the camera's
		// farthest distance ("%CAMERA_MAX_DISTANCE*0.97").
		// The far picture of the ground comes in from DF_GLOBE_TERRAIN's first key to its last.
		float farGroundFrom = 6000;
		float globeDistance = 6400, globeMorphFrom = 6400, globeMorphTo = 0.97f;
		// The world view's clouds (ART_GLOBEVIEW_CLOUDS's picture, GLOBE_SKY_HEIGHT over the ground) and
		// how strong they are by the camera's distance (DF_SKY).
		std::string cloudTexture;
		float cloudHeight = 65;
		// Round the globe: its ice cap (ART_GLOBEVIEW_WORLD_CAP), from the map's south and north edges to
		// the poles, GLOBE_CAP_RADIUS the model's radius at such an edge, GLOBE_CAP_BIAS how far out it is
		// moved; the night sky (ART_GLOBEVIEW_NIGHTSKY), GLOBE_NIGHTSKY_SCALE times its size.
		std::string capModel, nightSkyModel;
		std::string sunLight; // the light on the map's models (LIGHTING_SUNLIGHT's file)
		float capRadius = 83, capBias = 0, nightSkyScale = 4;
		std::vector<std::pair<float, float>> skyFade{ { 6000.0f, 0.0f }, { 6400.0f, 1.0f } };
		float cameraTravelDistance = 3000; // (CAMERA_MAX_TRAVEL_DISTANCE: farther, the camera jumps instead of gliding)
		float cameraLowerPitch = 28, cameraUpperPitch = 90;
		// How bright what the active team has seen but does not see now is, on the map and on the
		// minimap (GlobalDefines.xml's FOW_WAS_VISIBLE_COLOR, FOW_MINIMAP_WAS_VISIBLE_COLOR).
		float wasVisible = 0.43f, minimapWasVisible = 0.43f;
		std::vector<PlotView> plots; // x + y * width
		std::vector<PlayerView> players;
		std::vector<UnitView> units;
		// Units that walked into a stack since the last snapshot (not its shown unit): the original's
		// walk in over the shown unit and are gone when they are there. Drawn for their walk only (their
		// moveSteps), with no flag, ring or health bar.
		std::vector<UnitView> walkers;
		std::vector<BattleView> battles;
		std::vector<CityView> cities;
		int turn = 0;
		std::string date;

		const PlotView* plot(int x, int y) const
		{
			// (most are on the map: the divisions only for those that are not)
			if (wrapX && (x < 0 || x >= width))
				x = (x % width + width) % width;
			if (wrapY && (y < 0 || y >= height))
				y = (y % height + height) % height;
			if (x < 0 || y < 0 || x >= width || y >= height)
				return nullptr;
			return &plots[size_t(x) + size_t(y) * size_t(width)];
		}
	};
}
