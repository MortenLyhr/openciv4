#include "render/MapWindow.h"
#include "render/FrameStats.h"
#include "render/GlobeBend.h"
#include "render/UiScale.h"
#include "render/WasdPan.h"
#include "render/EdgeScroll.h"
#include "render/DoubleClick.h"
#include "render/PadMap.h"

#include "render/Leaderhead.h"
#include "render/ModelView.h"
#include "render/MapView.h"
#include "render/Overlay.h"
#include "render/PngWriter.h"
#include "render/ButtonArt.h"
#include "render/PopupPanel.h"
#include "render/UiLayer.h"
#include "render/Renderer.h"
#include "render/Cursor.h"
#include "render/Input.h"
#include "render/KeyMap.h"
#include "media/Movie.h"

#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_misc.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_video.h>

#include <windows.h>

#include <DirectXMath.h>

#include <algorithm>
#include <atomic>
#include <thread>
#include <mutex>
#include <set>
#include <tuple>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <unordered_map>
#include <format>
#include <map>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <utility>

using namespace DirectX;

namespace oc4::render
{
	namespace
	{
		std::wstring widen(std::string_view s)
		{
			if (s.empty())
				return {};
			const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
			std::wstring w(size_t(n), L'\0');
			MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
			return w;
		}
	}

	struct MapWindow::Impl
	{
		Impl(const AssetResolver& assets, uint32_t width, uint32_t height, bool offscreen)
			: art(assets), popup(art, theme), ui(art, theme), resolver(assets)
		{
			if (!offscreen)
			{
				// (the executable's first icon resource; as the game, scaled by the system on screens of more than 96 dpi)
				SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON, "1");
				SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON_SMALL, "1");
				SDL_SetHint("SDL_WINDOWS_DPI_AWARENESS", "unaware"); // (a hint SDL reads but does not declare)
				if (!SDL_Init(SDL_INIT_VIDEO))
					throw std::runtime_error(std::string("cannot start SDL: ") + SDL_GetError());
				// (gamepads, PadMap.h: the game plays without one)
				if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
					std::fprintf(stderr, "[input] no gamepads: %s\n", SDL_GetError());
				window = SDL_CreateWindow("openciv4", int(width), int(height), SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
				if (!window)
					throw std::runtime_error(std::string("cannot create the map window: ") + SDL_GetError());
				int w = 0, h = 0;
				SDL_GetWindowSizeInPixels(window, &w, &h);
				width = uint32_t(w), height = uint32_t(h);
				SDL_StartTextInput(window);
			}
			renderer = std::make_unique<Renderer>(window, width, height);
			view = std::make_unique<MapView>(*renderer, assets);
			overlay = std::make_unique<Overlay>(*renderer);
			updateUiScale();
			overlay->setArt(&art);
			// The game's interface theme: the screens' and the popups' look, the text's face (the
			// game's own Sylfaen, from its folders or Wine's, where the system lacks it).
			readTheme();
			overlay->addFontFolders(theme.fontFolders());
			camera.yaw = yaw;
			if (window)
				SDL_ShowWindow(window);
		}

		void readTheme()
		{
			themeFile = resolver.artTheme();
			if (!theme.load(resolver.layerRoots(), themeFile))
				return;
			std::array<float, 5> sizes{};
			for (int i = 0; i < 5; ++i)
				sizes[size_t(i)] = theme.font(i).size;
			overlay->setFonts(theme.font(2).family, sizes);
			overlay->setMapFont(theme.commonRead() ? L"Sylfaen" : L"");
		}

		~Impl()
		{
			for (auto& [file, c] : cursors)
				SDL_DestroyCursor(c);
		}

		// Members go in the reverse of their order here: all that holds pictures on the GPU, then
		// the renderer that made them, then the window it draws on. So the window stays first, the
		// renderer second, and nothing is released by hand.
		SDL_Window* window = nullptr;
		struct CloseWindow
		{
			SDL_Window*& window;
			~CloseWindow()
			{
				if (!window)
					return;
				SDL_DestroyWindow(window);
				SDL_QuitSubSystem(SDL_INIT_VIDEO);
			}
		} closeWindow{ window };
		std::unique_ptr<Renderer> renderer;
		std::unique_ptr<MapView> view;
		std::unique_ptr<Overlay> overlay;
		Camera camera;
		float tilt = 0; // the user's change of the zoom-dependent pitch
		float yaw = -std::numbers::pi_v<float> / 2; // the user's turn (Q/E, the middle button): from the south, looking north
		// The game's turn and tilt of the view, in radians (CyCamera's base turn: Ctrl+Left/Right;
		// its base pitch; 1 for Alt+F's satellite view), and where the camera is on its way to
		// them (as the original, the rest left shrinks by e^-5.2 a second: a quarter in 0.26 s).
		float baseTurn = 0, basePitch = 0, satellite = 0;
		float baseTurnShown = 0, basePitchShown = 0, satelliteShown = 0;
		float zoomTo = 0; // the distance a zoom glides to (0: none)
		// Where on the screen (0 bottom, 1 top) what the camera looks at is drawn: on the map, the
		// original's CyCamera().GetDefaultViewPortCenter() (0.5, 0.569), clear of the interface along
		// the bottom; on the city screen lower, at 0.534 (the original's city screen, measured in
		// Wine: the city's plot 419 px from the top at 1600x900 and 467 at 1280x1000, the camera
		// straight above it at CAMERA_CITY_ZOOM_IN_DISTANCE, while GetDefaultViewPortCenter still
		// says 0.569), which keeps the fat cross's top row clear of the city screen's top panel.
		static constexpr float kMapCentre = 0.569f, kCityCentre = 0.534f;
		// A plot's picture on a screen (UiItem::Plot): seen from the south, about 40 degrees above the
		// ground, from twice the script's distance in plots (the engine's units / 180), as matched
		// by eye against Wine's pictures of BUG's Info screen at distances 200, 275 and 350 (a river,
		// the roads and a town beside the capital in the same places). Wine's camera stays still.
		static constexpr float kInsetYaw = -1.57079633f, kInsetPitch = 0.698132f, kInsetDistanceScale = 2.0f;
		// On the map the original draws it higher while the camera is tilted, measured in Wine
		// (backlog #9). First TestMap's plot 116,77 filled with CyEngine().addColoredPlotAlt at
		// zooms 0 to 0.4, its edges fitted with the logged camera (GetCurrentPosition and the
		// target, a 42 degree diagonal field of view; within 3 px): 0.613 of the way up at 932
		// units from the target (zoom 0.1), 0.628 at 1584 (0.2), 0.627 at the start distance 2216,
		// 0.622 at 2673 (0.3), 0.613 at 3382 (0.35), 0.600 at 4200 (0.4), and
		// GetDefaultViewPortCenter's 0.569 straight down (from 0.86 x CAMERA_SMALLEST_MAX_DISTANCE,
		// 6020; zoom 0.6, the coast seen there). Then the land plot 116,74 at zooms 0.1 to 0.45,
		// each with and without the plot grid, the grid's rows against ours: ours sat 4-6 px high
		// between 0.2 and 0.35 with those numbers (that plot was water, its target 14.5 units under
		// the land), so these were 0.005 lower there; since the camera aims at the plot's surface
		// (targetHeight), 0.0025-0.004 lower (0.624 at 1584 and 2216, 0.6195, 0.609), which puts the rows within
		// 1-3 px at every zoom. About 0.60 at 715 (zoom 0, the plot partly off
		// the screen). Linear between them.
		static float mapCentre(float distance)
		{
			static constexpr std::array<std::array<float, 2>, 8> kAt{ { { 715, 0.600f }, { 932, 0.613f }, { 1584, 0.624f }, { 2216, 0.624f },
				{ 2673, 0.6195f }, { 3382, 0.609f }, { 4200, 0.598f }, { 6020, kMapCentre } } };
			if (distance <= kAt.front()[0])
				return kAt.front()[1];
			for (size_t i = 1; i < kAt.size(); ++i)
				if (distance <= kAt[i][0])
					return kAt[i - 1][1] + (kAt[i][1] - kAt[i - 1][1]) * (distance - kAt[i - 1][0]) / (kAt[i][0] - kAt[i - 1][0]);
			return kAt.back()[1];
		}
		struct View
		{
			Vec3 target;
			float distance = 0, pitch = 0, yaw = 0, tilt = 0;
			float turn = 0; // (the turn drawn on top of yaw: the zoom's and the game's)
			float centre = kMapCentre; // where on the screen the target is drawn (Camera::centreUp)
			float cityFov = 0; // (0 the map's field of view, 1 the city screen's: fitFov)
		};
		// A flight of the camera from one view to another (into the city screen and out again).
		struct Glide
		{
			View from, to;
			float t = 0, seconds = 0;
		};
		std::optional<Glide> glide;
		float cityFov = 0; // View::cityFov, now
		// Where the game told the camera to look (the next unit, a city, a click on the map), as the
		// original's: from where it is, the rest of the way shrinking by e^-6 a second (most of
		// it in the first half second, no easing in), or at once from farther than
		// CAMERA_MAX_TRAVEL_DISTANCE. Moved by hand meanwhile (a drag, the keys, the minimap), it
		// stays there.
		std::optional<Vec3> travelTo;
		Vec3 travelAt; // (where the travel left the camera last frame)
		bool cityView = false;      // straight down at a city (its screen is up)
		std::optional<View> beforeCity; // where the camera was when the city screen came up
		bool battleView = false;          // close in on a battle (Combat Zoom)
		std::optional<View> beforeBattle; // the distance and turn to go back to after it
		// (a battle looked at from where the camera was, without Combat Zoom: where it was, to go back
		// to at the battle's end; any other look somewhere forgets it)
		std::optional<Vec3> beforeBattlePan;
		bool open = true, running = false, turnRequest = false, framed = false;
		std::string status, title;
		int mouseX = -1, mouseY = -1; // (in the interface's units, as the screens are)
		int uiPercent = 0; // (0: the window's density)
		bool showFrameRate = false; // (Ctrl+Shift+F)
		bool uiTakesKeys = false;   // a menu or a screen over the map has the arrows (after Tab)
		bool uiTextFocus = false;   // an edit box of the screens has the keys
		std::wstring uiTyped;       // what was typed into it since takeUiTyped
		bool helpHidden = false;    // the interface is put away, the plot's help with it
		bool talking = false;       // a talk with a leader is up: the keys are its, not the map's
		bool uiMapBehind = true;    // (no map behind it, the main menu: the arrows are its at once)
		bool wasdPan = false;       // W A S D pan the map too (Ctrl+Shift+W, WasdPan.h)
		std::optional<bool> wasdToggled; // (Ctrl+Shift+W since asked: the profile's to keep)
		std::chrono::steady_clock::time_point wasdNoteUntil{}; // (the toggle's note shown till then)
		bool autoEndTurn = false;   // idle turns end by themselves (Ctrl+Shift+E)
		std::optional<bool> autoEndTurnToggled;
		std::chrono::steady_clock::time_point autoEndTurnNoteUntil{};
		unsigned inputs = 0;        // the player's keys and clicks
		// The gamepad (PadMap.h): its sticks and triggers as the events left them, the pointer it moves
		// (mouseX and mouseY, kept finer here), drawn once it has been used and until the mouse or a touch is.
		int padAxis[SDL_GAMEPAD_AXIS_COUNT] = {};
		float padX = 0, padY = 0;
		bool padPointer = false;
		PadDevice padDevice;            // (the mouse's cursor is hidden while the gamepad is the one in use)
		bool mouseCursorShown = true;
		bool padLeftDown = false, padRightDown = false; // (the button presses passed on as the mouse's)
		std::optional<NavDirection> padDirection;       // the D-pad's direction held, and for how long
		float padDirectionHeld = 0, padScroll = 0;
		PadMode padMode = PadMode::Pointer;
		std::chrono::steady_clock::time_point padModeNoteUntil{};
		PadFlick padUnitFlick, padTileFlick; // the sticks' flicks: the unit moved, the map stepped
		bool padStickDown[2] = {}, padStickCombo = false; // (the sticks pressed: both together change padMode)
		int padMenuAt = -1; // the advisors' list: the row chosen; below 0 not up
		int padMenu = 0;    // (which of kPadMenus)
		int padPlotX = -1, padPlotY = -1; // PadMode::Cursor: the plot the cursor is on
		float padBHeld = -1; // B down without a pointer: for how long; below 0 not (or already the right button)
		std::optional<PadMode> padLastBare; // (the way without a pointer last played: the right stick pressed goes back to it)
		FrameStats frameStats;
		std::chrono::steady_clock::time_point lastFrame{};
		bool panning = false, orbiting = false, minimapDrag = false;
		bool leftDragPan = false; // the left button alone drags the map while playing too (an option)
		bool mapHeld = false;     // a button went down on the map and is held
		bool bothPan = false, bothLast = false; // both buttons drag it; one of them let go, the other still held
		bool playing = false;
		std::filesystem::path screenshotFolder;
		std::vector<MapWindow::PlotClick> clicks;
		std::vector<MapWindow::KeyPress> keys;
		std::vector<MapWindow::ActionButton> actions;
		std::vector<std::array<float, 4>> actionRects; // where each was drawn
		std::optional<int> actionClick;
		std::function<std::string(int)> actionHelp;
		int helpAction = -2;
		std::wstring actionHelpText;
		bool downOnActions = false;
		std::wstring info;
		std::vector<std::pair<std::wstring, Color>> messages; // (newest first)
		MapWindow::ScreenMinimap screenMinimap;
		MapWindow::Layers layers, layersApplied;
		MapWindow::PlotMarks plotMarks;
		std::array<std::wstring, 3> yieldSymbols;
		bool pathing = false;     // the right button held while playing: the way to the plot under the mouse
		bool pathCancelled = false; // ... let go of with Esc: the button's release is no order
		bool goingTo = false;     // the go-to mode (G) while playing: the same, without the button
		MapWindow::PathView path; // that way, as the host found it
		std::vector<uint8_t> screenPixels;
		std::pair<uint64_t, uint64_t> screenPixelsFor{ ~0ull, ~0ull };
		int downX = 0, downY = 0;
		bool downLeft = false;
		int buttonClicks = 1; // the mouse button's clicks in a row (2: a double click)
		DoubleClick doubleClick; // (counts the left button's presses: DoubleClick.h)
		std::optional<MapWindow::PlotClick> firstClick; // the map click a double click's second click is on
		std::function<std::string(int, int, bool)> plotHelp;
		std::vector<std::pair<int, int>> selectedCities; // (their bars glow)
		ButtonArt art;
		Theme theme;
		std::filesystem::path themeFile; // (the art pack's fonts and colours it was read with)
		PopupPanel popup;
		std::function<std::string(int)> popupHelp;
		bool busy = false; // the game runs on another thread: nothing asked of it
		bool edgeScroll = false;
		int maxFrameRate = 0; // (0: no cap)
		std::chrono::steady_clock::time_point nextFrame{};
		std::function<bool(int, int, int)> uiWheel; // the screens' (a table or list scrolled)
		bool downOnPopup = false;
		UiLayer ui;
		const AssetResolver& resolver;
		// The leaders' heads the screens show, by the art's NIF: the gesture they last did (its
		// count), the attitude they were given, their picture this frame.
		struct Head
		{
			std::unique_ptr<Leaderhead> head;
			int serial = 0, attitude = -1;
			const GpuImage* bitmap = nullptr;
			bool used = false;
		};
		std::map<std::string, Head> heads;
		// The models the screens show on their own, by art and how they are turned.
		struct Shown
		{
			std::shared_ptr<GpuImage> decal; // (a flag's cloth: outlives its view)
			std::unique_ptr<ModelView> view;
			const GpuImage* bitmap = nullptr;
			bool used = false;
		};
		std::map<std::string, Shown> models;
		// The movies the screens play, by file: from when, its sound's voice, whether it ended.
		struct Playing
		{
			std::unique_ptr<media::Movie> movie;
			std::optional<std::chrono::steady_clock::time_point> start;
			uint64_t voice = 0;
			bool used = false, done = false;
		};
		std::map<std::string, Playing> movies;
		std::function<uint64_t(std::shared_ptr<const audio::Pcm>)> playMovieSound;
		std::function<void(uint64_t)> stopMovieSound;
		std::vector<std::string> moviesDone;
		bool lowMovieQuality = false; // (Movie Quality low: the map is not drawn while a movie plays)
		// A screen's live picture of a plot (UiItem::Plot, BUG's Info screen's top cities): the
		// map drawn again into a target of its own each frame, from a camera on that plot.
		struct Inset
		{
			OffscreenTarget target;
			bool used = false, drawn = false;
		};
		std::map<std::string, Inset> insets;
		static std::string insetKey(const UiItem& it)
		{
			return std::format("{},{},{},{}|{},{}|{}", it.x0, it.y0, it.x1, it.y1, it.plotX, it.plotY, it.plotDistance);
		}

		static std::string modelKey(const UiItem& it)
		{
			if (it.kind == UiItem::Kind::Flag)
				return std::format("flag|{}|{}|{}|{},{},{}|{},{},{}", it.flagNif, it.flagKfm, it.texture, it.color.r, it.color.g, it.color.b,
					it.flagSecondary.r, it.flagSecondary.g, it.flagSecondary.b);
			return std::format("{}|{}|{}|{}|{}|{}|{}|{}|{}|{},{},{}", it.modelClip, it.modelScene, it.texture, it.texture2, it.modelTilt, it.modelTurn, it.modelScale, it.modelAnimated, it.modelLayers,
				it.modelColor[0], it.modelColor[1], it.modelColor[2]);
		}
		std::vector<MapWindow::UiClick> uiClicks;
		bool downOnUi = false;
		bool sliderDrag = false; // (the left button held on a slider: it follows the mouse)
		std::mutex folderMutex; // (the folder dialog answers on a thread of its own)
		std::optional<std::string> chosenFolder;
		std::pair<int, int> helpPlot{ -1, -1 };
		bool helpBar = false; // (plotHelpText is of a city's bar, not of its plot)
		bool helpCombat = false; // (plotHelpText was asked with the right button held: the odds of an attack there)
		std::wstring plotHelpText;
		// (the help of plots the mouse rested on: while the others move it cannot be asked for,
		// and the last one asked stands in, until it can)
		std::map<std::pair<int, int>, std::wstring> plotHelpSeen;
		std::filesystem::path cursorFile;           // (the game's cursor now)
		std::map<std::filesystem::path, SDL_Cursor*> cursors;
		double helpAsked = 0; // (when the help shown was asked for)
		bool fullscreen = false;
		// (the camera's distance and tilt before F11 took it out to the globe; 0: none kept)
		float globeFromDistance = 0, globeFromTilt = 0;
		float zoomEase = 0.195f; // the time constant of the zoom's glide (seconds)
		double clock = 0;
		float minimapRect[4]{}; // where the minimap was drawn (x0, y0, x1, y1)
		Vec3 anchor;
		int lastX = 0, lastY = 0;
		bool worldBuilder = false;
		// The fog of war: the player's (on in a game, V toggles it), shown unless the WorldBuilder
		// is up or the game's engine mode has none (debug mode: CvGame::toggleDebugMode's
		// FOGOFWARMODE_OFF).
		bool fogWanted = false;
		bool fogOff = false;
		void updateFog() { view->options.fog = fogWanted && !worldBuilder && !fogOff; }

		float plot() const { return view->plotSize(); }
		// Where the plots lie (squares, or the Hex Map mod's hexagons): a plot's centre in the world.
		PlotGrid grid() const { return view->grid(); }
		bool hexMap() const { return view->map().hex; }
		float centreX(int x, int y) const { return grid().centre(x, y).x; }
		float centreY(int x, int y) const { return grid().centre(x, y).y; }
		// A point of a plot, (u, v) from its south-west corner in plots: (0.5, 0.5) its centre. (On
		// hexagons: of the plot square round the plot's centre.)
		PlotGrid::Point inPlot(int x, int y, float u, float v) const
		{
			if (!hexMap())
				return { (float(x) + u) * plot(), (float(y) + v) * plot() };
			const PlotGrid::Point c = grid().centre(x, y);
			return { c.x + (u - 0.5f) * plot(), c.y + (v - 0.5f) * plot() };
		}

		// The game's camera tilt, as measured in the original (BtS 3.19 defaults, camera position
		// against the plot it looks at, 19 zoom levels, within 0.15 degrees): level at about
		// CAMERA_LOWER_PITCH + 1.8 (29.8) up to 1.3 x CAMERA_MIN_DISTANCE (910), then easing in
		// quadratically with the distance to straight down at 0.86 x CAMERA_SMALLEST_MAX_DISTANCE
		// (6020). At the start distance (2200) that is 33.6 degrees above the ground.
		void updatePitch()
		{
			if (cityView)
			{
				camera.pitch = std::numbers::pi_v<float> / 2;
				camera.yaw = yaw;
				return;
			}
			if (battleView)
			{
				camera.pitch = kBattlePitch;
				return;
			}
			const MapSnapshot& m = view->map();
			const float from = 1.3f * m.cameraMinDistance, to = std::max(0.86f * m.cameraTopDistance, from + 1);
			const float t = std::clamp((camera.distance - from) / (to - from), 0.0f, 1.0f);
			const float low = m.cameraLowerPitch + 1.8f;
			const float degrees = low + (m.cameraUpperPitch - low) * t * t;
			// (the game's base pitch tilts it up from there; the satellite view looks straight down)
			const float pitch = std::clamp(degrees * 3.14159265f / 180 + tilt - basePitchShown, 0.2f, 1.55f);
			camera.pitch = pitch + (std::numbers::pi_v<float> / 2 - pitch) * satelliteShown;
			camera.yaw = yaw + turnOffset();
			if (!glide)
				camera.centreUp = mapCentre(camera.distance) + (kMapCentre - mapCentre(camera.distance)) * satelliteShown;
		}

		// The original turns its camera a little: the eye east of south, more the closer it is
		// (measured with CyCamera().GetCurrentPosition at 13 zooms, within 0.03 degrees; a fit of
		// the camera to the plot grid in its picture shows it turned towards what it looks at,
		// not moved aside): 4.17 degrees x s^2, s the share of the way from 0.86 x
		// CAMERA_SMALLEST_MAX_DISTANCE (6020, none from there out) in to 1.3 x CAMERA_MIN_DISTANCE
		// (910), where the tilt levels out; it goes on growing closer in (4.5 at 714). That is
		// 2.3 degrees at the start distance. The game's turn (Ctrl+Left/Right, 45 degrees each
		// way) adds to it; the satellite view has neither, north up.
		float zoomTurn() const
		{
			const MapSnapshot& m = view->map();
			const float from = 1.3f * m.cameraMinDistance, to = std::max(0.86f * m.cameraTopDistance, from + 1);
			const float s = std::max((to - camera.distance) / (to - from), 0.0f);
			return 4.17f * 3.14159265f / 180 * s * s;
		}

		float turnOffset() const { return cityView ? 0 : (zoomTurn() + baseTurnShown) * (1 - satelliteShown); }

		// The game's turn and tilt, on their way to where it set them.
		void easeAngles(float dt)
		{
			const float k = 1 - std::exp(-5.2f * dt);
			bool moved = false;
			for (auto [shown, to] : { std::pair{ &baseTurnShown, baseTurn }, std::pair{ &basePitchShown, basePitch }, std::pair{ &satelliteShown, satellite } })
				if (*shown != to)
				{
					*shown = std::abs(to - *shown) < 1e-4f ? to : *shown + (to - *shown) * k;
					moved = true;
				}
			if (moved && !glide)
				updatePitch();
		}

		// FIELD_OF_VIEW is the angle across the screen's diagonal, as measured in the original: at
		// the same camera, its plots were 206 pixels apart at 1600x900 and 170 at 1200x900, which
		// only an angle kept along the diagonal gives (a wide window sees a little more to the
		// sides and a little less up and down than a 4:3 one).
		void fitFov()
		{
			const float w = float(renderer->width()), h = std::max(float(renderer->height()), 1.0f);
			const float diagonal = std::clamp(view->map().cameraFov, 10.0f, 120.0f) * 3.14159265f / 180;
			// (our own, not the original's: on a screen wider than 21:9 the city's outer rows of plots lie
			// under the city screen's panels, where they cannot be clicked. There it sees as far up and
			// down as at 3840x1620, the widest the original was seen at, all five rows clear; up to
			// that the view is the original's.)
			if (!glide)
				cityFov = cityView ? 1.0f : 0.0f;
			const float tall = std::hypot(w / h, 1.0f), across = tall + (std::min(tall, std::hypot(3840.0f / 1620, 1.0f)) - tall) * cityFov;
			camera.fovY = 2 * std::atan(std::tan(diagonal / 2) / across);
			// (what the camera looks at is drawn above the window's middle: mapCentre, or the city
			// screen's kCityCentre; a glide between them moves it along)
			if (!glide)
				camera.centreUp = cityView ? kCityCentre : mapCentre(camera.distance);
		}

		float closestZoom() const { return std::max(view->map().cameraMinDistance, plot()); }
		// Out as far as the globe view's: seen in Wine (backlog #128), the camera's farthest is
		// 2.048 x the map's height above the point looked at on a map that wraps (19176 on an
		// 84x52 map, 29475 on a 128x80 one), 1.2 x on one that doesn't (22454 on a 150x104 map).
		// The height the globe and the farthest zoom go by: the world's, on hexagons that of its rows
		// as if they were a plot apart (the square map's of as many rows).
		float globeHeight() const { return hexMap() ? float(view->map().height) * plot() : view->worldSize().y; }

		float farthestZoom() const
		{
			Vec3 size = view->worldSize();
			if (view->map().wrapX && view->map().minimapCentered)
				size.y = globeHeight(); // (the globe's distance)
			// (until Calendar or Stonehenge centres the team's map a wrapping one is not shown as the globe:
			// flat, and no farther than 1.0915 of its height. Seen in the original on Windows, the camera's
			// height zoomed all the way out: 10284 on 84x52 and 15757 on 128x80, 19240 and 29525 once
			// centred; testgames/shots/pn50-feedback2/t1 to t5, globe-84x52.txt, globe-128x80.txt)
			const float most = !view->map().wrapX ? 1.1995f : view->map().minimapCentered ? 2.048f : 1.0915f;
			return std::max(size.y * most, view->map().cameraTopDistance);
		}

		// The globe view is up while the camera is out past DF_GLOBE_TERRAIN's end (6400; seen in
		// Wine: CyEngine().isGlobeviewUp turns on and off there, wheeling out or in), or gliding
		// there.
		bool globeShown() const
		{
			const float d = zoomTo > 0 ? zoomTo : camera.distance;
			return view->worldSize().y > 0 && d > view->map().globeDistance;
		}

		XMMATRIX viewProjection() const
		{
			const Vec3 eye = camera.eye();
			const Vec3 up = camera.up();
			const XMMATRIX v = XMMatrixLookAtRH(XMVectorSet(eye.x, eye.y, eye.z, 1), XMVectorSet(camera.target.x, camera.target.y, camera.target.z, 1),
				XMVectorSet(up.x, up.y, up.z, 0));
			const XMMATRIX p = camera.projection(float(renderer->width()) / float(renderer->height()),
				std::max(0.01f, camera.distance * 0.01f), camera.distance * 20 + 1000);
			return v * p;
		}

		// Where the cursor's ray meets the plane at height z.
		std::optional<Vec3> groundAt(int x, int y, float z = 0) const
		{
			const XMMATRIX inv = XMMatrixInverse(nullptr, viewProjection());
			const float nx = 2.0f * (float(x) + 0.5f) / overlay->screenWidth() - 1, ny = 1 - 2.0f * (float(y) + 0.5f) / overlay->screenHeight();
			const auto unproject = [&](float d) {
				XMFLOAT4 p;
				XMStoreFloat4(&p, XMVector4Transform(XMVectorSet(nx, ny, d, 1), inv));
				return Vec3{ p.x / p.w, p.y / p.w, p.z / p.w };
			};
			const Vec3 a = unproject(0), b = unproject(1);
			if (std::abs(b.z - a.z) < 1e-6f)
				return std::nullopt;
			const float t = (z - a.z) / (b.z - a.z);
			if (t < 0)
				return std::nullopt;
			return a + (b - a) * t;
		}

		void keepOnMap()
		{
			const Vec3 size = view->worldSize();
			if (size.x <= 0)
				return;
			// (until the team's map is centred: within some plots of what it has seen, past the map's
			// edge into the black too, so that where the map ends does not show; then on the map)
			constexpr float kRoam = 10;
			const auto seen = view->seenBounds();
			const float row = hexMap() ? hex::kRowPitch : 1.0f; // (hexagons: the rows are closer than a plot)
			const float lx = seen ? (float(seen->at(0)) - kRoam) * plot() : 0, hx = seen ? (float(seen->at(2)) + 1 + kRoam) * plot() : size.x;
			const float ly = seen ? (float(seen->at(1)) * row - kRoam) * plot() : 0, hy = seen ? ((float(seen->at(3)) + 1) * row + kRoam) * plot() : size.y;
			if (view->map().wrapX)
				camera.target.x = std::fmod(std::fmod(camera.target.x, size.x) + size.x, size.x);
			else
				camera.target.x = std::clamp(camera.target.x, lx, hx);
			if (view->map().wrapY)
				camera.target.y = std::fmod(std::fmod(camera.target.y, size.y) + size.y, size.y);
			else
				camera.target.y = std::clamp(camera.target.y, ly, hy);
		}

		// A point of the map (in plots) as the camera looks at it: with targetHeight's height.
		Vec3 plotPoint(float px, float py) const
		{
			if (hexMap())
			{
				const PlotGrid::Point w = grid().point(px, py);
				return { w.x, w.y, targetHeight(w.x, w.y) };
			}
			return { px * plot(), py * plot(), targetHeight(px * plot(), py * plot()) };
		}

		// The height the camera looks at: the surface at the middle of the plot, as the original
		// aims at CvPlot::getPoint() (the heightmap at the plot's centre). Seen in Wine (the
		// OC4Shots CAMERA logs, every view centred on a plot): at each zoom the eye's height less
		// the plot's is the same over water (49.5, coast and ocean alike), land (64), hills (93)
		// and a peak (175), so its camera rises and falls with the plot it looks at. Over water it
		// is the water's surface, not the sea floor: aiming at our sea floor put the plot grid
		// 7 px higher than Wine's at zoom 0.4 (`testgames/shots/wine-height/`); our water is drawn
		// at the land's level, 0.012 of a plot (MapView's water shader). Between plot centres
		// (panning by hand, not measured) the four nearest centres' heights are blended, so the
		// view moves smoothly and does not follow every lump of a hill. Only a look at a plot sets it
		// (lookAt, centerOn, the city screen, a battle; a glide or travel there takes the height along):
		// moved by hand the camera keeps its height, as the original's does. Seen in Wine (run
		// `testgames/shots/pan/`, the right arrow held through the system, every frame's eye logged):
		// from land (3,42) across TestMap's hill block to 12.6,42 the eye's height never changed (the
		// target stayed at 64; centred on the hill 12,42 it is 93), and a look at a plot glides it
		// over (159 to 64 as a view moved in).
		float targetHeight(float wx, float wy) const
		{
			const float s = plot();
			if (s <= 0)
				return 0;
			if (hexMap())
			{
				// (hexagons: between the three plot centres round the point)
				const PlotGrid g = grid();
				const PlotGrid::Nearest n = g.nearest(wx, wy);
				float h = 0;
				for (int k = 0; k < 3; ++k)
				{
					const PlotGrid::Point c = g.centre(n.x[k], n.y[k]);
					h += n.w[k] * std::max(view->groundHeight(c.x, c.y), 0.012f * s);
				}
				return h;
			}
			const float cx = wx / s - 0.5f, cy = wy / s - 0.5f;
			const float ix = std::floor(cx), iy = std::floor(cy), fx = cx - ix, fy = cy - iy;
			const auto at = [&](float px, float py) { return std::max(view->groundHeight((px + 0.5f) * s, (py + 0.5f) * s), 0.012f * s); };
			const float a = at(ix, iy) + (at(ix + 1, iy) - at(ix, iy)) * fx;
			const float b = at(ix, iy + 1) + (at(ix + 1, iy + 1) - at(ix, iy + 1)) * fx;
			return a + (b - a) * fy;
		}

		View currentView() const { return { camera.target, camera.distance, camera.pitch, yaw, tilt, camera.yaw - yaw, camera.centreUp, cityFov }; }

		// The camera flies to the view: closer or farther evenly by ratio (a zoom), across the
		// shorter way round a wrapping map, turning the shorter way, easing in and out.
		void glideTo(const View& to, float seconds = 0.6f)
		{
			Glide g{ currentView(), to, 0, seconds };
			const Vec3 size = view->worldSize();
			if (view->map().wrapX && size.x > 0)
				while (std::abs(g.to.target.x - g.from.target.x) > size.x / 2)
					g.to.target.x += g.to.target.x < g.from.target.x ? size.x : -size.x;
			if (view->map().wrapY && size.y > 0)
				while (std::abs(g.to.target.y - g.from.target.y) > size.y / 2)
					g.to.target.y += g.to.target.y < g.from.target.y ? size.y : -size.y;
			constexpr float pi = std::numbers::pi_v<float>;
			g.to.yaw = g.from.yaw + std::remainder(g.to.yaw - g.from.yaw, 2 * pi);
			zoomTo = 0;
			glide = g;
		}

		void easeGlide(float dt)
		{
			if (!glide)
				return;
			Glide& g = *glide;
			g.t = std::min(g.t + dt / std::max(g.seconds, 0.01f), 1.0f);
			const float k = g.t * g.t * (3 - 2 * g.t);
			const auto mix = [k](float a, float b) { return a + (b - a) * k; };
			camera.target = { mix(g.from.target.x, g.to.target.x), mix(g.from.target.y, g.to.target.y), mix(g.from.target.z, g.to.target.z) };
			camera.distance = g.from.distance * std::pow(g.to.distance / std::max(g.from.distance, 1.0f), k);
			camera.pitch = mix(g.from.pitch, g.to.pitch);
			yaw = mix(g.from.yaw, g.to.yaw);
			camera.yaw = yaw + mix(g.from.turn, g.to.turn);
			camera.centreUp = mix(g.from.centre, g.to.centre);
			cityFov = mix(g.from.cityFov, g.to.cityFov);
			tilt = g.to.tilt;
			if (g.t >= 1)
			{
				glide.reset();
				updatePitch();
			}
			keepOnMap();
		}

		// The city screen: straight down at the city from CAMERA_CITY_ZOOM_IN_DISTANCE, north up;
		// another city's screen flies over to it.
		void enterCityView(int x, int y)
		{
			if (!cityView)
				beforeCity = glide ? glide->to : currentView();
			cityView = true;
			View to{ plotPoint(float(x) + 0.5f, float(y) + 0.5f), std::max(view->map().cameraCityDistance, 5 * plot()),
				std::numbers::pi_v<float> / 2, -std::numbers::pi_v<float> / 2, 0, 0, kCityCentre, 1 };
			glideTo(to);
		}

		// Out of the city screen: back to where the camera was.
		void leaveCityView()
		{
			if (!cityView)
				return;
			cityView = false;
			if (beforeCity)
				glideTo(*beforeCity);
			beforeCity.reset();
		}

		// The original's Combat Zoom (CAMERALOOKAT_BATTLE_ZOOM_IN, measured in Wine): the camera glides
		// in over the battle's point (x, y in plots) to 913 units from it (5.07 plots of 180), 30 degrees
		// above the ground, turned 40 degrees towards the side the attack goes (an attack east: the eye
		// south-west of the battle, so the two sides face across the picture), and stays there.
		// (Measured for attacks east; the turn is taken as the attack's east-west share.) OpenCiv4's
		// distances are the original's eye distance / 1.59 (at zoom 0.3: 14.8 plots there, 9.3 here,
		// the same picture), so 3.2 plots here.
		static constexpr float kBattleDistance = 913.0f / 180.0f / 1.59f, kBattlePitch = 0.52f, kBattleTurn = 0.698f;
		void enterBattleView(float x, float y, float dirX)
		{
			if (cityView)
				return;
			if (!battleView)
				beforeBattle = glide ? glide->to : currentView();
			battleView = true;
			View to{ plotPoint(x, y), kBattleDistance * plot(), kBattlePitch, beforeBattle->yaw - kBattleTurn * std::clamp(dirX, -1.0f, 1.0f),
				beforeBattle->tilt };
			glideTo(to, 1.0f);
		}

		// Its end (the game core lets go of the camera, releaseLockedCamera): back out to the distance
		// and turn from before, over where it is (the next unit's look moves it on).
		// A battle looked at without Combat Zoom (CAMERALOOKAT_BATTLE): over its point, keeping where
		// the camera was to go back there when the game lets it go (releaseLockedCamera).
		void panToBattle(float x, float y)
		{
			const Vec3 from = beforeBattlePan ? *beforeBattlePan : glide ? glide->to.target : travelTo ? *travelTo : camera.target;
			centerOnPoint(x, y);
			if (!cityView)
				beforeBattlePan = from;
		}

		void leaveBattleView()
		{
			// (without Combat Zoom: back where the camera was before the battle, as the original's;
			// seen in Wine, film cb01: over the battle in 0.4 s, back in 0.6 s as it ends)
			if (!battleView && beforeBattlePan)
			{
				const Vec3 back = *beforeBattlePan;
				beforeBattlePan.reset();
				if (cityView)
					return;
				if (glide)
					glide->to.target = back;
				else
				{
					travelTo = back;
					travelAt = camera.target;
				}
				return;
			}
			if (!battleView)
				return;
			battleView = false;
			if (beforeBattle)
			{
				View to = *beforeBattle;
				to.target = glide ? glide->to.target : camera.target;
				glideTo(to, 1.0f);
			}
			beforeBattle.reset();
		}

		// (distance in plots; below 0: the game's, CAMERA_START_DISTANCE)
		void lookAt(int x, int y, float distance = -1)
		{
			beforeBattlePan.reset();
			// (on its way somewhere, the camera goes there instead)
			if (glide && !cityView)
			{
				glide->to.target = plotPoint(float(x) + 0.5f, float(y) + 0.5f);
				if (distance >= 0)
					glide->to.distance = distance * plot();
				return;
			}
			if (cityView)
				return; // (the city screen's view holds while it is up)
			travelTo.reset();
			camera.target = plotPoint(float(x) + 0.5f, float(y) + 0.5f);
			camera.distance = distance < 0 ? view->map().cameraStartDistance : distance * plot();
			zoomTo = 0;
			updatePitch();
			keepOnMap();
		}

		void lookAtPoint(float x, float y, float distance)
		{
			if (cityView)
				return; // (the city screen's view holds while it is up)
			glide.reset();
			travelTo.reset();
			camera.target = { x * plot(), y * plot(), 0 };
			if (hexMap())
				camera.target = { grid().point(x, y).x, grid().point(x, y).y, 0 };
			camera.distance = distance * plot();
			zoomTo = 0;
			updatePitch();
			keepOnMap();
		}

		// The game looks at a plot (a unit selected, a city chosen, a click on the map): the camera
		// travels there (or jumps, from far) and keeps the distance it is on its way to, so a glide
		// (out of the city screen) or a wheel zoom in progress still ends where it was going.
		void centerOn(int x, int y) { centerOnPoint(float(x) + 0.5f, float(y) + 0.5f); }

		// (a point of the map in plots: x 10.5 is the middle of the plot 10)
		void centerOnPoint(float x, float y)
		{
			beforeBattlePan.reset();
			if (cityView)
				return; // (the city screen's view holds while it is up)
			const Vec3 to = plotPoint(x, y);
			if (glide)
			{
				glide->to.target = to;
				return;
			}
			const Vec3 way = shortestWay(camera.target, to);
			const float jumpDistance = view->map().cameraTravelDistance / std::max(view->map().plotSize, 1.0f) * plot();
			if (std::hypot(way.x, way.y) > jumpDistance)
			{
				travelTo.reset();
				camera.target = to;
				keepOnMap();
				return;
			}
			travelTo = to;
			travelAt = camera.target;
		}

		// From a to b on the ground, the shorter way round a wrapping map.
		Vec3 shortestWay(Vec3 a, Vec3 b) const
		{
			const Vec3 size = view->worldSize();
			Vec3 d{ b.x - a.x, b.y - a.y, 0 };
			if (view->map().wrapX && size.x > 0)
				d.x = std::remainder(d.x, size.x);
			if (view->map().wrapY && size.y > 0)
				d.y = std::remainder(d.y, size.y);
			return d;
		}

		void easeTravel(float dt)
		{
			if (!travelTo)
				return;
			// (moved by hand, into a glide or the city screen meanwhile: it stays as it is now)
			if (glide || cityView || std::abs(camera.target.x - travelAt.x) > 1e-3f || std::abs(camera.target.y - travelAt.y) > 1e-3f)
			{
				travelTo.reset();
				return;
			}
			const Vec3 way = shortestWay(camera.target, *travelTo);
			if (std::hypot(way.x, way.y) < plot() * 0.01f)
			{
				camera.target = { camera.target.x + way.x, camera.target.y + way.y, travelTo->z };
				travelTo.reset();
			}
			else
			{
				const float k = 1 - std::exp(-6.0f * dt);
				camera.target = { camera.target.x + way.x * k, camera.target.y + way.y * k, camera.target.z + (travelTo->z - camera.target.z) * k };
			}
			keepOnMap();
			travelAt = camera.target;
		}

		void showWholeMap()
		{
			const Vec3 size = view->worldSize();
			const float aspect = float(renderer->width()) / float(renderer->height());
			camera.target = { size.x / 2, size.y / 2, 0 };
			fitFov();
			camera.distance = std::max(size.x / aspect, size.y) / (2 * std::tan(camera.fovY / 2)) * 1.05f;
			zoomTo = 0;
			tilt = 0;
			updatePitch();
		}

		void updateTitle()
		{
			if (!window)
				return;
			std::string text = "openciv4";
			if (!status.empty())
				text += "  -  " + status;
			if (!playing)
				text += running ? "  -  AI playing (Space: pause)" : "  -  paused (Space: run, N: next turn)";
			if (const auto p = hoveredPlot(); p.first >= 0)
				text += std::format("  -  plot {}, {}", p.first, p.second);
			if (text != title)
			{
				title = text;
				SDL_SetWindowTitle(window, text.c_str());
			}
		}

		// The plot of the unit whose figure is under the pixel.
		std::optional<std::pair<int, int>> figureUnder(int x, int y) const
		{
			if (view->empty())
				return std::nullopt;
			const XMMATRIX inv = XMMatrixInverse(nullptr, viewProjection());
			const float nx = 2.0f * (float(x) + 0.5f) / overlay->screenWidth() - 1, ny = 1 - 2.0f * (float(y) + 0.5f) / overlay->screenHeight();
			const auto unproject = [&](float d) {
				XMFLOAT4 p;
				XMStoreFloat4(&p, XMVector4Transform(XMVectorSet(nx, ny, d, 1), inv));
				return Vec3{ p.x / p.w, p.y / p.w, p.z / p.w };
			};
			return view->figureAt(unproject(0), unproject(1));
		}

		std::pair<int, int> hoveredPlot() const
		{
			// (the plot cursor's own plot: the mouse is put on its middle, which a hill's side may give to its neighbour)
			if (padMode == PadMode::Cursor && mouseX >= 0 && padPlotX >= 0)
				return { padPlotX, padPlotY };
			if (mouseX < 0)
				return { -1, -1 };
			// (a city's bar stands for the city, as the original's)
			if (const auto bar = view->cityBarAt(float(mouseX), float(mouseY)))
				return *bar;
			return plotUnder(mouseX, mouseY);
		}

		// The mouse on a city's bar, whose help is the city's, not its plot's.
		bool onCityBar() const
		{
			return mouseX >= 0 && !(padMode == PadMode::Cursor && padPlotX >= 0) && view->cityBarAt(float(mouseX), float(mouseY)).has_value();
		}

		// Hexagons: where the cursor's ray meets the land as it is drawn (hills and peaks stand up,
		// water lies at its level), so that the plot picked is the one seen under the cursor: a
		// peak's top is the peak, not the plot behind it. None on the globe or where the ray misses.
		std::optional<Vec3> surfaceAt(int x, int y) const
		{
			if (globeShape().radius > 0)
				return std::nullopt;
			const XMMATRIX inv = XMMatrixInverse(nullptr, viewProjection());
			const float nx = 2.0f * (float(x) + 0.5f) / overlay->screenWidth() - 1, ny = 1 - 2.0f * (float(y) + 0.5f) / overlay->screenHeight();
			const auto unproject = [&](float d) {
				XMFLOAT4 p;
				XMStoreFloat4(&p, XMVector4Transform(XMVectorSet(nx, ny, d, 1), inv));
				return Vec3{ p.x / p.w, p.y / p.w, p.z / p.w };
			};
			const Vec3 a = unproject(0), b = unproject(1);
			if (a.z - b.z < 1e-3f)
				return std::nullopt; // (not looking down)
			const float s = plot(), water = 0.012f * s, top = 2.5f * s; // (no peak is 2.5 plots high)
			const auto at = [&](float z) { const float t = (a.z - z) / (a.z - b.z); return Vec3{ a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, z }; };
			const auto above = [&](const Vec3& p) { return p.z - std::max(view->groundHeight(p.x, p.y), water); };
			const float z0 = std::min(a.z, top);
			constexpr int kSteps = 160;
			Vec3 before = at(z0);
			if (above(before) <= 0)
				return before;
			for (int i = 1; i <= kSteps; ++i)
			{
				Vec3 now = at(z0 + (water - z0) * float(i) / kSteps);
				if (above(now) > 0)
				{
					before = now;
					continue;
				}
				for (int k = 0; k < 12; ++k)
				{
					const Vec3 mid = at((before.z + now.z) / 2);
					(above(mid) > 0 ? before : now) = mid;
				}
				return now;
			}
			return at(water);
		}

		// Hexagons: the plot a point of the ground belongs to by the sides as they are drawn (the
		// borders', the grid's and the marks' line: MapView::sidePoint, here undone), so that a click
		// beside a drawn side picks the plot on its own side of the line. Along a river the drawn
		// side lies up to a quarter of a plot from the true one: of points a tenth of a plot to
		// each side of every drawn side of a test map, 93 of 27000 fell in the wrong plot by the
		// true grid, all at sides bent a tenth or more, and 3 this way.
		std::optional<std::pair<int, int>> plotByDrawnSides(Vec3 ground) const
		{
			float px = ground.x, py = ground.y;
			for (int pass = 0; pass < 5; ++pass)
			{
				const auto [bx, by] = view->sidePoint(px, py);
				px += ground.x - bx, py += ground.y - by;
			}
			return view->plotAt({ px, py, ground.z });
		}

		std::pair<int, int> plotUnder(int x, int y) const
		{
			if (view->empty())
				return { -1, -1 };
			if (hexMap())
			{
				if (const auto g = surfaceAt(x, y))
				{
					if (const auto p = plotByDrawnSides(*g))
						return *p;
					return { -1, -1 };
				}
				if (const auto g = groundAt(x, y, camera.target.z))
					if (const auto p = plotByDrawnSides(*g))
						return *p;
				return { -1, -1 };
			}
			if (const auto g = groundAt(x, y, camera.target.z))
				if (const auto p = view->plotAt(*g))
					return *p;
			return { -1, -1 };
		}

		// The face buttons by the letter on them, so that A is the controller's own confirm button: an Xbox
		// pad's A is below, a Nintendo one's on the right (a PlayStation pad's cross is A, its circle B, its
		// square X and its triangle Y, by place on an Xbox pad); the rest by place.
		static std::optional<PadButton> padButtonOfSdl(SDL_Gamepad* pad, int button)
		{
			switch (pad ? SDL_GetGamepadButtonLabel(pad, SDL_GamepadButton(button)) : SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN)
			{
			case SDL_GAMEPAD_BUTTON_LABEL_A:
			case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return PadButton::A;
			case SDL_GAMEPAD_BUTTON_LABEL_B:
			case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: return PadButton::B;
			case SDL_GAMEPAD_BUTTON_LABEL_X:
			case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: return PadButton::X;
			case SDL_GAMEPAD_BUTTON_LABEL_Y:
			case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: return PadButton::Y;
			default: break;
			}
			switch (button)
			{
			case SDL_GAMEPAD_BUTTON_EAST: return PadButton::A;
			case SDL_GAMEPAD_BUTTON_SOUTH: return PadButton::B;
			case SDL_GAMEPAD_BUTTON_NORTH: return PadButton::X;
			case SDL_GAMEPAD_BUTTON_WEST: return PadButton::Y;
			case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return PadButton::L;
			case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return PadButton::R;
			case SDL_GAMEPAD_BUTTON_START: return PadButton::Plus;
			case SDL_GAMEPAD_BUTTON_BACK: return PadButton::Minus;
			case SDL_GAMEPAD_BUTTON_LEFT_STICK: return PadButton::StickL;
			case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return PadButton::StickR;
			case SDL_GAMEPAD_BUTTON_DPAD_UP: return PadButton::Up;
			case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return PadButton::Down;
			case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return PadButton::Left;
			case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return PadButton::Right;
			default: return std::nullopt;
			}
		}

		static bool isArrow(unsigned k) { return k == key::Up || k == key::Down || k == key::Left || k == key::Right; }

		// The keyboard is choosing in a menu or a screen: Tab started it, or there is no map behind
		// to pan (the main menu). Moving the mouse, or the screen going, ends it.
		bool uiKeysChoose() const { return uiTakesKeys && (!uiMapBehind || ui.keyChoice()); }

		// A menu's or a screen's keys: Tab starts choosing, then the arrows choose and Return and
		// Space use what was chosen. Before that the arrows pan the map, as the original's do.
		bool uiKey(unsigned k, bool shift)
		{
			if (k == key::Tab)
			{
				const NavDirection d = shift ? NavDirection::Up : NavDirection::Down;
				if (!ui.moveChoice(d, false))
					ui.moveChoice(d, true);
				return true;
			}
			if (isArrow(k) && !uiKeysChoose())
				return false;
			if (k == key::Return || k == key::Space)
			{
				if (!ui.keyChoice())
					return false;
				uiClicks.push_back({ ui.useKeyChoice(), false, shift, false, false });
				return true;
			}
			const auto direction = [&]() -> std::optional<NavDirection> {
				switch (k)
				{
				case key::Up: return NavDirection::Up;
				case key::Down: return NavDirection::Down;
				case key::Left: return NavDirection::Left;
				case key::Right: return NavDirection::Right;
				default: return std::nullopt;
				}
			}();
			if (!direction)
				return false;
			uiMove(*direction);
			return true;
		}

		// The screen's choice moves that way (an arrow, the D-pad).
		void uiMove(NavDirection direction)
		{
			if (ui.moveChoice(direction, false))
				return;
			// Nothing further that way: a list may have more to scroll to; else round to the far side.
			const bool vertical = direction == NavDirection::Up || direction == NavDirection::Down;
			const auto [x, y] = ui.keyChoicePlace();
			if (!(vertical && x >= 0 && !busy && uiWheel && uiWheel(x, y, direction == NavDirection::Up ? 120 : -120)))
				ui.moveChoice(direction, true);
		}

		// The gamepad (PadMap.h). Its pointer starts in the middle of the screen.
		void padShowPointer()
		{
			if (padPointer)
				return;
			padPointer = true;
			if (mouseX < 0)
				onMouseMove(int(overlay->screenWidth() / 2), int(overlay->screenHeight() / 2));
			padX = float(mouseX), padY = float(mouseY);
		}

		bool padChoice() const { return popup.active() ? popup.keyboardChoice() : ui.keyChoice(); }

		// Without a pointer the mouse is the screen's middle while the map shows there, and nowhere otherwise.
		std::pair<int, int> padCentre() const { return { int(overlay->screenWidth() / 2), int(overlay->screenHeight() / 2) }; }
		// The plot cursor shows the way to it all the while, not only with the button held.
		bool padShowsPath() const { return padMode == PadMode::Cursor && playing && mouseX >= 0 && padPlotX >= 0; }

		// (with the plot cursor, the cursor's plot; nowhere while a popup is up or a screen covers the place)
		std::pair<int, int> padPinTarget() const
		{
			std::pair<int, int> at = padCentre();
			if (padMode == PadMode::Cursor)
			{
				float sx = 0, sy = 0;
				if (padPlotX < 0 || !groundToScreen(centreX(padPlotX, padPlotY), centreY(padPlotX, padPlotY), 0, sx, sy))
					return { -1, -1 };
				at = { int(sx), int(sy) };
			}
			if (popup.active() || (ui.active() && ui.solid(at.first, at.second)))
				return { -1, -1 };
			return at;
		}

		// The plot cursor: on the map, and in the map's part of the screen (the map moves a plot at a time to keep it there).
		void padPlaceCursor(int x, int y)
		{
			const auto& map = view->map();
			if (map.width <= 0 || map.height <= 0)
				return;
			padPlotX = map.wrapX ? (x % map.width + map.width) % map.width : std::clamp(x, 0, map.width - 1);
			padPlotY = std::clamp(y, 0, map.height - 1);
			for (int i = 0; i < 4; ++i)
			{
				float sx = 0, sy = 0;
				if (!groundToScreen(centreX(padPlotX, padPlotY), centreY(padPlotX, padPlotY), 0, sx, sy))
				{
					lookAt(padPlotX, padPlotY, camera.distance / plot());
					return;
				}
				const auto [dx, dy] = padCursorScroll(sx, sy, 110, 70, overlay->screenWidth() - 110, overlay->screenHeight() - 190);
				if (dx == 0 && dy == 0)
					return;
				camera.target.x += float(dx) * plot(), camera.target.y += float(dy) * plot();
				keepOnMap();
			}
		}
		// Only the main interface is up: the D-pad has the unit's (in a city, the city's) buttons to walk.
		bool padOnMap() const { return playing && !popup.active() && !uiTakesKeys; }

		void padSetMode(PadMode mode)
		{
			padMode = mode;
			if (mode != PadMode::Pointer)
				padLastBare = mode;
			padPointer = false;
			padBHeld = -1;
			padUnitFlick = padTileFlick = {};
			padModeNoteUntil = std::chrono::steady_clock::now() + std::chrono::seconds(3);
			std::fprintf(stderr, "[input] pad mode %d\n", int(mode));
		}

		void padMove(NavDirection d)
		{
			if (popup.active())
				popup.key(d == NavDirection::Up ? key::Up : d == NavDirection::Down ? key::Down : d == NavDirection::Left ? key::Left : key::Right);
			else if (ui.active() && padMode != PadMode::Pointer && padOnMap())
			{
				// The main interface's bottom middle, between the unit's panel and the minimap's corner: the
				// unit's actions (a city's builds), and over them the plot's units. Left and right begin
				// among the actions, up among the units; then all four go between both.
				const float w = overlay->screenWidth(), h = overlay->screenHeight();
				const NavRect bar{ 296, h - 133, w - 296, h }, units{ 296, h - 175, w - 296, h - 133 }, both{ 296, h - 175, w - 296, h };
				const NavRect& in = ui.keyChoice() ? both : d == NavDirection::Up ? units : bar;
				if (!ui.moveChoice(d, false, &in))
					ui.moveChoice(d, true, &in);
			}
			else if (ui.active())
				uiMove(d);
		}

		// The advisors' list (Minus): the D-pad chooses, A opens, B or Minus puts it away.
		bool padMenuButton(PadButton b)
		{
			if (padMenuAt < 0)
				return false;
			const PadMenu& menu = kPadMenus[padMenu];
			switch (b)
			{
			case PadButton::Up: padMenuAt = navStep(menu.count, padMenuAt, -1); break;
			case PadButton::Down: padMenuAt = navStep(menu.count, padMenuAt, 1); break;
			case PadButton::A:
				if (const PadMenuEntry& e = menu.entries[padMenuAt]; e.key)
				{
					padMenuAt = -1;
					onKey(e.key);
				}
				else
					padSetMode(padNextMode(padMode));
				break;
			case PadButton::B:
			case PadButton::Minus:
			case PadButton::L:
			case PadButton::R:
			case PadButton::Plus: padMenuAt = -1; break;
			default: break;
			}
			return true;
		}

		// A stick pressed: its key when let go, unless the other was pressed with it (the next way of playing).
		void padStickButton(PadButton b, bool down)
		{
			const int i = b == PadButton::StickL ? 0 : 1;
			padStickDown[i] = down;
			if (down)
			{
				if (padStickDown[1 - i])
				{
					padStickCombo = true;
					padMenuAt = -1;
					padSetMode(padNextMode(padMode));
				}
				return;
			}
			if (!padStickCombo && padMenuAt < 0)
			{
				// (the right stick pressed: the pointer for what the plot cursor cannot reach, and back)
				if (const auto mode = i == 1 ? padStickRMode(padMode, padLastBare) : std::nullopt)
				{
					const PadMode back = padMode;
					padSetMode(*mode);
					if (back != PadMode::Pointer)
						padLastBare = back;
				}
				else
					onKey(padAction(b, {}).key);
			}
			if (!padStickDown[1 - i])
				padStickCombo = false;
		}

		// The selected unit one plot that way (the game's numpad keys), the camera after it.
		void padMoveUnit(int digit)
		{
			onKey(key::Numpad0 + unsigned(digit));
			onKey('C');
		}

		void onPadButton(PadButton b, bool down)
		{
			using Kind = PadAction::Kind;
			if (b == PadButton::StickL || b == PadButton::StickR)
			{
				padStickButton(b, down);
				return;
			}
			if (down && padMenuButton(b))
				return;
			if (!down)
			{
				if (b == PadButton::A && std::exchange(padLeftDown, false))
				{
					padHeld[0] = false;
					onButton(false, false, mouseX, mouseY);
				}
				if (b == PadButton::B && std::exchange(padRightDown, false))
				{
					padHeld[1] = false;
					onButton(false, false, mouseX, mouseY);
				}
				// (B let go before it became the right button: nothing is selected any more)
				else if (b == PadButton::B && std::exchange(padBHeld, -1.0f) >= 0 && playing && !popup.active())
					clicks.push_back({ 0, 0, false, false, false, false, false, false, true });
				if (const PadAction a = padAction(b, {}); a.kind == Kind::Move && padDirection == a.direction)
					padDirection.reset();
				return;
			}
			const bool pointer = padMode == PadMode::Pointer;
			const bool overMap = pointer ? padPointer && !popup.active() && !(ui.active() && ui.solid(mouseX, mouseY)) && actionAt(mouseX, mouseY) < 0 &&
				!onMinimap(mouseX, mouseY) : padPinTarget().first >= 0 && mouseX >= 0;
			const PadAction a = padAction(b, { padChoice(), overMap, pointer, popup.editing(), padMode == PadMode::Cursor });
			switch (a.kind)
			{
			case Kind::MouseLeft:
			case Kind::MouseRight:
			{
				// (the first press after the mouse or a touch only brings the pointer back)
				if (pointer && !padPointer)
				{
					padShowPointer();
					break;
				}
				const bool left = a.kind == Kind::MouseLeft;
				(left ? padLeftDown : padRightDown) = true;
				padHeld[left ? 0 : 1] = true;
				onButton(left, true, mouseX, mouseY);
				break;
			}
			case Kind::Key: onKey(a.key); break;
			case Kind::TapOrHold:
				padBHeld = 0;
				break;
			case Kind::PlotAct:
				if (playing && padPlotX >= 0)
					clicks.push_back({ padPlotX, padPlotY, false, false, false, false, false, true });
				break;
			case Kind::Choose:
				if (popup.active())
					popup.key(key::Return);
				else if (ui.keyChoice())
					uiClicks.push_back({ ui.useKeyChoice(), false, false, false, false });
				break;
			case Kind::Move:
				padDirection = a.direction;
				padDirectionHeld = 0;
				padMove(a.direction);
				break;
			case Kind::Keyboard: break; // (a platform with a software keyboard brings it up here)
			case Kind::Menu:
				padMenu = a.menu;
				padMenuAt = 0;
				break;
			case Kind::None: break;
			}
		}

		// The sticks and triggers, each frame: the pointer, the map's pan and zoom, lists scrolled.
		void handlePad(float dt)
		{
			const PadVector left = padStick(padAxis[SDL_GAMEPAD_AXIS_LEFTX], padAxis[SDL_GAMEPAD_AXIS_LEFTY]);
			const PadVector right = padStick(padAxis[SDL_GAMEPAD_AXIS_RIGHTX], padAxis[SDL_GAMEPAD_AXIS_RIGHTY]);
			PadVector pan = right;
			const bool pointer = padMode == PadMode::Pointer, onMap = padOnMap() && padMenuAt < 0;
			// B held long enough: the right button from now (the way there shows; let go, the units go).
			if (padBHeld >= 0 && (padBHeld += dt) >= kPadHold)
			{
				padBHeld = -1;
				if (mouseX >= 0 && !popup.active())
				{
					padRightDown = padHeld[1] = true;
					onButton(false, true, mouseX, mouseY);
				}
			}
			if (!pointer)
			{
				// The mouse is the screen's middle while the map shows there (a finger down has it meanwhile).
				if (padMode == PadMode::Cursor && !view->empty())
				{
					// The cursor starts at the screen's middle, steps with the stick, and is brought along
					// when the camera leaves it behind.
					const auto [mx, my] = padCentre();
					float sx = 0, sy = 0;
					if (padPlotX < 0)
					{
						if (const auto p = plotUnder(mx, my); p.first >= 0)
							padPlotX = p.first, padPlotY = p.second;
					}
					else if (const float w = overlay->screenWidth(), h = overlay->screenHeight();
						!groundToScreen(centreX(padPlotX, padPlotY), centreY(padPlotX, padPlotY), 0, sx, sy) ||
						padCursorScroll(sx, sy, 40, 40, w - 40, h - 150) != std::pair{ 0, 0 })
					{
						if (const auto p = plotUnder(int(std::clamp(sx, 110.0f, w - 111)), int(std::clamp(sy, 70.0f, h - 191))); p.first >= 0)
							padPlotX = p.first, padPlotY = p.second;
					}
					const int way = onMap ? padEightWay(padAxis[SDL_GAMEPAD_AXIS_LEFTX], padAxis[SDL_GAMEPAD_AXIS_LEFTY]) : 0;
					for (int i = padFlickSteps(padTileFlick, way, dt, true, 0.28f, 0.085f); i > 0 && padPlotX >= 0; --i)
					{
						const auto [dx, dy] = padDigitStep(padTileFlick.digit, padPlotY);
						padPlaceCursor(padPlotX + dx, padPlotY + dy);
					}
				}
				const auto [cx, cy] = padPinTarget();
				if (!padLeftDown && !padRightDown && (mouseX != cx || mouseY != cy))
				{
					onMouseMove(cx, cy);
					if (cx < 0)
						mouseX = -1;
				}
				const int leftWay = padEightWay(padAxis[SDL_GAMEPAD_AXIS_LEFTX], padAxis[SDL_GAMEPAD_AXIS_LEFTY]);
				const int rightWay = padEightWay(padAxis[SDL_GAMEPAD_AXIS_RIGHTX], padAxis[SDL_GAMEPAD_AXIS_RIGHTY]);
				// The unit's stick: the left one with the units alone, else the right (which then pans nothing).
				const bool unitOnLeft = padMode == PadMode::Unit, plotCursor = padMode == PadMode::Cursor;
				if (!plotCursor && padFlickSteps(padUnitFlick, onMap ? (unitOnLeft ? leftWay : rightWay) : 0, dt, false) > 0)
					padMoveUnit(padUnitFlick.digit);
				if (unitOnLeft || plotCursor)
					pan = right;
				else
				{
					pan = onMap ? PadVector{} : right;
					if (padMode == PadMode::Reticle)
						pan.x += left.x, pan.y += left.y;
					else
						// (the city screen's camera holds: no plot steps there either)
					for (int i = padFlickSteps(padTileFlick, leftWay, dt, true); i > 0 && !cityView; --i)
						{
							// (hexagons: the step depends on the row of the plot stepped from)
							const auto [dx, dy] = padDigitStep(padTileFlick.digit, grid().plotAt(camera.target.x, camera.target.y).second);
							const auto centred = [&](float v, int d) { return (std::floor(v / plot()) + float(d) + 0.5f) * plot(); };
							if (hexMap())
							{
								// (hexagons: to the centre of the plot that many columns and rows on)
								const auto [px, py] = grid().plotAt(camera.target.x, camera.target.y);
								const PlotGrid::Point c = grid().centre(px + dx, py + dy);
								camera.target.x = c.x, camera.target.y = c.y;
							}
							else
							camera.target.x = centred(camera.target.x, dx), camera.target.y = centred(camera.target.y, dy);
							keepOnMap();
						}
				}
			}
			else if (left.x != 0 || left.y != 0)
			{
				padShowPointer();
				const PadCursorStep s = padCursorStep(padX, padY, left, dt, overlay->screenWidth(), overlay->screenHeight());
				padX = s.x, padY = s.y;
				if (int(padX) != mouseX || int(padY) != mouseY)
					onMouseMove(int(padX), int(padY));
				pan.x += s.edge.x, pan.y += s.edge.y;
			}
			// (the right stick over a popup or a screen scrolls what is under the pointer)
			const bool scrolls = popup.active() ? popup.contains(mouseX, mouseY) : ui.active() && ui.solid(mouseX, mouseY);
			if (scrolls && right.y != 0)
			{
				padScroll += -right.y * 12 * dt; // (notches)
				if (const int notches = int(padScroll))
				{
					padScroll -= float(notches);
					onWheel(notches * 120);
				}
				pan.x -= right.x, pan.y -= right.y;
			}
			else
				padScroll = 0;
			if ((pan.x != 0 || pan.y != 0) && !cityView) // (the city screen's camera holds)
			{
				const Vec3 forward{ -std::cos(camera.yaw), -std::sin(camera.yaw), 0 }, side{ -std::sin(camera.yaw), std::cos(camera.yaw), 0 };
				camera.target = camera.target + (forward * -pan.y + side * pan.x) * (camera.distance * 0.9f * dt);
				keepOnMap();
			}
			// The triggers zoom: ZR in, ZL out.
			if (const int zoom = int(padTriggerHeld(padAxis[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER])) - int(padTriggerHeld(padAxis[SDL_GAMEPAD_AXIS_LEFT_TRIGGER])))
				zoomBy(float(zoom) * 6 * dt);
			if (padDirection)
			{
				const float before = padDirectionHeld;
				padDirectionHeld += dt;
				for (int i = padRepeats(before, padDirectionHeld); i > 0; --i)
					padMove(*padDirection);
			}
		}

		void drawPadPointer()
		{
			if (std::chrono::steady_clock::now() < padModeNoteUntil)
			{
				const std::wstring text = std::wstring(L"Controls: ") + padModeName(padMode) + L"  (both sticks pressed: the next)";
				const float size = 13, width = overlay->width(text, size, true), x = (overlay->screenWidth() - width) / 2 - 7, y = 76;
				overlay->rect(x, y, x + width + 14, y + size + 10, { 0.05f, 0.06f, 0.08f }, 0.8f, 5);
				overlay->text(text, x + 7, y + 4, size, { 1, 1, 1 }, 1, true);
			}
			if (padMenuAt >= 0)
			{
				const PadMenu& menu = kPadMenus[padMenu];
				const float row = 26, w = 300, h = row * float(menu.count) + 16;
				const float x = (overlay->screenWidth() - w) / 2, y = (overlay->screenHeight() - h) / 2;
				overlay->rect(x, y, x + w, y + h, { 0.05f, 0.06f, 0.08f }, 0.92f, 8);
				overlay->frame(x, y, x + w, y + h, { 0.8f, 0.75f, 0.55f }, 0.9f, 8);
				for (int i = 0; i < menu.count; ++i)
				{
					const float ry = y + 8 + row * float(i);
					if (i == padMenuAt)
						overlay->rect(x + 6, ry, x + w - 6, ry + row, { 0.8f, 0.75f, 0.55f }, 0.35f, 4);
					std::wstring label = menu.entries[i].label;
					if (!menu.entries[i].key)
						label += std::wstring(L": ") + padModeName(padMode);
					overlay->text(label, x + 18, ry + 4, 15, { 1, 1, 1 }, 1, i == padMenuAt);
				}
			}
			if (padMode != PadMode::Pointer)
			{
				// The reticle: round the plot the screen's middle is on, and a mark at the middle itself.
				if (padMode == PadMode::Unit || mouseX < 0 || !playing)
					return;
				if (const auto p = hoveredPlot(); p.first >= 0)
				{
					float sx[6], sy[6];
					bool shown = true;
					int sides = 4;
					for (int i = 0; i < 4 && !hexMap(); ++i)
						shown = shown && groundToScreen(float(p.first + (i == 1 || i == 2)) * plot(), float(p.second + (i >= 2)) * plot(), 0, sx[i], sy[i]);
					if (hexMap())
					{
						// (hexagons: the plot's sides as the borders and the grid draw them)
						std::vector<std::array<float, 2>> shape;
						if (hexSidesToScreen(p.first, p.second, 0, shape))
						{
							shape.push_back(shape.front());
							overlay->polyline(shape, { 1, 0.92f, 0.5f }, 0.9f, 2);
						}
						shown = false;
					}
					for (int i = 0; shown && i < sides; ++i)
						overlay->line(sx[i], sy[i], sx[(i + 1) % sides], sy[(i + 1) % sides], { 1, 0.92f, 0.5f }, 0.9f, 2);
				}
				if (padMode != PadMode::Cursor)
				{
					overlay->circle(float(mouseX), float(mouseY), 3, { 0, 0, 0 }, 0.8f);
					overlay->circle(float(mouseX), float(mouseY), 2, { 1, 1, 1 }, 1);
				}
				return;
			}
			if (!padPointer || mouseX < 0)
				return;
			// An arrow, its tip at the pointer.
			const float x = float(mouseX), y = float(mouseY);
			const float ox[4] = { x - 2, x - 2, x + 6, x + 17 }, oy[4] = { y - 3, y + 23, y + 17, y + 17 };
			const float ix[4] = { x, x, x + 5, x + 12 }, iy[4] = { y, y + 19, y + 15, y + 15 };
			overlay->quad(ox, oy, { 0, 0, 0 }, 0.9f);
			overlay->quad(ix, iy, { 1, 1, 1 }, 1);
		}

		void onKey(unsigned k) { onKey(k, heldModifiers()); }
		void onKey(unsigned k, Modifiers held)
		{
			auto& o = view->options;
			const auto [shift, ctrl, alt] = held;
			// A popup takes the keys (Esc closes it, Enter is its OK), but for Pause: a multiplayer game is paused whatever is up.
			if (popup.active() && !ctrl && k != key::Pause)
			{
				if (k == key::Back)
					popup.character(L'\b');
				// (until Tab starts the keyboard's choice the arrows pan the map under it, as the
				// original's do: handleHeldKeys)
				if (isArrow(k) && !popup.keyboardChoice())
					return;
				popup.key(k == key::Tab && shift ? key::Up : k);
				return;
			}
			// An edit box of the screens: Ctrl+V types what is on the clipboard (its first line),
			if (uiTextFocus && ctrl && !alt && k == 'V')
			{
				if (char* text = SDL_GetClipboardText())
				{
					for (const wchar_t c : widen(text))
					{
						if (c == L'\r' || c == L'\n')
							break;
						if (c >= L' ')
							uiTyped += c;
					}
					SDL_free(text);
				}
				return;
			}
			// and its keys (the characters come as text).
			if (uiTextFocus && !ctrl && !alt && k != key::Pause)
			{
				if (k == key::Back || k == key::Return || k == key::Escape)
					uiTyped += wchar_t(k == key::Back ? L'\b' : k == key::Return ? L'\r' : L'\x1b');
				return;
			}
			// (the game has no Ctrl+Shift+F, and this works over its screens and popups too)
			if (ctrl && shift && !alt && k == 'F')
			{
				showFrameRate = !showFrameRate;
				return;
			}
			if (wasdToggle(k, shift, ctrl, alt, wasdPan))
			{
				wasdPan = !wasdPan;
				wasdToggled = wasdPan;
				wasdNoteUntil = std::chrono::steady_clock::now() + std::chrono::seconds(2);
				return;
			}
			// (the game has no Ctrl+Shift+E)
			if (ctrl && shift && !alt && k == 'E')
			{
				autoEndTurn = !autoEndTurn;
				autoEndTurnToggled = autoEndTurn;
				autoEndTurnNoteUntil = std::chrono::steady_clock::now() + std::chrono::seconds(3);
				return;
			}
			if (k != key::Shift && k != key::Control && k != key::Menu)
				++inputs;
			// Esc with the right button held: the way shown is let go, and the button's release orders nothing (as the original's).
			if (k == key::Escape && pathing)
			{
				pathing = false;
				pathCancelled = true;
				path = {};
				return;
			}
			if (uiTakesKeys && !ctrl && !alt && uiKey(k, shift))
				return;
			// (W A S D panning: the press is the map's, not the game's hotkey)
			if (wasdPans(k, wasdState()))
				return;
			// Playing, the game takes the keys (its hotkeys, Esc too: Ctrl+S saves, Ctrl+B bares the
			// map, Home goes to the next city); only Ctrl+Shift+S, a screenshot, is the window's own. (Not the
			// fog of war, V: it showed the whole map; in the original Ctrl+V does nothing, seen on
			// Windows, testgames/shots/pn50-feedback2/d1.) Not G or F: BtS binds Ctrl+G to
			// Go To Type (CIV4InterfaceModeInfos.xml, INTERFACEMODE_GO_TO_TYPE) and Ctrl+F to Build Fort
			// (CIV4BuildInfos.xml, BUILD_FORT); the window's grid and feature toggles keep them only when
			// not playing. Nor I or U: Ctrl+I makes the game's interface small ("Press [CTRL + I] to play
			// with a minimized interface", CIV4GameText_Strategy.xml), and Ctrl+U is left to the scripts.
			const bool viewKey = ctrl && !alt && shift && k == 'S';
			if (playing && !viewKey)
			{
				if (k != key::Shift && k != key::Control && k != key::Menu)
					keys.push_back({ k, shift, ctrl, alt });
				return;
			}
			switch (k)
			{
			case key::Space: running = !running; break;
			case 'N': turnRequest = true; break;
			case 'G': o.grid = !o.grid; break;
			case 'B': o.borders = !o.borders; break;
			case 'F': o.features = !o.features; break;
			case 'I': o.improvements = !o.improvements; break;
			case 'U': o.units = !o.units; break;
			case 'C': o.cities = !o.cities; break;
			case 'L': o.banners = !o.banners; break;
			case 'V': fogWanted = !fogWanted; updateFog(); break;
			case 'P': o.flags = !o.flags; break;
			case key::Home: showWholeMap(); break;
			case 'S':
			{
				SYSTEMTIME t;
				GetLocalTime(&t);
				saveScreenshot(screenshotFolder /
					std::format("openciv4-{:04}{:02}{:02}-{:02}{:02}{:02}.png", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond));
				break;
			}
			case key::Escape: open = false; break;
			}
			updateTitle();
		}

		void onMouseMove(int x, int y)
		{
			mouseX = x;
			mouseY = y;
			popup.hover(x, y);
			ui.hover(x, y);
			if (sliderDrag)
			{
				if (const int item = ui.pressed(); item >= 0)
					uiClicks.push_back({ item, false, false, false, false, x, y, true });
			}
			else if (ui.barHeld())
				ui.holdBar(x, y);
			else if (popup.gripHeld())
				popup.dragGrip(y);
			else if (minimapDrag)
				jumpFromMinimap(std::clamp(x, int(minimapRect[0]), int(minimapRect[2])), std::clamp(y, int(minimapRect[1]), int(minimapRect[3])));
			else if (panning)
			{
				if (const auto g = groundAt(x, y, anchor.z))
				{
					camera.target = camera.target + (anchor - *g);
					keepOnMap();
				}
			}
			else if (orbiting && !cityView) // (the city screen's camera holds)
			{
				yaw -= float(x - lastX) * 0.005f;
				tilt += float(y - lastY) * 0.005f;
				updatePitch();
			}
			lastX = x;
			lastY = y;
			updateTitle();
		}

		Modifiers scriptHeld; // (held by a scripted click, besides the keyboard's)
		void onButton(bool left, bool down, int x, int y)
		{
			Modifiers mods = heldModifiers();
			mods.shift |= scriptHeld.shift, mods.ctrl |= scriptHeld.ctrl, mods.alt |= scriptHeld.alt;
			lastX = x;
			lastY = y;
			// Both buttons held on the map while playing: it follows the mouse (seen in the original on
			// Windows, its ground staying under the mouse: CyCamera's position after such a drag, and
			// none after one with the left button alone, testgames/shots/pn50-feedback2/s21.sh). No
			// click and no order comes of either button then.
			if (down && playing && !cityView && !popup.active() && (mapHeld || bothLast))
			{
				pathing = orbiting = mapHeld = bothLast = false;
				path = {};
				firstClick.reset();
				bothPan = true;
				const auto g = groundAt(x, y, camera.target.z);
				panning = g.has_value();
				if (g)
					anchor = *g;
				return;
			}
			if (!down && std::exchange(bothPan, false))
			{
				panning = false;
				bothLast = true;
				return;
			}
			if (!down && std::exchange(bothLast, false))
			{
				SDL_CaptureMouse(false);
				return;
			}
			mapHeld = bothLast = false;
			if (down)
			{
				downX = x;
				downY = y;
				downLeft = left;
				pathCancelled = false;
				if (!left || buttonClicks < 2)
					firstClick.reset(); // (no double click: what the last click was on is forgotten)
			}
			// On a popup: its buttons.
			if (down && popup.contains(x, y))
			{
				// (its list's grip follows the mouse while held)
				if (left && popup.pressGrip(x, y))
					SDL_CaptureMouse(true);
				else
				{
					downOnPopup = true;
					if (left)
						popup.press(x, y); // (a choice shows pressed while held)
				}
				return;
			}
			if (!down && popup.gripHeld())
			{
				SDL_CaptureMouse(false);
				popup.releaseGrip();
				return;
			}
			// Elsewhere a popup leaves nothing a press, as the original's (Wine, the plain game and BUG
			// alike, the build, research and civic questions: the map, its minimap, the main
			// interface's buttons, End Turn, the action bar): only a screen of its own over the map
			// takes clicks. (a release still ends what was held before it came)
			if (down && popup.active() && !(ui.active() && ui.solid(x, y, false)))
				return;
			// On the main interface's minimap: the camera goes there (and follows while held), as the
			// original's (where the team's map is not centred yet, the minimap and the camera's leash
			// keep the map's edges hidden).
			if (down && left && !popup.active() && ui.active() && onMinimap(x, y) && ui.onMainMinimap(x, y))
			{
				SDL_CaptureMouse(true);
				minimapDrag = true;
				jumpFromMinimap(x, y);
				return;
			}
			// On the game's screens: theirs (a click on a widget, or nothing for the map).
			if (down && ui.active() && ui.solid(x, y)) // (a popup up too: both take clicks, as the original's)
			{
				downOnUi = true;
				ui.press(x, y, !left);
				// (a slider is set where it is pressed, and follows the mouse while held)
				if (const int item = ui.pressed(); left && item >= 0 && ui.items()[size_t(item)].kind == UiItem::Kind::Slider &&
					ui.items()[size_t(item)].enabled)
				{
					sliderDrag = true;
					SDL_CaptureMouse(true);
					uiClicks.push_back({ item, false, mods.shift, mods.ctrl, mods.alt, x, y });
				}
				// (a scroll bar is held: its arrows and shaft step, its grip follows the mouse, until let go)
				else if (left)
				{
					ui.pressBar(x, y);
					if (ui.barHeld())
						SDL_CaptureMouse(true);
				}
				return;
			}
			if (!down && (std::exchange(sliderDrag, false) || ui.barHeld()))
			{
				SDL_CaptureMouse(false);
				ui.releaseBar();
				downOnUi = false;
				ui.release(x, y, mods.shift, mods.ctrl, mods.alt);
				return;
			}
			if (!down && std::exchange(downOnUi, false))
			{
				if (std::abs(x - downX) + std::abs(y - downY) < 5)
					if (const auto click = ui.release(x, y, mods.shift, mods.ctrl, mods.alt))
						uiClicks.push_back(*click);
				return;
			}
			// On the action bar: its buttons.
			if (down && left && actionAt(x, y) >= 0)
			{
				downOnActions = true;
				return;
			}
			if (!down && std::exchange(downOnActions, false))
			{
				if (const int a = actionAt(x, y); a >= 0 && std::abs(x - downX) + std::abs(y - downY) < 5)
					actionClick = a;
				return;
			}
			if (!down && std::exchange(downOnPopup, false))
			{
				if (downLeft && std::abs(x - downX) + std::abs(y - downY) < 5) // (button up messages do not say which)
					popup.click(x, y);
				popup.release();
				return;
			}
			// The right button held while playing shows the way there; let go, the units go there.
			if (!down && std::exchange(pathCancelled, false))
			{
				SDL_CaptureMouse(false);
				panning = orbiting = minimapDrag = false;
				return;
			}
			if (!down && std::exchange(pathing, false))
			{
				SDL_CaptureMouse(false);
				panning = orbiting = minimapDrag = false;
				mouseX = x;
				mouseY = y;
				if (!popup.active())
					if (const auto p = hoveredPlot(); p.first >= 0)
						clicks.push_back({ p.first, p.second, true, mods.shift, mods.ctrl, mods.alt, false });
				path = {};
				return;
			}
			// On the city screen the camera holds, as the original's: a left drag there is a click
			// where it was pressed (its plot is worked or let go, as the original's).
			if (!down && cityView && downLeft)
				x = downX, y = downY;
			if (!down && playing && !popup.active() && std::abs(x - downX) + std::abs(y - downY) < 5 && !onMinimap(x, y))
			{
				// A click, not a drag: the plot under it is the host's.
				mouseX = x;
				mouseY = y;
				// (a city's bar is over the figures: a click on it is on its city)
				const bool onBar = view->cityBarAt(float(x), float(y)).has_value();
				const auto figure = onBar ? std::nullopt : figureUnder(x, y);
				const auto first = std::exchange(firstClick, std::nullopt);
				if (downLeft && buttonClicks >= 2 && first)
				{
					// The second click of a double click: on what the first was on (the city, its bar,
					// a figure), whatever moved under the mouse in between (the camera, figures, the bar).
					MapWindow::PlotClick c = *first;
					c.shift = mods.shift, c.ctrl = mods.ctrl, c.alt = mods.alt;
					c.twice = true;
					clicks.push_back(c);
				}
				else if (const auto p = figure ? *figure : hoveredPlot(); p.first >= 0)
				{
					clicks.push_back({ p.first, p.second, !downLeft, mods.shift, mods.ctrl, mods.alt, figure.has_value() });
					clicks.back().twice = buttonClicks >= 2;
					clicks.back().onCityBar = onBar;
					if (downLeft && buttonClicks < 2)
						firstClick = clicks.back();
				}
			}
			if (down)
			{
				SDL_CaptureMouse(true);
				if (left && onMinimap(x, y))
				{
					minimapDrag = true;
					jumpFromMinimap(x, y);
				}
				else if (left)
				{
					// (the city screen's camera holds: no pan there, as the original's)
					const auto g = cityView ? std::optional<Vec3>{} : groundAt(x, y, camera.target.z);
					panning = g.has_value() && (!playing || leftDragPan);
					if (g)
						anchor = *g;
				}
				else if (playing && !mods.ctrl)
					pathing = true;
				else
					orbiting = !cityView;
				mapHeld = !minimapDrag;
			}
			else
			{
				SDL_CaptureMouse(false);
				panning = orbiting = minimapDrag = false;
			}
		}

		void onWheel(int delta)
		{
			// (while a popup is up the wheel scrolls it wherever the mouse is, as the original's;
			// a screen of its own over the map keeps its own)
			if (popup.active() && !(ui.active() && ui.solid(mouseX, mouseY, false)))
			{
				popup.wheel(mouseX, mouseY, delta, true);
				return;
			}
			if (popup.wheel(mouseX, mouseY, delta))
				return;
			// On the screens: what scrolls there, else nothing (the map only zooms where it shows).
			if (!popup.active() && ui.active() && ((!busy && uiWheel && uiWheel(mouseX, mouseY, delta)) || ui.solid(mouseX, mouseY)))
				return;
			// Ctrl with the wheel over the map: the plot's units one by one, as comma (down) and
			// period (up) do (CONTROL_PREVUNIT / CONTROL_NEXTUNIT), not a zoom. Hint "Hold down the
			// [CTRL] key and spin the mouse-wheel to cycle through units on the same plot"; seen in
			// Wine (backlog #113: down, down, up gave the same units as comma, comma, period).
			if (playing && !popup.active() && heldModifiers().ctrl)
			{
				keys.push_back({ delta < 0 ? key::Comma : key::Period, false, false, false });
				return;
			}
			zoomBy(float(delta) / 120);
		}

		// The camera closer by so many notches of the wheel.
		// (the camera glides there, as the game's does: easeZoom each frame)
		void zoomBy(float notches)
		{
			if (cityView)
				return; // (the city screen's camera holds: the wheel does not zoom there, as the original's)
			// (Seen in the original, CyCamera.GetZoom after each notch, on maps of 150x104 and 84x52:
			// a notch is 0.043 of the zoom, whose square goes evenly from the closest distance to the
			// farthest. The camera never rests round where the globe view starts, from 5708 to 6729
			// with the data's 6400: a notch that would end there ends on its other side.)
			const float least = closestZoom(), range = std::max(farthestZoom() - least, 1.0f), globe = view->map().globeDistance;
			const float inner = globe * (5708 / 6400.0f), outer = globe * (6729 / 6400.0f);
			float d = zoomTo > 0 ? zoomTo : camera.distance;
			for (float left = std::abs(notches); left > 0; left -= 1)
			{
				const float zoom = std::sqrt(std::max(d - least, 0.0f) / range) - std::copysign(std::min(left, 1.0f), notches) * 0.043f;
				const float to = std::clamp(least + zoom * std::max(zoom, 0.0f) * range, least, least + range);
				d = to > inner && to < outer + 0.5f && outer < least + range ? (notches < 0 ? outer : inner) : to;
			}
			zoomTo = d;
			zoomEase = 0.195f; // (the same samples: after the wheel and after the zoom keys)
		}

		// Page Up and Page Down held: 0.5 of the zoom a second, in and out (the game's hint: "use the
		// mouse wheel or [PAGE UP] and [PAGE DOWN] to zoom the camera in and out"; the speed from
		// CyCamera.GetZoom in the original, five holds of 0.4 to 0.8 s).
		void zoomKeys(bool in, bool out, float dt)
		{
			if (in != out)
				zoomBy((in ? 1.0f : -1.0f) * 0.5f / 0.043f * dt);
		}

		void easeZoom(float dt)
		{
			if (zoomTo <= 0)
				return;
			const float k = 1 - std::exp(-dt / zoomEase);
			camera.distance += (zoomTo - camera.distance) * k;
			if (std::abs(zoomTo - camera.distance) < 0.5f)
				camera.distance = zoomTo, zoomTo = 0;
			updatePitch();
		}

		WasdState wasdState() const
		{
			const auto [shift, ctrl, alt] = heldModifiers();
			return { wasdPan, popup.active() || uiTakesKeys || talking, shift, ctrl, alt, (SDL_GetModState() & SDL_KMOD_GUI) != 0 };
		}

		void handleHeldKeys(float dt)
		{
			// (the city screen's camera holds: no arrows, edge or turn there, as the original's; the
			// arrows are the game's keys there, Left and Right the previous and next city)
			if (!window || SDL_GetKeyboardFocus() != window || cityView)
				return;
			const auto held = keyHeld;
			const float speed = camera.distance * 0.9f * dt;
			const Vec3 forward{ -std::cos(camera.yaw), -std::sin(camera.yaw), 0 }, right{ -std::sin(camera.yaw), std::cos(camera.yaw), 0 };
			Vec3 move{};
			// (once the keyboard chooses in a menu or a popup, the arrows are its, not the map's)
			// (with Ctrl they turn the camera: the game's CONTROL_ISOMETRIC_CAMERA_LEFT/RIGHT)
			// (nor in a talk with a leader: the map holds there, seen in the original on Windows)
			// (with the option Mac keys, Option+arrows move the units, the numpad's: KeyMap.h)
			const bool arrows = !(popup.active() && popup.keyboardChoice()) && !uiKeysChoose() && !held(key::Control) && !(macKeys() && held(key::Menu)) && !talking;
			if (arrows && held(key::Up))
				move += forward;
			if (arrows && held(key::Down))
				move += forward * -1;
			if (arrows && held(key::Right))
				move += right;
			if (arrows && held(key::Left))
				move += right * -1;
			if (arrows)
				zoomKeys(held(key::Prior), held(key::Next), dt);
			// W A S D as the arrows, when the option is on (and the letter alone).
			if (const WasdState wasd = wasdState(); wasdPans('W', wasd))
			{
				if (held('W'))
					move += forward;
				if (held('S'))
					move += forward * -1;
				if (held('D'))
					move += right;
				if (held('A'))
					move += right * -1;
			}
			// The mouse at the window's edge scrolls the map that way, as the original's does.
			if (float fx = 0, fy = 0; edgeScroll && !popup.active() && SDL_GetMouseFocus() == window)
			{
				SDL_GetMouseState(&fx, &fy);
				const float density = SDL_GetWindowPixelDensity(window);
				const EdgeScrollMove e = edgeScrollMove(true, int(fx * density), int(fy * density), int(renderer->width()), int(renderer->height()));
				if (e.y)
					move += forward * float(e.y);
				if (e.x)
					move += right * float(e.x);
			}
			if (move.x != 0 || move.y != 0)
			{
				camera.target = camera.target + move * speed;
				keepOnMap();
			}
			// (playing, the letters are the game's, with Ctrl too: Ctrl+E is the espionage screen,
			// CIV4ControlInfos.xml; the camera turns with Ctrl and the arrows there)
			if (playing)
				return;
			if (const int turn = int(held('Q')) - int(held('E')))
			{
				yaw += float(turn) * dt * 1.2f;
				updatePitch();
			}
		}

		// The heads of the screens' items: made for those new, gone with their items; the
		// attitude they are given, the gestures asked of them since.
		void syncHeads()
		{
			for (auto& [nif, h] : heads)
				h.used = false;
			for (const auto& it : ui.items())
			{
				if (it.kind != UiItem::Kind::Leaderhead || it.texture.empty())
					continue;
				Head& h = heads[it.texture];
				if (!h.head)
					h.head = std::make_unique<Leaderhead>(*renderer, resolver, it.texture, it.texture2, it.leaderBackground);
				h.used = true;
				if (it.attitude >= 0 && it.attitude != h.attitude)
				{
					h.attitude = it.attitude;
					h.head->setAttitude(it.attitude);
				}
				if (it.actionSerial != h.serial)
				{
					h.serial = it.actionSerial;
					h.head->perform(it.action);
				}
			}
			std::erase_if(heads, [](const auto& e) { return !e.second.used; });
			for (auto& [key, m] : models)
				m.used = false;
			for (const auto& it : ui.items())
			{
				if (it.kind == UiItem::Kind::Flag && !it.flagNif.empty())
				{
					// A player's flag: its era's flag model waving, its cloth the decal in the
					// player's colours (as the map's flags).
					Shown& m = models[modelKey(it)];
					if (!m.view)
					{
						const bool white = it.texture.starts_with("opaque:");
						if (const ButtonArt::Icon* cloth = art.flag(white ? it.texture.substr(7) : it.texture, it.color, it.flagSecondary, white))
						{
							m.decal = renderer->createMipmapped(cloth->width, cloth->height, cloth->bgra);
						}
						m.view = std::make_unique<ModelView>(*renderer, resolver, it.flagNif, it.flagKfm, 0.0f, 0.0f, 1.0f, true, std::string(), m.decal.get());
						m.view->frameAsFlag();
					}
					m.used = true;
					continue;
				}
				if (it.kind != UiItem::Kind::Model || it.texture.empty())
					continue;
				Shown& m = models[modelKey(it)];
				if (!m.view)
				{
					m.view = std::make_unique<ModelView>(*renderer, resolver, it.texture, it.texture2, it.modelTilt, it.modelTurn, it.modelScale, it.modelAnimated,
						it.modelLayers, nullptr, it.modelScene, false, it.modelSceneView, it.modelClip);
					if (m.view && !it.modelShadow.empty())
						m.view->setShadow(resolver, it.modelShadow, it.modelShadowNode, it.modelShadowScale);
				}
					if (m.view && it.modelColor[0] >= 0)
						m.view->setTeamColor({ it.modelColor[0], it.modelColor[1], it.modelColor[2] });
				m.used = true;
			}
			std::erase_if(models, [](const auto& e) { return !e.second.used; });
			for (auto& [file, p] : movies)
				p.used = false;
			for (const auto& it : ui.items())
			{
				if (it.kind != UiItem::Kind::Movie || it.texture.empty())
					continue;
				Playing& p = movies[it.texture];
				if (!p.movie)
				{
					const auto at = resolver.locate(it.texture);
					p.movie = std::make_unique<media::Movie>(at ? at->file : std::filesystem::path());
				}
				p.used = true;
			}
			std::erase_if(movies, [&](const auto& e) {
				if (e.second.used)
					return false;
				if (e.second.voice && stopMovieSound)
					stopMovieSound(e.second.voice);
				return true;
			});
		}

		// A movie: black until it can start, then the picture of the time since, as large as fits.
		void drawMovie(const UiItem& it)
		{
			overlay->rect(it.x0, it.y0, it.x1, it.y1, { 0, 0, 0 }, it.alpha);
			const auto at = movies.find(it.texture);
			if (at == movies.end())
				return;
			Playing& p = at->second;
			if (!p.done && p.movie->finished())
			{
				p.done = true;
				moviesDone.push_back(it.texture);
			}
			if (!p.movie->ready())
				return;
			const auto now = std::chrono::steady_clock::now();
			if (!p.start)
			{
				p.start = now;
				if (const auto sound = p.movie->sound(); sound && playMovieSound)
					p.voice = playMovieSound(sound);
			}
			const media::Movie::Frame* f = p.movie->frameAt(std::chrono::duration<double>(now - *p.start).count());
			if (!f || !f->width || !f->height)
				return;
			const float w = it.x1 - it.x0, h = it.y1 - it.y0, s = std::min(w / float(f->width), h / float(f->height));
			const float cx = (it.x0 + it.x1) / 2, cy = (it.y0 + it.y1) / 2, fw = float(f->width) * s / 2, fh = float(f->height) * s / 2;
			overlay->image(std::hash<std::string>{}(it.texture), f->bgra, f->width, f->height, f->number, cx - fw, cy - fh, cx + fw, cy + fh, it.alpha);
		}

		// Each head drawn into its picture, as large as its item.
		void renderHeads()
		{
			for (auto& [nif, h] : heads)
				h.bitmap = nullptr;
			for (const auto& it : ui.items())
				if (it.kind == UiItem::Kind::Leaderhead)
					if (const auto at = heads.find(it.texture); at != heads.end() && at->second.head->loaded() && !at->second.bitmap)
						at->second.bitmap = at->second.head->render(uint32_t(std::max(1.0f, (it.x1 - it.x0) * overlay->scale())), uint32_t(std::max(1.0f, (it.y1 - it.y0) * overlay->scale())));
			for (auto& [key, m] : models)
				m.bitmap = nullptr;
			for (const auto& it : ui.items())
				if (it.kind == UiItem::Kind::Model || (it.kind == UiItem::Kind::Flag && !it.flagNif.empty()))
					if (const auto at = models.find(modelKey(it)); at != models.end() && at->second.view->loaded() && !at->second.bitmap)
						at->second.bitmap = at->second.view->render(uint32_t(std::max(1.0f, (it.x1 - it.x0) * overlay->scale())), uint32_t(std::max(1.0f, (it.y1 - it.y0) * overlay->scale())));
		}

		// The camera of a plot's picture: on the plot's middle, at its ground, from the south (as
		// the map starts), twice the script's distance away (the engine's units: 180 a plot).
		Camera insetCamera(const UiItem& it, float aspect) const
		{
			const float s = view->plotSize();
			Camera c;
			c.target = { (float(it.plotX) + 0.5f) * s, (float(it.plotY) + 0.5f) * s, 0 };
			if (hexMap())
				c.target = { centreX(it.plotX, it.plotY), centreY(it.plotX, it.plotY), 0 };
			c.target.z = view->groundHeight(c.target.x, c.target.y);
			c.yaw = kInsetYaw;
			c.pitch = kInsetPitch;
			c.distance = std::max(it.plotDistance, 1.0f) / 180.0f * s * kInsetDistanceScale;
			const float diagonal = std::clamp(view->map().cameraFov, 10.0f, 120.0f) * 3.14159265f / 180;
			c.fovY = 2 * std::atan(std::tan(diagonal / 2) / std::hypot(aspect, 1.0f));
			c.centreUp = 0.5f;
			return c;
		}

		// The minimaps' ground: the map from straight above, drawn when it changed (the main
		// interface's, turned as its minimap is, and a screen's, the whole map as it lies).
		struct MinimapGround { OffscreenTarget target; uint64_t key = 0; } minimapGround[2];
		static constexpr uint32_t kMinimapSize = 512; // (GlobalDefines.xml's MINIMAP_RENDER_SIZE)

		void renderMinimapGround()
		{
			if (view->empty() || view->map().width <= 0)
				return;
			for (const bool whole : { false, true })
			{
				if (whole && (!screenMinimap.terrain || !screenMinimap.wholeMap))
					continue;
				MinimapGround& g = minimapGround[whole];
				const uint64_t key = view->minimapGroundKey(whole);
				if (g.key == key && g.target.color)
					continue;
				g.key = key;
				const float aspect = float(view->map().height) / float(view->map().width);
				const uint32_t w = aspect <= 1 ? kMinimapSize : uint32_t(float(kMinimapSize) / aspect), h = aspect <= 1 ? uint32_t(std::ceil(float(kMinimapSize) * aspect)) : kMinimapSize; // (never wider than the map: black would show beside it)
				renderer->setGlobe({}); // (flat)
				renderer->beginInset(g.target, w, h, view->minimapCamera(whole), { 0, 0, 0 });
				view->drawMinimapGround();
				renderer->endInset();
			}
		}

		// Each plot's picture drawn into its target, as large as its item (before the frame's own
		// map, so that what the map view keeps of its last draw is the frame's).
		void renderInsets()
		{
			for (auto& [key, in] : insets)
				in.used = in.drawn = false;
			if (!ui.active() || view->empty())
			{
				insets.clear();
				return;
			}
			for (const auto& it : ui.items())
			{
				if (it.kind != UiItem::Kind::Plot || it.plotX < 0 || it.plotY < 0)
					continue;
				Inset& in = insets[insetKey(it)];
				in.used = true;
				const uint32_t w = uint32_t(std::max(1.0f, (it.x1 - it.x0) * overlay->scale()));
				const uint32_t h = uint32_t(std::max(1.0f, (it.y1 - it.y0) * overlay->scale()));
				renderer->setGlobe({}); // (flat)
				renderer->beginInset(in.target, w, h, insetCamera(it, float(w) / float(h)), { 0, 0, 0 });
				view->drawInset();
				renderer->endInset();
				in.drawn = true;
			}
			std::erase_if(insets, [](const auto& e) { return !e.second.used; });
		}

		bool drawHead(const UiItem& it)
		{
			if (it.kind == UiItem::Kind::Plot)
			{
				const auto at = insets.find(insetKey(it));
				if (at == insets.end() || !at->second.drawn || !at->second.target.color)
					return false;
				overlay->bitmap(at->second.target.color.get(), it.x0, it.y0, it.x1, it.y1, it.alpha);
				return true;
			}
			if (it.kind == UiItem::Kind::Movie)
			{
				drawMovie(it);
				return true;
			}
			if (it.kind == UiItem::Kind::Model || it.kind == UiItem::Kind::Flag)
			{
				const auto m = models.find(modelKey(it));
				if (m == models.end() || !m->second.bitmap)
					return false;
				overlay->bitmap(m->second.bitmap, it.x0, it.y0, it.x1, it.y1, it.alpha);
				return true;
			}
			const auto at = heads.find(it.texture);
			if (at == heads.end() || !at->second.bitmap)
				return false;
			overlay->bitmap(at->second.bitmap, it.x0, it.y0, it.x1, it.y1, it.alpha);
			return true;
		}

		// The map, the cities' banners and the status lines.
		void render()
		{
			renderMinimapGround();
			renderer->setGlobe({});
			view->renderFarGround();
			renderInsets();
			const GlobeShape g = globeShape();
			renderer->setGlobe(g);
			fitFov();
			// (beyond the map: black, as the original draws past a flat map's edge, before and after
			// the team's map is centred)
			// (a movie playing with the Movie Quality low: no map behind it, black, as the original)
			const bool mapShown = !(lowMovieQuality && !movies.empty());
			renderer->beginFrame(camera, Vec3{ 0, 0, 0 });
			view->options.cityScreen = cityView;
			view->options.yields = cityView || layers.yields;
			view->options.battleZoom = battleView;
			// (the main interface's action buttons, BottomButtonContainer in CvMainInterface.py:
			// yResolution - 113 to the bottom)
			view->options.bottomPanel = ui.active() && !cityView ? 113.0f : 0.0f;
			if (mapShown)
				view->draw();
			else
				renderer->pass(); // (cleared, black, though nothing is drawn)
			renderer->endFrame();
			syncHeads();
			renderHeads();
			if (!overlay->begin())
				return;
			if (mapShown)
			{
				view->options.selectedBars = selectedCities;
				view->options.hoveredBar = onCityBar() && !overInterface() && !popup.active() ? hoveredPlot() : std::pair{ -1, -1 };
				drawMarks();
				drawLayers();
				// Keep city banners legible over yield icons and resource pins (#162).
				view->drawOverlay(*overlay);
				// The unit layer's bubbles (CvPlayer::getUnitLayerColors' indicators): the same two shapes, not
				// flashing (seen in the original on Windows: testgames/shots/pn50-feedback2/m-all, m-dom, m-enemy).
				if (layers.units && !layers.bare && !cityView)
					drawPlaces(unitPlaces, false);
				drawPlaces(messagePlaces, true);
				drawPath();
			}
			if (ui.active())
			{
				// The game's own interface: it has the status, the scores, the unit's buttons.
				minimapRect[0] = minimapRect[1] = minimapRect[2] = minimapRect[3] = 0;
				ui.draw(*overlay, [&](float x0, float y0, float x1, float y1, bool screen) {
					if (screen)
						drawScreenMinimap(x0, y0, x1, y1);
					else
						drawMinimap(x0, y0, x1, y1, false);
				}, clock,
					[&](const UiItem& it) { return drawHead(it); },
					// (the top messages: over the main interface, under the game's screens, as the original)
					[&] { drawMessages(); });
			}
			else
			{
				const std::wstring top = widen(status), state = playing ? std::wstring(L"click: select, right click: go, Enter: end turn")
					: running ? L"AI playing  (Space: pause)" : L"paused  (Space: run, N: next turn)";
				const float w = std::max(overlay->width(top, 15, true), overlay->width(state, 12)) + 24;
				overlay->rect(8, 8, 8 + w, 56, { 0.05f, 0.06f, 0.08f }, 0.7f, 6);
				overlay->text(top, 20, 13, 15, { 1, 0.92f, 0.7f }, 1, true);
				overlay->text(state, 20, 34, 12, { 0.85f, 0.88f, 0.95f });
				if (const auto p = hoveredPlot(); p.first >= 0)
					overlay->text(std::format(L"plot {}, {}", p.first, p.second), 12, overlay->screenHeight() - 26, 12, { 0.9f, 0.9f, 0.9f });
				drawScores();
				const float mw = 240, sw = overlay->screenWidth(), sh = overlay->screenHeight();
				drawMinimap(sw - 12 - mw, sh - 12 - mw, sw - 12, sh - 12, true);
				drawInfo();
				drawActions();
				drawMessages();
			}
			if (!popup.active())
				drawPlotHelp();
			popup.draw(*overlay, busy ? std::function<std::string(int)>{} : popupHelp);
			if (showFrameRate)
				drawFrameRate();
			if (std::chrono::steady_clock::now() < wasdNoteUntil)
				drawWasdNote();
			else if (std::chrono::steady_clock::now() < autoEndTurnNoteUntil)
				drawAutoEndTurnNote();
			drawPadPointer();
			if (const bool shown = padDevice.mouseCursorShown(); shown != mouseCursorShown)
			{
				mouseCursorShown = shown;
				shown ? SDL_ShowCursor() : SDL_HideCursor();
			}
			overlay->end();
		}

		// Under the interface's top left corner, over everything.
		void drawFrameRate()
		{
			const std::wstring text = frameStats.ready() ?
				std::format(L"{} FPS, worst {} ms", std::lround(frameStats.fps()), std::lround(frameStats.worstMs())) : std::wstring(L"Measuring...");
			const float size = 13, x = 8, y = 76, width = overlay->width(text, size, true);
			overlay->rect(x, y, x + width + 14, y + 23, { 0.03f, 0.04f, 0.06f }, 0.75f, 4);
			overlay->text(text, x + 7, y + 4, size, { 1, 1, 1 }, 1, true);
		}

		// Ctrl+Shift+W's answer, at the top in the middle for a moment.
		void drawWasdNote()
		{
			const std::wstring text = wasdPan ? L"W A S D pan the map (Ctrl+Shift+W: off)" : L"W A S D are the game's hotkeys again (the options' Game tab: pan)";
			const float size = 13, width = overlay->width(text, size, true), x = (overlay->screenWidth() - width) / 2 - 7, y = 76;
			overlay->rect(x, y, x + width + 14, y + 23, { 0.03f, 0.04f, 0.06f }, 0.75f, 4);
			overlay->text(text, x + 7, y + 4, size, { 1, 1, 1 }, 1, true);
		}

		// Ctrl+Shift+E's answer, where the W A S D one goes.
		void drawAutoEndTurnNote()
		{
			const std::wstring text = autoEndTurn ? L"Idle turns end by themselves: a key or click keeps the turn (Ctrl+Shift+E: off)" : L"Idle turns wait for Enter again (Ctrl+Shift+E: on)";
			const float size = 13, width = overlay->width(text, size, true), x = (overlay->screenWidth() - width) / 2 - 7, y = 76;
			overlay->rect(x, y, x + width + 14, y + 23, { 0.03f, 0.04f, 0.06f }, 0.75f, 4);
			overlay->text(text, x + 7, y + 4, size, { 1, 1, 1 }, 1, true);
		}

		// The globe view on a map that wraps: the map on a sphere under the point looked at, of
		// radius 0.7087 x the map's height at the equator, 1.1057 x its curve from south to north,
		// the map 1.198 x as wide (measured in the original: GlobeBend.h), bent into it from
		// DF_GLOBE_MORPH's first distance to its last (CIV4DetailManager.xml). A map that doesn't
		// wrap stays flat (seen in Wine: a flat map from above).
		GlobeShape globeShape() const
		{
			const Vec3 size = view->worldSize();
			const MapSnapshot& m = view->map();
			if (!m.wrapX || !m.minimapCentered || size.y <= 0)
				return {};
			const float from = m.globeMorphFrom, to = std::max(m.globeMorphTo * farthestZoom(), from + 1);
			const float morph = std::clamp((camera.distance - from) / (to - from), 0.0f, 1.0f);
			if (morph <= 0)
				return {};
			// (hexagons: the world is 0.866 as high as its rows of plots. The globe's size goes by the
			// rows, as if they were a plot apart, so that a map covers as much of the globe from west
			// to east as the square map does, 156 degrees, and not 180)
			const float high = globeHeight();
			return { camera.target.x, camera.target.y, 0.7087f * high, size.x, size.y / 2, morph, 1.1057f * high, 1.198f };
		}

		// A point of the map's ground on the screen (the copy nearest the camera on a wrapping
		// map, or where the globe bends it); false behind the camera or round the globe's far side.
		// depth, if given, is the point's distance in front of the camera (along its view).
		bool groundToScreen(float wx, float wy, float lift, float& sx, float& sy, float* depth = nullptr) const
		{
			const GlobeShape g = globeShape();
			if (const Vec3 size = view->worldSize(); g.radius <= 0 && view->map().wrapX && size.x > 0)
				while (std::abs(wx - camera.target.x) > size.x / 2)
					wx += wx < camera.target.x ? size.x : -size.x;
			GlobePoint p{ wx, wy, view->groundHeight(wx, wy) + lift };
			if (g.radius > 0)
			{
				const Vec3 eye = camera.eye();
				if (!globeFacing(g, p, { eye.x, eye.y, eye.z }))
					return false;
				p = globeBend(g, p);
			}
			XMFLOAT4 c;
			XMStoreFloat4(&c, XMVector4Transform(XMVectorSet(p.x, p.y, p.z, 1), viewProjection()));
			if (c.w <= 0)
				return false;
			sx = (c.x / c.w * 0.5f + 0.5f) * overlay->screenWidth();
			sy = (0.5f - c.y / c.w * 0.5f) * overlay->screenHeight();
			if (depth)
				*depth = c.w;
			return true;
		}

		// A point on the plots' sides to the screen: where the borders and the grid draw it
		// (hexagons: the true sides bent with the ground, MapView::sidePoint; squares: the point
		// itself). For the marks that stand on the plots' sides.
		bool sideToScreen(float wx, float wy, float lift, float& sx, float& sy) const
		{
			const auto [bx, by] = view->sidePoint(wx, wy);
			return groundToScreen(bx, by, lift, sx, sy);
		}

		// A plot's outline on the screen as the borders draw its sides (hexagons): each side in
		// pieces, so that it follows the bend. False if a point of it is off the screen.
		bool hexSidesToScreen(int x, int y, float lift, std::vector<std::array<float, 2>>& shape, std::array<size_t, 7>* cornerAt = nullptr) const
		{
			std::array<PlotGrid::Point, 6> corners;
			const int count = grid().corners(x, y, corners);
			constexpr int kParts = 3;
			shape.clear();
			for (int k = 0; k < count; ++k)
			{
				const PlotGrid::Point a = corners[size_t(k)], b = corners[size_t((k + 1) % count)];
				if (cornerAt)
					(*cornerAt)[size_t(k)] = shape.size();
				for (int i = 0; i < kParts; ++i)
				{
					const float t = float(i) / kParts;
					float sx = 0, sy = 0;
					if (!sideToScreen(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, lift, sx, sy))
						return false;
					shape.push_back({ sx, sy });
				}
			}
			if (cornerAt)
				(*cornerAt)[size_t(count)] = shape.size();
			return true;
		}

		// A bordered plot as the original draws its area borders (Art/Terrain/PlotTextures/
		// AreaBorder.dds): along each edge the next plot is not of the set, a bright line with
		// rounded corners where two such edges meet and a soft glow inside it; over the plot, a
		// faint fill and thin diagonal lines.
		void drawHatched(const MapWindow::PlotMarks::Mark& m, const std::set<std::pair<int, int>>& set, float S)
		{
			const auto& map = view->map();
			const auto in = [&](int dx, int dy) {
				int nx = m.x + dx;
				if (map.wrapX)
					nx = (nx + map.width) % map.width;
				return set.contains({ nx, m.y + dy });
			};
			// (exposed edges: south, east, north, west; v = 0 is the south edge)
			const bool south = !in(0, -1), east = !in(1, 0), north = !in(0, 1), west = !in(-1, 0);
			// (the original's AREA_BORDER_TEXTURE, Art/Terrain/PlotTextures/AreaBorder.dds, measured, 128
			// texels a plot: white, its alpha the pattern. The bright line 3 texels wide at alpha 0.82, 2
			// texels in from the plot's edge; inside it a glow from 0.22; the corners rounded with a radius
			// of about 30 texels; the stripes every 18.5 texels along a row, alpha 0.31 at their middle,
			// about 3 texels wide.)
			constexpr float kTexel = 1.0f / 128;
			constexpr float kInset = 2 * kTexel, kRadius = 30 * kTexel, kGlow = 6 * kTexel;
			const float L = west ? kInset : 0, R = east ? 1 - kInset : 1, B = south ? kInset : 0, T = north ? 1 - kInset : 1;
			// (the corners' radii: rounded where both its edges show)
			const float rSW = south && west ? kRadius : 0, rSE = south && east ? kRadius : 0, rNE = north && east ? kRadius : 0, rNW = north && west ? kRadius : 0;
			const auto project = [&](float u, float v, float& sx, float& sy) {
				const PlotGrid::Point w = inPlot(m.x, m.y, u, v);
				return groundToScreen(w.x, w.y, 3, sx, sy);
			};
			float perPlot = 0; // (pixels a plot across, near its middle)
			if (float cx = 0, cy = 0, ex = 0, ey = 0; project(0.5f, 0.5f, cx, cy) && project(0.6f, 0.5f, ex, ey))
				perPlot = 10 * std::hypot(ex - cx, ey - cy);
			const auto tx = [&](float texels) { return std::max(1.0f, texels * kTexel * perPlot); };
			const auto inside = [&](float u, float v) {
				if (u < L || u > R || v < B || v > T)
					return false;
				const auto corner = [&](float cu, float cv, float r, bool left, bool bottom) {
					if (r <= 0 || (left ? u > cu : u < cu) || (bottom ? v > cv : v < cv))
						return true;
					return (u - cu) * (u - cu) + (v - cv) * (v - cv) <= r * r;
				};
				return corner(L + rSW, B + rSW, rSW, true, true) && corner(R - rSE, B + rSE, rSE, false, true) &&
					corner(R - rNE, T - rNE, rNE, false, false) && corner(L + rNW, T - rNW, rNW, true, false);
			};
			// a curve along the ground, as short lines
			const auto stroke = [&](auto&& at, int steps, Color color, float alpha, float width) {
				float px = 0, py = 0;
				bool had = false;
				for (int i = 0; i <= steps; ++i)
				{
					float u = 0, v = 0, sx = 0, sy = 0;
					at(float(i) / float(steps), u, v);
					const bool ok = project(u, v, sx, sy);
					if (ok && had)
						overlay->line(px, py, sx, sy, color, alpha, width);
					px = sx, py = sy, had = ok;
				}
			};
			// the fill: three strips, leaving the rounded corners out
			const float rl = std::max(rSW, rNW), rr = std::max(rSE, rNE);
			const float strips[3][4] = { { L + rl, B, R - rr, T }, { L, B + rSW, L + rl, T - rNW }, { R - rr, B + rSE, R, T - rNE } };
			for (const auto& q : strips)
			{
				if (q[2] <= q[0] || q[3] <= q[1])
					continue;
				float px[4], py[4];
				const float us[4] = { q[0], q[2], q[2], q[0] }, vs[4] = { q[1], q[1], q[3], q[3] };
				bool ok = true;
				for (int k = 0; k < 4 && ok; ++k)
					ok = project(us[k], vs[k], px[k], py[k]);
				if (ok)
					overlay->quad(px, py, m.color, 0.10f * m.alpha);
			}
			// the diagonal lines, inside the rounded outline: pale, the colour 0.4 of the way to white (the
			// texture is white; seen in Wine, the films of backlog #132: a stripe over grass (115, 135, 55)
			// is (185, 146, 142) in the purple player's area, about 3 px wide at zoom 0.2)
			const Color pale{ m.color.r + (1 - m.color.r) * 0.4f, m.color.g + (1 - m.color.g) * 0.4f, m.color.b + (1 - m.color.b) * 0.4f };
			constexpr int kSamples = 24;
			for (float c = -1.0f; c < 1.0f; c += 18.5f * kTexel)
			{
				// (the line u - v = c across the plot)
				float px = 0, py = 0;
				bool had = false;
				for (int i = 0; i <= kSamples; ++i)
				{
					const float u = float(i) / kSamples, v = u - c;
					float sx = 0, sy = 0;
					const bool ok = v >= 0 && v <= 1 && inside(u, v) && project(u, v, sx, sy);
					if (ok && had)
						overlay->line(px, py, sx, sy, pale, 0.28f * m.alpha, tx(2));
					px = sx, py = sy, had = ok;
				}
			}
			// the edges: the glow inside, a dark line under, the bright line
			const auto edges = [&](float d, Color color, float alpha, float width) {
				const float l = west ? L + d : 0, r = east ? R - d : 1, b = south ? B + d : 0, t = north ? T - d : 1;
				const float sw = rSW > 0 ? std::max(0.0f, rSW - d) : 0, se = rSE > 0 ? std::max(0.0f, rSE - d) : 0;
				const float ne = rNE > 0 ? std::max(0.0f, rNE - d) : 0, nw = rNW > 0 ? std::max(0.0f, rNW - d) : 0;
				if (south) stroke([&](float f, float& u, float& v) { u = l + sw + f * (r - se - l - sw), v = b; }, 6, color, alpha, width);
				if (east) stroke([&](float f, float& u, float& v) { u = r, v = b + se + f * (t - ne - b - se); }, 6, color, alpha, width);
				if (north) stroke([&](float f, float& u, float& v) { u = r - ne - f * (r - ne - l - nw), v = t; }, 6, color, alpha, width);
				if (west) stroke([&](float f, float& u, float& v) { u = l, v = t - nw - f * (t - nw - b - sw); }, 6, color, alpha, width);
				// (the rounded corners, a quarter circle each)
				const float pi = 3.14159265f;
				const auto arc = [&](float cu, float cv, float rad, float a0) {
					if (rad > 0)
						stroke([&](float f, float& u, float& v) { const float a = a0 + f * pi / 2; u = cu + rad * std::cos(a), v = cv + rad * std::sin(a); }, 8, color, alpha, width);
				};
				arc(l + sw, b + sw, sw, pi);
				arc(r - se, b + se, se, 1.5f * pi);
				arc(r - ne, t - ne, ne, 0);
				arc(l + nw, t - nw, nw, 0.5f * pi);
			};
			edges(kGlow, m.color, 0.20f * m.alpha, tx(12));
			edges(0, { 0, 0, 0 }, 0.35f * m.alpha, tx(3) + 2);
			edges(0, m.color, std::min(1.0f, 0.82f * m.alpha + 0.1f), tx(3));
		}

		// Hexagons: the outline of a plot `inset` plots inside its sides, as lines on the ground: the
		// sides marked in `sides` (side i faces the neighbour PlotGrid::across(x, y, i)), with the
		// corner between two of them rounded (radius in plots; a corner of 120 degrees). Each side's
		// run goes to `emit` as screen points; a run with a point off the screen is left out.
		template <typename Emit> void hexOutline(int x, int y, const bool sides[6], float inset, float radius, Emit&& emit)
		{
			const PlotGrid::Point c = grid().centre(x, y);
			const float S = plot(), scale = (0.5f - inset) / 0.5f, R = hex::kRadius * scale, side = R;
			// (the corners, clockwise from the north one, as PlotGrid::corners)
			const float cx[6] = { 0, 0.5f * scale, 0.5f * scale, 0, -0.5f * scale, -0.5f * scale }, cy[6] = { R, R / 2, -R / 2, -R, -R / 2, R / 2 };
			const float cut = std::min(radius / 1.7320508f, side * 0.45f), r = cut * 1.7320508f; // (where the round begins, along a side)
			for (int k = 0; k < 6; ++k)
			{
				if (!sides[k])
					continue;
				const int n = (k + 1) % 6;
				const float ax = cx[k], ay = cy[k], bx = cx[n], by = cy[n], ux = (bx - ax) / side, uy = (by - ay) / side;
				// (where the next side is not marked the outline goes on along the neighbour's side, which
				// is as far inside its own plot: the two meet 2 / sqrt 3 of the inset past this corner)
				const float past = inset * 1.1547005f;
				const float from = sides[(k + 5) % 6] ? cut : -past, to = side + (sides[n] ? -cut : past);
				std::vector<std::array<float, 2>> run, line;
				constexpr int kParts = 3;
				for (int i = 0; i <= kParts; ++i)
				{
					const float t = from + (to - from) * float(i) / kParts;
					run.push_back({ ax + ux * t, ay + uy * t });
				}
				if (sides[n] && r > 0)
				{
					// (the round: its middle on the line from the corner to the plot's middle, r / sin 60 in;
					// from this side's end 60 degrees clockwise to the next side's start)
					const float in = 1 - r / 0.8660254f / R, mx = bx * in, my = by * in;
					const float a0 = std::atan2(run.back()[1] - my, run.back()[0] - mx);
					constexpr int kArc = 5;
					for (int i = 1; i <= kArc; ++i)
					{
						const float a = a0 - 1.0471976f * float(i) / kArc;
						run.push_back({ mx + r * std::cos(a), my + r * std::sin(a) });
					}
				}
				for (const auto& q : run)
					if (float sx = 0, sy = 0; sideToScreen(c.x + q[0] * S, c.y + q[1] * S, 3, sx, sy))
						line.push_back({ sx, sy });
				if (line.size() == run.size())
					emit(line);
			}
		}

		// Hexagons: a bordered plot of a hatched area, in the square map's style (drawHatched, the
		// original's AreaBorder.dds: the same line, glow, fill and stripes, measured there in texels of
		// 128 a plot): the bright line along the sides the next plot is not of the set, 2 texels in,
		// the corners between two such sides rounded; a faint fill; the thin lines at 45 degrees every
		// 18.5 texels, the same lines running on from plot to plot.
		void drawHatchedHex(const MapWindow::PlotMarks::Mark& m, const std::set<std::pair<int, int>>& set)
		{
			const auto& map = view->map();
			const PlotGrid g = grid();
			const PlotGrid::Point c = g.centre(m.x, m.y);
			const float S = plot();
			bool open[6];
			for (int k = 0; k < 6; ++k)
			{
				auto [nx, ny] = g.across(m.x, m.y, k);
				if (map.wrapX)
					nx = (nx % map.width + map.width) % map.width;
				open[k] = !set.contains({ nx, ny });
			}
			constexpr float kTexel = 1.0f / 128;
			constexpr float kInset = 2 * kTexel, kRadius = 30 * kTexel, kGlow = 6 * kTexel;
			const auto project = [&](float dx, float dy, float& sx, float& sy) { return sideToScreen(c.x + dx * S, c.y + dy * S, 3, sx, sy); };
			float perPlot = 0; // (pixels a plot across, near its middle)
			if (float ax = 0, ay = 0, ex = 0, ey = 0; project(0, 0, ax, ay) && project(0.1f, 0, ex, ey))
				perPlot = 10 * std::hypot(ex - ax, ey - ay);
			const auto tx = [&](float texels) { return std::max(1.0f, texels * kTexel * perPlot); };
			// the fill
			{
				std::vector<std::array<float, 2>> shape;
				if (hexSidesToScreen(m.x, m.y, 3, shape))
					overlay->polygon(shape, m.color, 0.10f * m.alpha);
			}
			// the diagonal lines x - y = c (in plots, the same lines over the whole map), each cut to
			// the hexagon: inside every side (2 texels in where the side shows) and inside the chord
			// across each rounded corner
			const Color pale{ m.color.r + (1 - m.color.r) * 0.4f, m.color.g + (1 - m.color.g) * 0.4f, m.color.b + (1 - m.color.b) * 0.4f };
			struct Half { float nx, ny, most; }; // (n . p <= most)
			std::vector<Half> halves;
			for (int k = 0; k < 6; ++k)
			{
				// (side k faces north-east, then every 60 degrees clockwise; corner k is 30 degrees before it)
				const float a = (60.0f - 60.0f * float(k)) * 3.14159265f / 180, b = a + 3.14159265f / 6;
				halves.push_back({ std::cos(a), std::sin(a), 0.5f - (open[k] ? kInset : 0) });
				if (open[k] && open[(k + 5) % 6])
					halves.push_back({ std::cos(b), std::sin(b), hex::kRadius * (1 - 2 * kInset) - kRadius * (1 / 0.8660254f - 1) });
			}
			const float step = 18.5f * kTexel, at = (c.x - c.y) / S;
			for (float line = std::ceil((at - 0.8f) / step) * step; line < at + 0.8f; line += step)
			{
				// (the points (t + d, t - d) round the plot's middle, d half the line's offset from it)
				const float d = (line - at) / 2;
				float t0 = -1, t1 = 1;
				for (const Half& h : halves)
				{
					const float along = h.nx + h.ny, base = h.nx * d - h.ny * d;
					if (std::fabs(along) < 1e-5f)
					{
						if (base > h.most)
							t1 = t0 - 1;
					}
					else if (along > 0)
						t1 = std::min(t1, (h.most - base) / along);
					else
						t0 = std::max(t0, (h.most - base) / along);
				}
				if (t1 - t0 < 0.02f)
					continue;
				constexpr int kParts = 6;
				std::vector<std::array<float, 2>> stripe;
				for (int i = 0; i <= kParts; ++i)
				{
					const float t = t0 + (t1 - t0) * float(i) / kParts;
					if (float sx = 0, sy = 0; project(t + d, t - d, sx, sy))
						stripe.push_back({ sx, sy });
				}
				if (stripe.size() == kParts + 1)
					overlay->polyline(stripe, pale, 0.28f * m.alpha, tx(2));
			}
			// the sides: the glow inside, a dark line under, the bright line
			const auto ring = [&](float inset, float radius, Color color, float alpha, float width) {
				hexOutline(m.x, m.y, open, inset, radius, [&](const std::vector<std::array<float, 2>>& line) { overlay->polyline(line, color, alpha, width); });
			};
			ring(kInset + kGlow, kRadius - kGlow, m.color, 0.20f * m.alpha, tx(12));
			ring(kInset, kRadius, { 0, 0, 0 }, 0.35f * m.alpha, tx(3) + 2);
			ring(kInset, kRadius, m.color, std::min(1.0f, 0.82f * m.alpha + 0.1f), tx(3));
		}

		// A coloured plot of the original's PlotStyles TARGET (22) or DOT_TARGET (23): its picture in
		// plottexture.dds (a 128-texel cell of the plot), laid on the ground in the plot's colour:
		// four rounded corners 4 texels wide, 8 in from the plot's edges, reaching 30 texels along
		// them; DOT_TARGET with a dot of radius 23 in the middle (BUG's dot map draws its cities'
		// dots so).
		static constexpr int kPlotStyleTarget = 22, kPlotStyleDotTarget = 23;
		void drawTarget(const MapWindow::PlotMarks::Mark& m, float S)
		{
			const auto project = [&](float u, float v, float& sx, float& sy) {
				const PlotGrid::Point w = inPlot(m.x, m.y, u, v);
				return groundToScreen(w.x, w.y, 3, sx, sy);
			};
			float cx = 0, cy = 0, ex = 0, ey = 0;
			if (!project(0.5f, 0.5f, cx, cy) || !project(0.6f, 0.5f, ex, ey))
				return;
			const float perPlot = 10 * std::hypot(ex - cx, ey - cy); // (pixels a plot across, near its middle)
			constexpr float kTexel = 1.0f / 128, kEdge = 10 * kTexel, kReach = 38 * kTexel, kRound = 8 * kTexel, kDot = 23 * kTexel;
			const float width = std::max(1.0f, 4 * kTexel * perPlot);
			const float alpha = std::min(1.0f, m.alpha);
			constexpr float pi = 3.14159265f;
			if (hexMap())
			{
				// (hexagons: a bracket round each of the six corners, as far in from the sides and as
				// wide; each reaches a third of a side along it)
				const float reach = hex::kEdge * (0.5f - kEdge) / 0.5f / 3, S2 = plot();
				const PlotGrid::Point c = grid().centre(m.x, m.y);
				const float scale = (0.5f - kEdge) / 0.5f, R = hex::kRadius * scale, cut = kRound / 1.7320508f;
				const float cx6[6] = { 0, 0.5f * scale, 0.5f * scale, 0, -0.5f * scale, -0.5f * scale }, cy6[6] = { R, R / 2, -R / 2, -R, -R / 2, R / 2 };
				for (int k = 0; k < 6; ++k)
				{
					const int before = (k + 5) % 6, after = (k + 1) % 6;
					const auto towards = [&](int other, float t) {
						const float dx = cx6[other] - cx6[k], dy = cy6[other] - cy6[k], len = std::hypot(dx, dy);
						return std::array<float, 2>{ cx6[k] + dx / len * t, cy6[k] + dy / len * t };
					};
					std::vector<std::array<float, 2>> path{ towards(before, reach), towards(before, cut) };
					const float in = 1 - kRound / 0.8660254f / R, mx = cx6[k] * in, my = cy6[k] * in;
					const float a0 = std::atan2(path.back()[1] - my, path.back()[0] - mx);
					for (int i = 1; i <= 4; ++i)
						path.push_back({ mx + kRound * std::cos(a0 - 1.0471976f * float(i) / 4), my + kRound * std::sin(a0 - 1.0471976f * float(i) / 4) });
					path.push_back(towards(after, reach));
					std::vector<std::array<float, 2>> line;
					for (const auto& q : path)
						if (float sx = 0, sy = 0; sideToScreen(c.x + q[0] * S2, c.y + q[1] * S2, 3, sx, sy))
							line.push_back({ sx, sy });
					if (line.size() == path.size())
						overlay->polyline(line, m.color, alpha, width);
				}
			}
			else
			// a corner: along one edge, round, along the other (u, v from the corner, mirrored)
			for (const auto& [su, sv] : { std::pair{ 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } })
			{
				const auto at = [&](float a, float b, float& sx, float& sy) {
					return project(su ? 1 - a : a, sv ? 1 - b : b, sx, sy);
				};
				std::vector<std::pair<float, float>> path{ { kEdge, kReach } };
				for (int i = 0; i <= 6; ++i)
				{
					const float t = pi * (1.0f + 0.5f * float(i) / 6); // (from west round to south of the arc's centre)
					path.push_back({ kEdge + kRound + kRound * std::cos(t), kEdge + kRound + kRound * std::sin(t) });
				}
				path.push_back({ kReach, kEdge });
				std::vector<std::array<float, 2>> line;
				for (const auto& [a, b] : path)
					if (float sx = 0, sy = 0; at(a, b, sx, sy))
						line.push_back({ sx, sy });
				if (line.size() == path.size())
					overlay->polyline(line, m.color, alpha, width);
			}
			if (m.style != kPlotStyleDotTarget)
				return;
			// the dot
			constexpr int kSteps = 24;
			std::vector<std::array<float, 2>> dot;
			for (int i = 0; i < kSteps; ++i)
			{
				const float t = 2 * pi * float(i) / kSteps;
				if (float sx = 0, sy = 0; project(0.5f + kDot * std::cos(t), 0.5f + kDot * std::sin(t), sx, sy))
					dot.push_back({ sx, sy });
			}
			if (dot.size() == kSteps)
				overlay->polygon(dot, m.color, alpha);
		}

		// A marked plot the scene draws, on the ground under the units (MapView::setGroundCircles):
		// a circle, the original's PLOT_STYLE_CIRCLE.
		static bool onGround(const MapWindow::PlotMarks::Mark& m)
		{
			return !m.fill && !m.border && m.style != kPlotStyleTarget && m.style != kPlotStyleDotTarget;
		}

		// The marked plots: the outline of each layer's and colour's set of plots, its edges where
		// the next plot is not of it; the signs' captions. (The circles are the scene's.)
		void drawMarks()
		{
			const auto& map = view->map();
			if (map.width <= 0 || (plotMarks.marks.empty() && plotMarks.signs.empty()))
				return;
			const float S = plot();
			std::map<std::tuple<int, uint32_t>, std::set<std::pair<int, int>>> sets;
			const auto key = [](const MapWindow::PlotMarks::Mark& m) {
				return std::tuple{ m.layer, uint32_t(m.color.r * 255) | uint32_t(m.color.g * 255) << 8 | uint32_t(m.color.b * 255) << 16 };
			};
			// (the plots filled first, under the rest: a globe layer's colours)
			for (const auto& m : plotMarks.marks)
			{
				if (!m.fill)
					continue;
				if (hexMap())
				{
					// (hexagons: the plot's own six sides, as the borders draw them)
					std::vector<std::array<float, 2>> shape;
					if (hexSidesToScreen(m.x, m.y, 2, shape))
						overlay->polygon(shape, m.color, m.alpha);
					continue;
				}
				float px[4], py[4];
				bool ok = true;
				static const float kCorners[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
				for (int k = 0; k < 4 && ok; ++k)
					ok = groundToScreen((float(m.x) + kCorners[k][0]) * S, (float(m.y) + kCorners[k][1]) * S, 2, px[k], py[k]);
				if (ok)
					overlay->quad(px, py, m.color, m.alpha);
			}
			for (const auto& m : plotMarks.marks)
				if (m.border)
					sets[key(m)].insert({ m.x, m.y });
			for (const auto& m : plotMarks.marks)
			{
				if (m.fill || onGround(m))
					continue;
				if (m.border && hexMap())
				{
					// (hexagons: the sides whose plot beyond is not of the set; a hatched area's plots as
					// the squares', drawHatchedHex)
					const auto& set = sets[key(m)];
					const PlotGrid g = grid();
					constexpr int count = 6;
					std::vector<std::array<float, 2>> shape;
					std::array<size_t, 7> cornerAt{};
					if (!hexSidesToScreen(m.x, m.y, 3, shape, &cornerAt))
						continue;
					if (m.hatched)
					{
						drawHatchedHex(m, set);
						continue;
					}
					for (int k = 0; k < count; ++k)
					{
						auto [nx, ny] = g.across(m.x, m.y, k);
						if (map.wrapX)
							nx = (nx + map.width) % map.width;
						if (set.contains({ nx, ny }))
							continue;
						// (the side in its pieces, to the next corner)
						std::vector<std::array<float, 2>> side(shape.begin() + ptrdiff_t(cornerAt[size_t(k)]), shape.begin() + ptrdiff_t(cornerAt[size_t(k) + 1]));
						side.push_back(shape[cornerAt[size_t(k) + 1] % shape.size()]);
						overlay->polyline(side, { 0, 0, 0 }, 0.35f * m.alpha, 4);
						overlay->polyline(side, m.color, std::min(1.0f, m.alpha + 0.2f), 2);
					}
				}
				else if (m.border && m.hatched)
					drawHatched(m, sets[key(m)], S);
				else if (m.border)
				{
					const auto& set = sets[key(m)];
					// (the plot's edges: south, east, north, west, and the plot beyond each)
					static const int kEdges[4][6] = { { 0, 0, 1, 0, 0, -1 }, { 1, 0, 1, 1, 1, 0 }, { 1, 1, 0, 1, 0, 1 }, { 0, 1, 0, 0, -1, 0 } };
					for (const auto& e : kEdges)
					{
						int nx = m.x + e[4];
						if (map.wrapX)
							nx = (nx + map.width) % map.width;
						if (set.contains({ nx, m.y + e[5] }))
							continue;
						float ax = 0, ay = 0, bx = 0, by = 0;
						if (groundToScreen((float(m.x) + float(e[0])) * S, (float(m.y) + float(e[1])) * S, 3, ax, ay) &&
							groundToScreen((float(m.x) + float(e[2])) * S, (float(m.y) + float(e[3])) * S, 3, bx, by))
						{
							overlay->line(ax, ay, bx, by, { 0, 0, 0 }, 0.35f * m.alpha, 4);
							overlay->line(ax, ay, bx, by, m.color, std::min(1.0f, m.alpha + 0.2f), 2);
						}
					}
				}
				else if (m.style == kPlotStyleTarget || m.style == kPlotStyleDotTarget)
					drawTarget(m, S);
			}
			for (const auto& s : plotMarks.signs)
			{
				const Overlay::MapFont mapFont(*overlay);
				float sx = 0, sy = 0, depth = 0;
				// (its pointer's tip on the plot's middle, on the ground: seen in Wine, the unit gallery's
				// signs among the units and in the city view keep their distance from the figures round
				// them with no lift; 0.4 of a plot up, they stood about 50 px of 900 too high)
				if (!groundToScreen(centreX(s.x, s.y), centreY(s.x, s.y), 0, sx, sy, &depth) || s.caption.empty())
					continue;
				// The original's plaque (measured in its pictures at 1600x900): the ground seen through
				// it ~40% darker, a black rim (2 px, the top's lighter), the caption in white, and a
				// black pointer under its middle (16 px wide, 17 tall) whose tip is on the plot. The
				// caption is the theme's face, bold, 13 px (Wine at 1600x900, TestMap's signs at the
				// start zoom: its captions' ink 19-44 px wide and 10 high, Sylfaen bold 13's within a
				// pixel), and the plaque 18 px high from rim to rim.
				// Its size and width (seen in Wine, backlog #7, the short signs of TestMap at the zooms
				// 0.15, 0.263 (start), 0.3, 0.526 and 0.7, eye-to-target 6.7, 12.3, 14.9, 37.5 and 63.2
				// plots): a sign nearer the camera than the start distance grows as the ground does
				// (all of it, caption, rim and pointer: about twice its size at zoom 0.15); farther, it
				// keeps that size. And a plaque is never narrower than a width that shrinks with the
				// logarithm of the camera's distance, whatever its caption: 145 px at the start
				// distance, 137 at 14.9 plots, 96 at 37.5, 72 at 63.2 (all short captions the same);
				// nearer than the start it stays 145 and grows with the rest (Iron 313 px at 0.15).
				const float start = view->map().cameraStartDistance;
				// (none nearer the eye than the near plane, which clips the scene there: a sign's plot
				// off the screen beside or under the camera can lie just in front of the eye, and its
				// caption came out thousands of pixels tall, laid out and rasterised every frame)
				if (depth < std::max(0.01f, camera.distance * 0.01f))
					continue;
				const float k = std::max(1.0f, start / std::max(depth, 1.0f));
				const float least = std::max(0.0f, 137 - 44.5f * std::log(std::max(camera.distance, start) / plot() / 14.85f));
				const std::wstring text = widen(s.caption);
				constexpr float kHeight = 18, kPad = 10, kTipW = 16, kTipH = 17, kSize = 13, kTextY = -1;
				const float w = k * std::max(overlay->width(text, kSize, true) + 2 * kPad, least);
				const float r = std::round(2 * k), tipW = kTipW * k, tipH = std::round(kTipH * k);
				const float x0 = std::round(sx - w / 2), x1 = x0 + std::round(w), y1 = std::round(sy - tipH), y0 = y1 - std::round(kHeight * k);
				if (x1 < 0 || x0 > overlay->screenWidth() || y0 > overlay->screenHeight() || y1 + tipH < 0)
					continue; // (all of it off the screen)
				overlay->rect(x0, y0, x1, y1, { 0, 0, 0 }, 0.38f);
				overlay->rect(x0, y0, x1, y0 + r, { 0, 0, 0 }, 0.7f);
				overlay->rect(x0, y1 - r, x1, y1, { 0, 0, 0 }, 1);
				overlay->rect(x0, y0 + r, x0 + r, y1 - r, { 0, 0, 0 }, 1);
				overlay->rect(x1 - r, y0 + r, x1, y1 - r, { 0, 0, 0 }, 1);
				const float tx[4] = { sx - tipW / 2, sx + tipW / 2, sx, sx }, ty[4] = { y1, y1, y1 + tipH, y1 + tipH };
				overlay->quad(tx, ty, { 0, 0, 0 }, 1);
				// (its ink 2 px under the top rim and 3 over the bottom one, as the original's)
				overlay->text(text, sx, y0 + kTextY * k, kSize * k, { 0.92f, 0.93f, 0.9f }, 1, true, Overlay::Align::Center);
			}
		}

		// A resource's bubble, as the original's plot picker draws it: the resource's button in a
		// black disc with a bevelled rim, on a pin whose tip is the plot. The bubble keeps its size
		// at every zoom and stands up and away from the middle of the screen: left of the plot on
		// the left half, right of it on the right half (side: -1 left, 1 right). The pin and the
		// rim take the plot owner's colour (seen in Wine, backlog #130: the owner's primary player
		// colour whatever the relation, war, peace, open borders, pact, vassal or team mate, our own
		// plots in ours, under the fog the owner last seen); a plot with no owner's are light grey.
		static constexpr Color kNoOwnerBubble{ 0.86f, 0.86f, 0.9f };
		void drawResourceBubble(float tipX, float tipY, const ButtonArt::Icon& icon, float side, const Color* owner)
		{
			constexpr float r = 25.5f, offX = 29, offY = 31;
			const float cx = tipX + side * offX, cy = tipY - offY;
			// The pin: from the disc's lower edge down to the plot.
			const float px[4] = { cx - side * 2.5f, cx - side * 24, tipX, tipX };
			const float py[4] = { cy + 25, cy + 11, tipY, tipY };
			const Color pin = owner ? *owner : kNoOwnerBubble;
			overlay->quad(px, py, pin, owner ? 1.0f : 0.9f);
			if (!owner) // (an owner's pin is solid colour, no dark edge: Wine)
			{
				overlay->line(px[1], py[1], tipX, tipY, { 0.2f, 0.2f, 0.22f }, 0.7f, 1);
				overlay->line(px[0], py[0], tipX, tipY, { 0.2f, 0.2f, 0.22f }, 0.7f, 1);
			}
			drawBubbleDisc(cx, cy, r, icon, owner ? *owner : Color{ 0.78f, 0.78f, 0.8f });
		}
		void drawBubbleDisc(float cx, float cy, float r, const ButtonArt::Icon& icon, const Color& rim)
		{
			overlay->circle(cx, cy, r, { 0, 0, 0 }, 1);
			// (the button's middle fills the disc: its margin is cut away with the corners)
			const ButtonArt::Icon& round = roundIcon(icon);
			const float ir = (r - 2) / kRoundIconCut;
			overlay->image(round.key, round.bgra, round.width, round.height, 1, cx - ir, cy - ir, cx + ir, cy + ir);
			overlay->ellipse(cx, cy, r - 1.5f, r - 1.5f, rim, 1, 3);
			overlay->ellipse(cx, cy, r, r, { 0.1f, 0.1f, 0.1f }, 0.8f, 1);
		}

		// The messages' bubbles, as the original shows them (seen on Windows with messages sent by
		// CyInterface.addMessage, each pair of flags by itself; the numbers from those pictures at
		// 1600x900): the message's button, the plot picker's Warning.dds without one, in a disc
		// whose pin points at the plot. With both flags the disc stands right under the plot, with
		// the on-screen one alone beside it as a resource's, with neither there is none. A plot out
		// of view (above 52, below 164 from the bottom, past the sides) has its bubble at the nearest
		// point of that edge, leaning to the screen's middle, if its message has the off-screen flag.
		// The pin and rim are the message's colour, once a second flashing towards white.
		std::vector<MessagePlace> messagePlaces, unitPlaces;
		void drawPlaces(const std::vector<MessagePlace>& places, bool flash)
		{
			const auto& map = view->map();
			if (places.empty() || map.width <= 0)
				return;
			// (how white, from the film: up in a quarter second, down in six tenths, 0.74 at most)
			static constexpr float kFlash[][2] = { { 0, 0 }, { 0.07f, 0.1f }, { 0.13f, 0.35f }, { 0.23f, 0.98f }, { 0.25f, 1 }, { 0.33f, 0.95f },
				{ 0.45f, 0.82f }, { 0.57f, 0.63f }, { 0.67f, 0.4f }, { 0.75f, 0.2f }, { 0.83f, 0.05f }, { 0.87f, 0 }, { 1, 0 } };
			const float at = float(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() % 1000) / 1000;
			float white = 0;
			for (size_t i = 1; flash && i < std::size(kFlash); ++i)
				if (at >= kFlash[i - 1][0] && at <= kFlash[i][0])
					white = 0.74f * (kFlash[i - 1][1] + (kFlash[i][1] - kFlash[i - 1][1]) * (at - kFlash[i - 1][0]) / (kFlash[i][0] - kFlash[i - 1][0]));
			const XMMATRIX vp = viewProjection();
			const float W = overlay->screenWidth(), H = overlay->screenHeight(), top = 52, bottom = H - 164;
			for (const MessagePlace& m : places)
			{
				const ButtonArt::Icon* icon = art.icon(m.button.empty() ? "Art/Interface/PlotPicker/Warning.dds" : m.button);
				if (!icon)
					continue;
				float wx = centreX(m.x, m.y), wy = centreY(m.x, m.y);
				const float ground = view->groundHeight(wx, wy);
				const Vec3 size = view->worldSize();
				if (map.wrapX && size.x > 0)
					while (std::abs(wx - camera.target.x) > size.x / 2)
						wx += wx < camera.target.x ? size.x : -size.x;
				if (map.wrapY && size.y > 0)
					while (std::abs(wy - camera.target.y) > size.y / 2)
						wy += wy < camera.target.y ? size.y : -size.y;
				XMFLOAT4 c;
				XMStoreFloat4(&c, XMVector4Transform(XMVectorSet(wx, wy, ground, 1), vp));
				// (one behind the eye: as if just before it, so far out on its own side)
				const float w = std::max(c.w, 0.05f * plot());
				const float px = (c.x / w * 0.5f + 0.5f) * W, py = (0.5f - c.y / w * 0.5f) * H;
				const float tipX = std::clamp(px, 1.0f, W - 1), tipY = std::clamp(py, top, bottom);
				const bool seen = tipX == px && tipY == py;
				if (seen ? !m.onScreen : !m.offScreen)
					continue;
				const Color color{ m.color.r + (1 - m.color.r) * white, m.color.g + (1 - m.color.g) * white, m.color.b + (1 - m.color.b) * white };
				if (seen && !m.offScreen)
				{
					drawResourceBubble(tipX, tipY, *icon, tipX < W / 2 ? -1.0f : 1.0f, &color);
					continue;
				}
				float dx = 0, dy = 1;
				if (!seen)
				{
					dx = W / 2 - tipX, dy = H / 2 - tipY;
					const float l = std::max(std::hypot(dx, dy), 1.0f);
					dx /= l, dy /= l;
				}
				// (the disc's middle 36 from the tip straight on, 41 at a slant)
				constexpr float r = 26.3f;
				const float slant = 2 * dx * dy, away = 36 + 5 * slant * slant, cx = tipX + dx * away, cy = tipY + dy * away;
				constexpr float along = 0.7f * r, across = 0.71f * r;
				const float x[4] = { cx - dx * along - dy * across, cx - dx * along + dy * across, tipX, tipX };
				const float y[4] = { cy - dy * along + dx * across, cy - dy * along - dx * across, tipY, tipY };
				overlay->quad(x, y, color, 1);
				for (int i = 0; i < 2; ++i)
					overlay->line(x[i], y[i], tipX, tipY, { 0.1f, 0.1f, 0.1f }, 0.6f, 1);
				drawBubbleDisc(cx, cy, r, *icon, color);
			}
		}

		// A button cut to a circle around its middle, made once per button.
		static constexpr float kRoundIconCut = 0.8f;
		const ButtonArt::Icon& roundIcon(const ButtonArt::Icon& icon)
		{
			auto [it, added] = roundIcons.try_emplace(icon.key);
			ButtonArt::Icon& round = it->second;
			if (added)
			{
				round = icon;
				round.key = icon.key ^ 0x5265736f75726365ull; // (its own texture)
				const float hw = float(icon.width) / 2, hh = float(icon.height) / 2, radius = std::min(hw, hh) * kRoundIconCut;
				for (uint32_t y = 0; y < icon.height; ++y)
					for (uint32_t x = 0; x < icon.width; ++x)
					{
						const float d = std::hypot(float(x) + 0.5f - hw, float(y) + 0.5f - hh);
						const float cover = std::clamp(radius - d, 0.0f, 1.0f);
						uint8_t* px = &round.bgra[(size_t(y) * icon.width + x) * 4];
						for (int c = 0; c < 4; ++c) // (premultiplied: every channel)
							px[c] = uint8_t(float(px[c]) * cover + 0.5f);
					}
			}
			return round;
		}
		std::unordered_map<uint64_t, ButtonArt::Icon> roundIcons;

		// The side of the screen's middle each plot's bubble stands on (-1 left, 1 right, 0 not yet
		// chosen), kept from frame to frame. A bubble keeps its side until its plot is clearly over
		// the middle (kBubbleDeadZone of the screen's width past it): a plot at the very middle, as
		// when the camera glides out of a city's screen centred on the city, would otherwise swap
		// sides with every frame's rounding.
		static constexpr float kBubbleDeadZone = 0.02f;
		std::vector<int8_t> bubbleSides;
		float bubbleSide(size_t plotIndex, float tipX)
		{
			const float half = overlay->screenWidth() / 2, dead = kBubbleDeadZone * overlay->screenWidth();
			int8_t& side = bubbleSides[plotIndex];
			if (side == 0)
				side = tipX < half ? -1 : 1;
			else if (side < 0 && tipX > half + dead)
				side = 1;
			else if (side > 0 && tipX < half - dead)
				side = -1;
			return float(side);
		}

		// The game's layers over the plots near the camera: yields grouped into stacks by type,
		// and the resources' bubbles (the units' are drawUnitPlaces').
		void drawLayers()
		{
			if (!cityView && (layers.bare || (!layers.yields && !layers.resources)))
				return;
			const auto& map = view->map();
			// (the yields only near the ground; the resources' bubbles at every height)
			const bool low = camera.distance <= 32 * plot();
			if (map.width <= 0 || (!low && !layers.resources))
				return;
			const XMMATRIX vp = viewProjection();
			const auto toScreen = [&](float wx, float wy, float lift, float& sx, float& sy) {
				if (const Vec3 size = view->worldSize(); map.wrapX && size.x > 0)
					while (std::abs(wx - camera.target.x) > size.x / 2)
						wx += wx < camera.target.x ? size.x : -size.x;
				XMFLOAT4 c;
				XMStoreFloat4(&c, XMVector4Transform(XMVectorSet(wx, wy, view->groundHeight(wx, wy) + lift, 1), vp));
				if (c.w <= 0)
					return false;
				sx = (c.x / c.w * 0.5f + 0.5f) * overlay->screenWidth();
				sy = (0.5f - c.y / c.w * 0.5f) * overlay->screenHeight();
				return sx > -40 && sy > -40 && sx < overlay->screenWidth() + 40 && sy < overlay->screenHeight() + 40;
			};
			const float zoom = std::clamp(12 * plot() / camera.distance, 0.6f, 1.4f);
			struct Bubble { float x, y; const ButtonArt::Icon* icon; float side; const Color* owner; };
			std::vector<Bubble> bubbles;
			if (bubbleSides.size() != map.plots.size())
				bubbleSides.assign(map.plots.size(), 0);
			for (int y = 0; y < map.height; ++y)
				for (int x = 0; x < map.width; ++x)
				{
					const PlotView& p = map.plots[size_t(x) + size_t(y) * size_t(map.width)];
					if (view->options.fog && !p.revealed)
						continue;
					float sx = 0, sy = 0;
					if (!toScreen(centreX(x, y), centreY(x, y), 0, sx, sy))
						continue;
					// (on a city's screen the original shows no resources' bubbles, nor units' icons)
					if (layers.resources && !cityView && p.bonus >= 0 && size_t(p.bonus) < map.bonusButtons.size())
						if (const ButtonArt::Icon* ic = art.icon(map.bonusButtons[size_t(p.bonus)]))
							bubbles.push_back({ sx, sy, ic, bubbleSide(size_t(x) + size_t(y) * size_t(map.width), sx),
								p.owner >= 0 && size_t(p.owner) < map.players.size() ? &map.players[size_t(p.owner)].primary : nullptr });
					if (low && (cityView ? p.cityWorkable : layers.yields))
					{
						// (the original's plot symbols, CvPlot::getSymbolSize and updateSymbolDisplay: on
						// the map 0.8 of their size and 0.6 opaque, a worked plot's 1.2 and 0.8; on the
						// city's screen, its plots' (isShowCitySymbols) 1.2 and 0.8, a worked one's 1.6
						// and opaque. They are drawn at a size on the ground: seen in Wine at zooms 0.15 to
						// 0.45 and on the city's screen, a commerce coin is 0.105 of the plot's width on
						// the screen times that size, so its icon 0.26.)
						const float symbol = cityView ? (p.worked ? 1.6f : 1.2f) : (p.worked ? 1.2f : 0.8f);
						const float alpha = cityView ? (p.worked ? 1.0f : 0.8f) : (p.worked ? 0.8f : 0.6f);
						// (the next plot's centre may be off the screen; toScreen still gives its point
						// unless it is behind the eye)
						float ex = -1e9f, ey = -1e9f;
						toScreen(centreX(x, y) + plot(), centreY(x, y), 0, ex, ey);
						const float across = ex > -1e8f ? std::hypot(ex - sx, ey - sy) : 64 * zoom / 0.21f;
						const float size = 0.26f * across * symbol, step = size * 0.7f;
						const int stackSize = std::max(map.maxYieldStack, 1);
						int groups = 0;
						for (int k = 0; k < 3; ++k)
							groups += (int(p.yields[k]) + stackSize - 1) / stackSize;
						float gx = sx - step * float(groups - 1) / 2;
						for (int k = 0; k < 3; ++k)
						{
							for (int left = p.yields[k]; left > 0; left -= stackSize, gx += step)
							{
								const int count = std::min(left, stackSize);
								const auto& icons = map.yieldIcons[size_t(k)];
								const ButtonArt::Icon* ic = size_t(count) <= icons.size() ? art.icon(icons[size_t(count - 1)]) : nullptr;
								// (the symbols themselves are drawn in the scene, MapView::drawYieldSymbols)
								if (!ic) // a mod without stack artwork: overlap its game-font symbols instead
									for (int i = 0; i < count; ++i)
										overlay->richText(yieldSymbols[size_t(k)], gx + (float(i) - float(count - 1) / 2) * size * 0.12f,
											sy - size * 0.4f + float(i) * size * 0.1f, size * 0.65f, false, { 1, 1, 1 }, alpha, Overlay::Align::Center);
							}
						}
					}
				}
			// (in the plots' order, south to north and west to east, as the original draws them: where
			// bubbles crowd, the farther and the more easterly one covers its neighbour)
			for (const Bubble& b : bubbles)
				drawResourceBubble(b.x, b.y, *b.icon, b.side, b.owner);
		}

		// The way the right button shows, as the original engine draws it (measured in Wine at
		// 1600 x 900, backlog #47): white dots on the ground from the units to the plot, sliding the
		// way they go; at each turn's end a ring laid on the ground, turning, with the number of
		// turns over it and an arrow along the way on. The last ring red for an attack; a red ring
		// alone where they cannot go; a green ring without a number at the end of a worker's road (Route To).
		void drawPath()
		{
			if ((!pathing && !goingTo && !padShowsPath() && !path.mission) || path.points.empty())
				return;
			// (sizes in plots; the art is the original's: Art/Units/Selection Effect and its number font)
			constexpr float kRing = 0.66f, kArrow = 0.13f, kArrowOut = 0.40f, kDot = 0.09f, kDotStep = 0.2f, kDotSpeed = 0.1f;
			constexpr float kDigit = 0.185f; // the digits' height
			constexpr float kSpin = 0.785f;  // the ring's turn, radians a second (clockwise from above)
			const ButtonArt::Icon* ring = art.icon("Art/Units/Selection Effect/GroundSelectionWaypoint.dds");
			const ButtonArt::Icon* arrow = art.icon("Art/Units/Selection Effect/GroundSelectionWaypointArrow.dds");
			const ButtonArt::Icon* dot = art.icon("Art/Units/Selection Effect/CircleDot.dds");
			const ButtonArt::Icon* digits = art.icon("res/Fonts/NumberFont-Sylfaen64px.tga");
			const XMMATRIX vp = viewProjection();
			const float size = plot();
			const auto project = [&](float wx, float wy, float wz, float& sx, float& sy) {
				XMFLOAT4 c;
				XMStoreFloat4(&c, XMVector4Transform(XMVectorSet(wx, wy, wz, 1), vp));
				if (c.w <= 0)
					return false;
				sx = (c.x / c.w * 0.5f + 0.5f) * overlay->screenWidth();
				sy = (0.5f - c.y / c.w * 0.5f) * overlay->screenHeight();
				return true;
			};
			// The plots' centres in the world, each beside the one before (on a wrapping map, the
			// way across its edge; the first the copy nearest the camera).
			const Vec3 world = view->worldSize();
			const bool wrap = view->map().wrapX && world.x > 0;
			std::vector<std::array<float, 2>> at(path.points.size());
			for (size_t i = 0; i < at.size(); ++i)
			{
				float wx = centreX(path.points[i].x, path.points[i].y);
				const float from = i == 0 ? camera.target.x : at[i - 1][0];
				while (wrap && std::abs(wx - from) > world.x / 2)
					wx += wx < from ? world.x : -world.x;
				at[i] = { wx, centreY(path.points[i].x, path.points[i].y) };
			}
			// A picture laid flat on the ground around (x, y), `side` plots wide, turned `angle`
			// radians (anticlockwise from above; its top to the north at 0), times `tint`.
			const auto lay = [&](const ButtonArt::Icon* ic, float x, float y, float side, float angle, Color tint) {
				if (!ic)
					return;
				constexpr int n = 4;
				const float half = side * size / 2, c = std::cos(angle), s = std::sin(angle);
				std::vector<std::array<float, 2>> points;
				points.reserve((n + 1) * (n + 1));
				for (int j = 0; j <= n; ++j)
					for (int i = 0; i <= n; ++i)
					{
						const float u = (float(i) / n * 2 - 1) * half, v = (1 - float(j) / n * 2) * half;
						const float wx = x + u * c - v * s, wy = y + u * s + v * c;
						float px = 0, py = 0;
						if (!project(wx, wy, view->groundHeight(wx, wy) + 2, px, py))
							return;
						points.push_back({ px, py });
					}
				overlay->imageMesh(ic->key, ic->bgra, ic->width, ic->height, points, n, 0, 0, float(ic->width), float(ic->height), tint);
			};
			const Color white{ 1, 1, 1 }, red{ 1, 0, 0 }, green{ 0, 1, 0 };
			const float spin = float(-std::fmod(clock * kSpin, 2 * std::numbers::pi));
			// (no way there: a red ring alone where it would lead, its arrow to the north)
			if (!path.reachable)
			{
				const auto& t = at.back();
				lay(ring, t[0], t[1], kRing, spin, red);
				lay(arrow, t[0], t[1] + kArrowOut * size, kArrow, 0, red);
				return;
			}
			// The dots, kDotStep apart along the way from the units' plot to the last, moving on.
			std::vector<float> legs(at.size(), 0);
			for (size_t i = 1; i < at.size(); ++i)
				legs[i] = std::hypot(at[i][0] - at[i - 1][0], at[i][1] - at[i - 1][1]);
			float length = 0;
			for (float l : legs)
				length += l;
			size_t leg = 1;
			float legStart = 0;
			for (float d = std::fmod(float(clock) * kDotSpeed * size, kDotStep * size); at.size() > 1 && d <= length; d += kDotStep * size)
			{
				while (leg + 1 < at.size() && legStart + legs[leg] < d)
					legStart += legs[leg++];
				const float f = legs[leg] > 0 ? std::clamp((d - legStart) / legs[leg], 0.0f, 1.0f) : 0;
				lay(dot, at[leg - 1][0] + (at[leg][0] - at[leg - 1][0]) * f, at[leg - 1][1] + (at[leg][1] - at[leg - 1][1]) * f, kDot, 0, white);
			}
			// The rings where each turn's move ends, with their arrows and numbers.
			const Vec3 up = camera.up();
			for (size_t i = 1; i < at.size(); ++i)
			{
				// (a queued order's leg ends here: its ring, its arrow along the way there, as at the end)
				const bool last = i + 1 == at.size() || std::ranges::find(path.legEnds, i) != path.legEnds.end();
				// (an order queued after the first, turn 0: as Route To, the ring at its end alone,
				// green, without a number)
				const bool queued = path.points[i].turn == 0;
				// (Route To: the ring at its end alone)
				if (!last && (path.route || queued || path.points[i + 1].turn == path.points[i].turn))
					continue;
				const Color tint = path.route || queued ? green : last && path.attack ? red : white;
				const auto& c = at[i];
				lay(ring, c[0], c[1], kRing, spin, tint);
				// (the arrow along the way on from here; at the end along the way there)
				const auto& a = last ? at[i - 1] : at[i];
				const auto& b = last ? at[i] : at[i + 1];
				const float angle = std::atan2(b[1] - a[1], b[0] - a[0]);
				lay(arrow, c[0] + std::cos(angle) * kArrowOut * size, c[1] + std::sin(angle) * kArrowOut * size, kArrow,
					angle - std::numbers::pi_v<float> / 2, tint);
				if (path.route || queued || !digits)
					continue;
				// The number upright to the screen, kDigit plots tall where it stands, in the
				// original's number font (1-5 over 6-0, 64 pixels a row; each digit's ink measured).
				static constexpr int kInk[10][2] = { { 173, 207 }, { 4, 28 }, { 33, 67 }, { 74, 107 }, { 113, 149 }, { 157, 190 }, { 4, 39 },
					{ 48, 82 }, { 89, 123 }, { 131, 165 } };
				constexpr float kTop = 3, kInkHeight = 55, kGap = 4;
				const float z = view->groundHeight(c[0], c[1]) + 2, tall = kDigit * size;
				float cx = 0, cy = 0, tx = 0, ty = 0;
				if (!project(c[0], c[1], z, cx, cy) || !project(c[0] + up.x * tall, c[1] + up.y * tall, z + up.z * tall, tx, ty))
					continue;
				const float h = std::hypot(tx - cx, ty - cy), scale = h / kInkHeight;
				const std::string number = std::to_string(path.points[i].turn);
				float width = -kGap;
				for (const char ch : number)
					width += float(kInk[ch - '0'][1] - kInk[ch - '0'][0] + 1) + kGap;
				float x = cx - width * scale / 2;
				for (const char ch : number)
				{
					const int d = ch - '0';
					const float w = float(kInk[d][1] - kInk[d][0] + 1), top = kTop + (d >= 1 && d <= 5 ? 0.0f : 64.0f);
					overlay->imagePart(digits->key, digits->bgra, digits->width, digits->height, 1, x, cy - h / 2, x + w * scale, cy + h / 2,
						float(kInk[d][0]), top, float(kInk[d][1] + 1), top + kInkHeight);
					x += (w + kGap) * scale;
				}
			}
		}

		// The messages as the original's on Windows: a see-through black box under the top bar, 546 wide
		// in the middle, the newest at the top, each in lines of 18: a grey bullet between two spaces and
		// the text in its colour with a shadow, broken at 540 and going on under the bullet (seen on
		// Windows 11 at 1600 x 900: box 530-1076 from 49, black at a quarter, bullets at 537, text at 545,
		// the second line at 533. In Wine the box is 500-1106.)
		void drawMessages()
		{
			if (messages.empty())
				return;
			constexpr float kWidth = 546, kTop = 49, kLine = 18, kInner = 540;
			const float size = ui.textSize(2), x0 = std::round(overlay->screenWidth() / 2 - 270); // (3 right of the middle)
			std::vector<std::pair<std::wstring, float>> lines; // (the markup, its height in whole lines)
			float height = 0;
			for (const auto& message : messages)
			{
				std::wstring text = L" <color=217,217,217>\x2022</color> " + message.first;
				const float h = kLine * std::max(1.0f, std::round(overlay->richHeight(text, kInner, size, false) / kLine));
				lines.emplace_back(std::move(text), h);
				height += h;
			}
			overlay->rect(x0, kTop, x0 + kWidth, kTop + height + 1, { 0, 0, 0 }, 0.25f, 0);
			float y = kTop;
			for (size_t i = 0; i < lines.size(); ++i)
			{
				const auto& [text, h] = lines[i];
				const float ty = std::round(y + 1 + (h - overlay->richHeight(text, kInner, size, false)) / 2);
				overlay->richBlock(text, x0 + 3, ty, kInner, size, false, messages[i].second);
				y += h;
			}
		}

		int actionAt(int x, int y) const
		{
			if (popup.active())
				return -1;
			for (size_t i = 0; i < actionRects.size(); ++i)
				if (const auto& r = actionRects[i]; float(x) >= r[0] && float(x) < r[2] && float(y) >= r[1] && float(y) < r[3])
					return int(i);
			return -1;
		}

		// The selected units' actions along the bottom, in rows from the bottom up; the help for
		// the one under the mouse above them.
		void drawActions()
		{
			actionRects.clear();
			if (actions.empty() || popup.active())
				return;
			const float size = 40, gap = 4, sw = overlay->screenWidth(), sh = overlay->screenHeight();
			const int perRow = std::max(1, int((sw - 2 * 340) / (size + gap)));
			const int rows = (int(actions.size()) + perRow - 1) / perRow;
			for (size_t i = 0; i < actions.size(); ++i)
			{
				const int row = int(i) / perRow, column = int(i) % perRow;
				const int inRow = std::min(perRow, int(actions.size()) - row * perRow);
				const float x0 = (sw - float(inRow) * (size + gap) + gap) / 2 + float(column) * (size + gap);
				const float y0 = sh - 12 - float(rows - row) * (size + gap);
				actionRects.push_back({ x0, y0, x0 + size, y0 + size });
				const bool hot = int(i) == actionAt(mouseX, mouseY);
				overlay->rect(x0 - 2, y0 - 2, x0 + size + 2, y0 + size + 2, { 0.05f, 0.06f, 0.09f }, 0.85f, 4);
				if (const ButtonArt::Icon* ic = art.icon(actions[i].icon))
					overlay->image(ic->key, ic->bgra, ic->width, ic->height, 1, x0, y0, x0 + size, y0 + size, actions[i].enabled ? 1.0f : 0.35f);
				overlay->frame(x0 - 2, y0 - 2, x0 + size + 2, y0 + size + 2, hot ? Color{ 1, 0.9f, 0.6f } : Color{ 0.45f, 0.4f, 0.3f }, hot ? 1.0f : 0.7f, 4,
					hot ? 2.0f : 1.0f);
			}
			const int hover = actionAt(mouseX, mouseY);
			if (!busy)
				askActionHelp();
			if (hover >= 0 && !actionHelpText.empty())
			{
				const float w = 380, h = overlay->richHeight(actionHelpText, w - 20, 13, false) + 16;
				const auto& r = actionRects[size_t(hover)];
				const float x = std::clamp(r[0] - w / 2, 8.0f, sw - w - 8), y = std::max(8.0f, actionRects.front()[1] - 10 - h);
				overlay->rect(x, y, x + w, y + h, { 0.05f, 0.06f, 0.09f }, 0.95f, 6);
				overlay->frame(x, y, x + w, y + h, { 0.78f, 0.64f, 0.36f }, 0.6f, 6, 1);
				overlay->richBlock(actionHelpText, x + 10, y + 8, w - 20, 13, false, { 0.92f, 0.93f, 0.95f });
			}
		}

		// The selected unit (or whatever the host shows) in the lower left corner.
		void drawInfo()
		{
			if (info.empty())
				return;
			std::vector<std::wstring> lines;
			for (size_t at = 0; at <= info.size();)
			{
				const size_t end = std::min(info.find(L'\n', at), info.size());
				lines.push_back(info.substr(at, end - at));
				at = end + 1;
			}
			const float size = 13, line = 17;
			float w = 0;
			for (const auto& l : lines)
				w = std::max(w, overlay->width(l, size, &l == &lines.front()));
			const float h = line * float(lines.size()) + 12, x = 10, y = overlay->screenHeight() - h - 40;
			overlay->rect(x, y, x + w + 20, y + h, { 0.04f, 0.05f, 0.07f }, 0.8f, 6);
			for (size_t i = 0; i < lines.size(); ++i)
				overlay->text(lines[i], x + 10, y + 6 + line * float(i), size, i == 0 ? Color{ 1, 0.92f, 0.7f } : Color{ 0.92f, 0.93f, 0.95f }, 1, i == 0);
		}

		// The game's help for the plot the mouse rests on: where the screens show their help (as the
		// game's, over the map without a box), else next to the mouse.
		void askActionHelp()
		{
			if (const int hover = actionAt(mouseX, mouseY); hover != helpAction)
			{
				helpAction = hover;
				actionHelpText = hover >= 0 && actionHelp ? widen(actionHelp(hover)) : std::wstring();
			}
		}

		bool plotHelpWanted(std::pair<int, int> plot)
		{
			return plotHelp && !helpHidden && plot.first >= 0 && !panning && !orbiting && !overInterface();
		}

		// The mouse over the minimap or one of the interface's panels or controls.
		bool overInterface() const { return onMinimap(mouseX, mouseY) || (ui.active() && (ui.hovered() >= 0 || ui.solid(mouseX, mouseY))); }

		// (asked of the game between its updates; again now and then, as the units on it come and go)
		void askPlotHelp()
		{
			const auto plot = hoveredPlot();
			const bool bar = onCityBar();
			if (!plotHelpWanted(plot) || (plot == helpPlot && bar == helpBar && helpCombat == (pathing || goingTo) && clock - helpAsked <= 1.0))
				return;
			helpPlot = plot;
			helpBar = bar;
			helpCombat = pathing || goingTo;
			helpAsked = clock;
			plotHelpText = widen(plotHelp(plot.first, plot.second, bar));
			if (pathing || goingTo || bar)
				return;
			if (plotHelpSeen.size() > 512)
				plotHelpSeen.clear();
			plotHelpSeen[plot] = plotHelpText;
		}

		void drawPlotHelp()
		{
			const auto plot = hoveredPlot();
			if (!plotHelpWanted(plot))
			{
				helpPlot = { -1, -1 };
				return;
			}
			if (!busy)
				askPlotHelp();
			else if ((plot != helpPlot || helpBar) && !onCityBar() && !(pathing || goingTo))
			{
				if (const auto seen = plotHelpSeen.find(plot); seen != plotHelpSeen.end())
				{
					helpPlot = plot;
					helpBar = false;
					helpCombat = false;
					plotHelpText = seen->second;
				}
			}
			if (plot != helpPlot || helpBar != onCityBar() || helpCombat != (pathing || goingTo))
				return;
			if (plotHelpText.empty())
				return;
			if (ui.active())
			{
				ui.drawPlotHelp(*overlay, plotHelpText);
				return;
			}
			const float size = 13, w = 340, h = overlay->richHeight(plotHelpText, w - 16, size, false) + 10;
			float x = float(mouseX) + 18, y = float(mouseY) + 18;
			x = std::min(x, overlay->screenWidth() - w - 8);
			y = std::min(y, overlay->screenHeight() - h - 8);
			overlay->rect(x, y, x + w, y + h, { 0.04f, 0.05f, 0.07f }, 0.85f, 5);
			overlay->frame(x, y, x + w, y + h, { 0.6f, 0.55f, 0.4f }, 0.8f, 5);
			overlay->richBlock(plotHelpText, x + 8, y + 5, w - 16, size, false, { 0.92f, 0.93f, 0.95f });
		}

		// The players by score, as the game's scoreboard.
		void drawScores()
		{
			if (view->empty())
				return;
			const auto& players = view->map().players;
			std::vector<size_t> order;
			for (size_t i = 0; i < players.size(); ++i)
				if (players[i].alive && players[i].cities > 0 && !players[i].barbarian)
					order.push_back(i);
			std::ranges::sort(order, std::greater<>(), [&](size_t i) { return players[i].score; });
			const float right = overlay->screenWidth() - 12, size = 12.5f, line = 17;
			float y = 10;
			float width = 0;
			for (const size_t i : order)
				width = std::max(width, overlay->width(widen(players[i].civilization), size, true) + 70);
			if (order.empty())
				return;
			overlay->rect(right - width - 12, y - 4, right + 4, y + line * float(order.size()) + 4, { 0.05f, 0.06f, 0.08f }, 0.65f, 6);
			for (const size_t i : order)
			{
				const PlayerView& p = players[i];
				overlay->rect(right - width - 4, y + 3, right - width + 8, y + 13, p.primary, 1, 2);
				overlay->text(widen(p.civilization), right - width + 14, y, size, { 1, 1, 1 }, 1, true);
				overlay->text(std::format(L"{}  ({})", p.score, p.cities), right, y, size, { 1, 0.92f, 0.7f }, 1, false, Overlay::Align::Right);
				y += line;
			}
		}

		// The minimap in the lower right corner, with what the camera sees on it.
		// The map in the box (keeping its shape, at the box's bottom right), with the ground the
		// camera sees outlined.
		std::vector<uint8_t> hexPixels; // (the minimap's plots on the hex map, two pixels a plot)
		std::vector<uint8_t> screenHexPixels; // (a screen's minimap likewise)
		std::pair<uint64_t, uint64_t> screenHexFor{ ~0ull, ~0ull };
		// A picture of one pixel a plot as the plots stand on the hex map: two pixels a plot, the odd
		// rows a pixel east (on a map that goes round, the last pixel of an odd row is the first).
		// The picture's first row is the map's top one.
		size_t hexWide(size_t W) const { return view->map().wrapX ? 2 * W : 2 * W + 1; }
		std::vector<uint8_t> hexRows(const std::vector<uint8_t>& pixels, size_t W, size_t H) const
		{
			const size_t wide = hexWide(W);
			std::vector<uint8_t> out(wide * H * 4, 0);
			for (size_t row = 0; row < H && pixels.size() >= W * H * 4; ++row)
				for (size_t x = 0; x < W; ++x)
					for (size_t half = 0; half < 2; ++half)
					{
						const size_t column = (2 * x + ((H - 1 - row) & 1) + half) % wide;
						std::copy_n(&pixels[(row * W + x) * 4], 4, &out[(row * wide + column) * 4]);
					}
			return out;
		}
		// The part of the hex world's height above the top row's band (and below the bottom row's):
		// a row's band is 0.866 of a plot high round the plots' middles, the plots' points reach past it.
		float hexRowEdge() const { return (hex::kRadius - hex::kRowPitch / 2) * plot() / std::max(grid().worldH(), 1.0f); }
		uint64_t hexPixelsFor = ~0ull;
		void drawMinimap(float bx0, float by0, float bx1, float by1, bool background)
		{
			uint64_t version = 0;
			const auto& pixels = view->minimap(version);
			const auto& map = view->map();
			if (pixels.empty() || map.width <= 0 || bx1 <= bx0 || by1 <= by0)
				return;
			if (!background)
				--bx1, --by1; // (its last column and row left out, 200 by 121 of the script's 201 by 122: seen in Wine)
			// (hexagons: the world's own proportions, the rows closer than the plots are wide)
			const float aspect = hexMap() ? grid().worldH() / grid().worldW() : float(map.height) / float(map.width);
			const float w = std::min(bx1 - bx0, (by1 - by0) / aspect), h = w * aspect;
			// (in the middle of its place, black beside it, seen in Wine on a map of 150 by 104)
			const float x0 = std::round((bx0 + bx1 - w) / 2), y0 = std::round((by0 + by1 - h) / 2), x1 = x0 + w, y1 = y0 + h;
			minimapRect[0] = x0, minimapRect[1] = y0, minimapRect[2] = x1, minimapRect[3] = y1;
			if (background)
				overlay->rect(x0 - 4, y0 - 4, x1 + 4, y1 + 4, { 0.05f, 0.06f, 0.08f }, 0.8f, 4);
			else
				overlay->rect(bx0, by0, bx1, by1, { 0, 0, 0 }, 1);
			if (minimapGround[0].target.color)
				overlay->bitmap(minimapGround[0].target.color.get(), x0, y0, x1, y1, 1);
			if (hexMap())
			{
				// (hexagons: two pixels a plot, the odd rows a pixel east, as the plots stand; on a
				// map that goes round the last pixel of an odd row is the first)
				const size_t W = size_t(map.width), H = size_t(map.height), wide = hexWide(W);
				if (hexPixelsFor != version || hexPixels.size() != wide * H * 4)
				{
					hexPixelsFor = version;
					hexPixels = hexRows(pixels, W, H);
				}
				// (the rows are 0.866 of a plot apart, the first and the last plot's points stand out past them)
				const float edge = hexRowEdge() * (y1 - y0);
				overlay->image(hexPixels, uint32_t(wide), uint32_t(H), version, x0, y0 + edge, x1, y1 - edge);
			}
			else
				overlay->image(pixels, uint32_t(map.width), uint32_t(map.height), version, x0, y0, x1, y1);
			// The ground under the screen's corners.
			const Vec3 size = view->worldSize();
			// (on a minimap moved so that what the team has seen is in its middle: the camera's ground
			// where it is shown, the screen's corners kept around it)
			const auto [shiftX, shiftY] = view->minimapShift();
			const float offX = float(shiftX) / float(map.width) * size.x, offY = float(shiftY) / float(map.height) * size.y;
			const auto turned = [](float v, float n) { return n > 0 ? v - n * std::floor(v / n) : v; };
			const float tx = map.wrapX ? turned(camera.target.x - offX, size.x) - camera.target.x : -offX;
			const float ty = map.wrapY ? turned(camera.target.y - offY, size.y) - camera.target.y : -offY;
			// (from the map's exact place, not the whole pixel it is drawn from: 44 of 48 sides at twelve
			// zooms on the original's pixel, the others one off)
			const float px0 = (bx0 + bx1 - w) / 2, py1 = (by0 + by1 + h) / 2;
			const auto toMini = [&](Vec3 p) { return std::pair{ px0 + (p.x + tx) / size.x * w, py1 - (p.y + ty) / size.y * h }; };
			const int sw = int(overlay->screenWidth()), sh = int(overlay->screenHeight());
			const int sx[4] = { 0, sw - 1, sw - 1, 0 }, sy[4] = { 0, 0, sh - 1, sh - 1 };
			std::pair<float, float> c[4];
			for (int i = 0; i < 4; ++i)
			{
				const auto g = groundAt(sx[i], sy[i], camera.target.z);
				c[i] = toMini(g ? *g : camera.target);
			}
			// (a plain box, as wide as the middle of what is seen, a pixel's line: seen in Wine. Kept to
			// the place only: kept to the map, moved, it would show where the map ends)
			const float left = (c[0].first + c[3].first) / 2, right = (c[1].first + c[2].first) / 2;
			const float top = std::min(c[0].second, c[1].second), bottom = std::max(c[2].second, c[3].second);
			// (its line through the pixels the sides fall in: seen in Wine at zooms 0.30 to 0.53)
			const float l = std::clamp(std::floor(std::min(left, right)), bx0, bx1 - 1), r = std::clamp(std::floor(std::max(left, right)) + 1, l + 1, bx1);
			const float t = std::clamp(std::floor(std::min(top, bottom)), by0, by1 - 1), b = std::clamp(std::floor(std::max(top, bottom)) + 1, t + 1, by1);
			const Color white{ 1, 1, 1 };
			overlay->rect(l, t, r, t + 1, white, 1), overlay->rect(l, b - 1, r, b, white, 1);
			overlay->rect(l, t, l + 1, b, white, 1), overlay->rect(r - 1, t, r, b, white, 1);
		}

		// A screen's minimap, filling its place (its own map's proportions are the screen's).
		void drawScreenMinimap(float x0, float y0, float x1, float y1)
		{
			const ScreenMinimap& s = screenMinimap;
			const auto& map = view->map();
			const int W = s.width > 0 ? s.width : map.width, H = s.height > 0 ? s.height : map.height;
			if (W <= 0 || H <= 0 || x1 <= x0 || y1 <= y0)
				return;
			--x1, --y1; // (its last column and row left out, as the main interface's: the military advisor's in Wine)
			uint64_t mapVersion = 0;
			view->minimap(mapVersion);
			if (screenPixelsFor != std::pair{ s.version, mapVersion })
			{
				screenPixelsFor = { s.version, mapVersion };
				const bool sameMap = W == map.width && H == map.height;
				screenPixels = s.terrain && sameMap ? view->territoryMinimap(s.territory, s.wholeMap) : std::vector<uint8_t>();
				screenPixels.resize(size_t(W) * H * 4, 0);
				if (!s.terrain || !sameMap)
					for (size_t i = 3; i < screenPixels.size(); i += 4)
						screenPixels[i] = 255;
				for (size_t i = 0; i < s.colors.size() && i < size_t(W) * H; ++i)
					if (const uint32_t c = s.colors[i]; (c >> 24) != 0)
					{
						const size_t x = i % size_t(W), y = i / size_t(W);
						uint8_t* px = &screenPixels[(size_t(H - 1) - y) * size_t(W) * 4 + x * 4];
						const float a = float(c >> 24) / 255;
						const uint8_t r = uint8_t(c & 255), g = uint8_t((c >> 8) & 255), b = uint8_t((c >> 16) & 255);
						px[0] = uint8_t(px[0] + (b - px[0]) * a);
						px[1] = uint8_t(px[1] + (g - px[1]) * a);
						px[2] = uint8_t(px[2] + (r - px[2]) * a);
						px[3] = uint8_t(px[3] + (255 - px[3]) * a);
					}
			}
			overlay->rect(x0, y0, x1, y1, { 0, 0, 0 }, 1);
			if (const auto& ground = minimapGround[s.wholeMap].target.color; ground && s.terrain && W == map.width && H == map.height)
				overlay->bitmap(ground.get(), x0, y0, x1, y1, 1);
			// (hexagons: the plots as they stand, the odd rows half a plot east; the same map's only)
			const bool hexed = hexMap() && W == map.width && H == map.height;
			const float edge = hexed ? hexRowEdge() * (y1 - y0) : 0;
			if (hexed)
			{
				if (screenHexFor != screenPixelsFor || screenHexPixels.empty())
				{
					screenHexFor = screenPixelsFor;
					screenHexPixels = hexRows(screenPixels, size_t(W), size_t(H));
				}
				overlay->image(1, screenHexPixels, uint32_t(hexWide(size_t(W))), uint32_t(H), (s.version << 24) ^ mapVersion, x0, y0 + edge, x1, y1 - edge);
			}
			else
				overlay->image(1, screenPixels, uint32_t(W), uint32_t(H), (s.version << 24) ^ mapVersion, x0, y0, x1, y1);
			// (the flashing plots: each its own square, from nothing to its whole colour and back in
			// 0.393 s, whole for a moment at the top: measured on a film of the military advisor in
			// Wine, 60 pictures a second, within 5 of 100)
			const float pw = (x1 - x0) / (float(W) + (hexed && !map.wrapX ? 0.5f : 0.0f)), ph = (y1 - y0 - 2 * edge) / float(H);
			const float at = std::fmod(float(std::fmod(clock, 1000.0 * 0.393)) / 0.393f, 1.0f);
			const float on = std::min(1.0f, 1.13f * (1 - std::abs(2 * at - 1)));
			for (const auto& f : s.flashes)
			{
				const float fx = x0 + (float(f.x) + (hexed && (f.y & 1) ? 0.5f : 0.0f)) * pw, fy = y1 - edge - float(f.y + 1) * ph;
				const Color c{ float(f.color & 255) / 255, float((f.color >> 8) & 255) / 255, float((f.color >> 16) & 255) / 255 };
				overlay->rect(std::round(fx), std::round(fy), std::max(std::round(fx) + 1, std::round(fx + pw)), std::max(std::round(fy) + 1, std::round(fy + ph)), c, on);
			}
		}

		bool onMinimap(int x, int y) const
		{
			return minimapRect[2] > minimapRect[0] && float(x) >= minimapRect[0] && float(x) <= minimapRect[2] && float(y) >= minimapRect[1] &&
				float(y) <= minimapRect[3];
		}

		void jumpFromMinimap(int x, int y)
		{
			const Vec3 size = view->worldSize();
			const auto [shiftX, shiftY] = view->minimapShift();
			const auto& map = view->map();
			camera.target.x = (float(x) - minimapRect[0]) / (minimapRect[2] - minimapRect[0]) * size.x;
			camera.target.y = (minimapRect[3] - float(y)) / (minimapRect[3] - minimapRect[1]) * size.y;
			if (shiftX && map.width > 0)
				camera.target.x += float(shiftX) / float(map.width) * size.x;
			if (shiftX && map.wrapX)
				camera.target.x = std::fmod(camera.target.x, size.x);
			if (shiftY && map.height > 0)
				camera.target.y += float(shiftY) / float(map.height) * size.y;
			if (shiftY && map.wrapY)
				camera.target.y = std::fmod(camera.target.y, size.y);
			keepOnMap();
		}

		void frame(float dt)
		{
			// (the real time: dt is limited for the animations, and a stutter should show)
			const auto now = std::chrono::steady_clock::now();
			if (lastFrame != std::chrono::steady_clock::time_point{})
				frameStats.add(std::chrono::duration<double>(now - lastFrame).count());
			lastFrame = now;
			clock += dt;
			if (ui.barHeld())
				ui.holdBar(mouseX, mouseY);
			handlePad(dt);
			handleHeldKeys(dt);
			easeZoom(dt);
			easeGlide(dt);
			easeAngles(dt);
			easeTravel(dt);
			view->update(dt);
			for (auto& [nif, h] : heads)
				h.head->update(dt);
			for (auto& [key, m] : models)
				m.view->update(dt);
			render();
			renderer->present();
			// (a frame cap: the next frame no sooner than its share of the second after this one)
			if (maxFrameRate > 0)
			{
				const auto period = std::chrono::nanoseconds(1'000'000'000LL / maxFrameRate);
				const auto done = std::chrono::steady_clock::now();
				if (done < nextFrame)
					std::this_thread::sleep_until(nextFrame);
				nextFrame = std::max(nextFrame, done - period) + period;
			}
		}

		float windowDensity() const { return window ? SDL_GetWindowPixelDensity(window) : 1; }

		void updateUiScale() { overlay->setScale(uiScaleFor(uiPercent, windowDensity(), renderer->width(), renderer->height())); }

		void onEvent(const SDL_Event& e)
		{
			// (the window's points to the interface's units, which the mouse is in)
			const float density = SDL_GetWindowPixelDensity(window) / overlay->scale();
			const auto px = [&](float v) { return int(std::floor(v * density)); };
			switch (e.type)
			{
			case SDL_EVENT_KEY_DOWN:
				// (Alt+F4 closes, through SDL's close request; the option Mac keys moves the keys macOS
				// takes or a Mac has not to ones it sends, KeyMap.h)
				if (const unsigned k = keyOfSdl(e.key.key, int(e.key.scancode)))
				{
					const SDL_Keymod mod = e.key.mod;
					const Chord pressed{ k, (mod & SDL_KMOD_SHIFT) != 0, (mod & SDL_KMOD_CTRL) != 0, (mod & SDL_KMOD_ALT) != 0 };
					if (const auto c = macKey(pressed, (mod & SDL_KMOD_GUI) != 0, macKeys()))
						onKey(c->key, { c->shift, c->ctrl, c->alt });
				}
				break;
			case SDL_EVENT_TEXT_INPUT: // (typed into a popup's edit box, or a screen's)
				if (popup.active())
					for (const wchar_t c : widen(e.text.text))
						popup.character(c);
				else if (uiTextFocus)
					uiTyped += widen(e.text.text);
				break;
			case SDL_EVENT_MOUSE_MOTION:
				padPointer = false; // (the mouse's own, or a finger: no drawn pointer)
				padDevice.onMouse();
				onMouseMove(px(e.motion.x), px(e.motion.y));
				break;
			case SDL_EVENT_GAMEPAD_ADDED:
			{
				if (!SDL_OpenGamepad(e.gdevice.which))
					std::fprintf(stderr, "[input] gamepad %u: %s\n", unsigned(e.gdevice.which), SDL_GetError());
				break;
			}
			case SDL_EVENT_GAMEPAD_REMOVED:
				if (SDL_Gamepad* pad = SDL_GetGamepadFromID(e.gdevice.which))
					SDL_CloseGamepad(pad);
				break;
			case SDL_EVENT_GAMEPAD_AXIS_MOTION:
				if (e.gaxis.axis < SDL_GAMEPAD_AXIS_COUNT)
					padAxis[e.gaxis.axis] = e.gaxis.value;
				if (e.gaxis.axis <= SDL_GAMEPAD_AXIS_RIGHTY && padStickUsed(e.gaxis.value))
					padDevice.onPad();
				break;
			case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
			case SDL_EVENT_GAMEPAD_BUTTON_UP:
				if (const auto b = padButtonOfSdl(SDL_GetGamepadFromID(e.gbutton.which), e.gbutton.button))
				{
					padDevice.onPad();
					onPadButton(*b, e.gbutton.down);
				}
				break;
			case SDL_EVENT_MOUSE_BUTTON_DOWN:
			case SDL_EVENT_MOUSE_BUTTON_UP:
			{
				const bool down = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
				const int x = px(e.button.x), y = px(e.button.y);
				// (the middle button held turns the camera, as Ctrl with the right one, but not on the
				// city screen, whose camera holds)
				if (e.button.button == SDL_BUTTON_MIDDLE)
				{
					SDL_CaptureMouse(down);
					lastX = x, lastY = y;
					orbiting = down && !cityView;
				}
				else if (e.button.button == SDL_BUTTON_LEFT || e.button.button == SDL_BUTTON_RIGHT)
				{
					// (the double click is counted by the presses' own times: DoubleClick.h; a
					// button let go keeps its press's count)
					if (e.button.button == SDL_BUTTON_RIGHT)
					{
						if (down)
							doubleClick.reset();
						buttonClicks = 1;
					}
					else if (down)
						buttonClicks = doubleClick.press(e.button.timestamp, e.button.x, e.button.y);
					if (down)
						++inputs; // (a click is the player's too: inputCount)
					onButton(down && e.button.button == SDL_BUTTON_LEFT, down, x, y);
				}
				break;
			}
			case SDL_EVENT_MOUSE_WHEEL:
				if (const int notches = e.wheel.integer_y * (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1))
					onWheel(notches * 120);
				break;
			case SDL_EVENT_WINDOW_MOUSE_LEAVE: mouseX = -1; break;
			case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
				if (e.window.data1 > 0 && e.window.data2 > 0)
				{
					renderer->resize(uint32_t(e.window.data1), uint32_t(e.window.data2));
					updateUiScale();
				}
				break;
			case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
			case SDL_EVENT_QUIT: open = false; break;
			}
		}

		void saveScreenshot(const std::filesystem::path& path)
		{
			render();
			uint32_t w = 0, h = 0;
			const auto pixels = renderer->readback(w, h);
			writePng(path, pixels, w, h);
		}
	};

	MapWindow::MapWindow(const AssetResolver& assets, uint32_t width, uint32_t height, bool offscreen)
		: m(std::make_unique<Impl>(assets, width, height, offscreen))
	{
	}

	MapWindow::~MapWindow() = default;

	bool MapWindow::pump()
	{
		for (SDL_Event e; m->window && SDL_PollEvent(&e);)
			m->onEvent(e);
		return m->open;
	}

	void MapWindow::setMap(const MapSnapshot& snapshot, int focusX, int focusY, bool first)
	{
		m->view->setMap(snapshot);
		if (first)
			m->view->settleFog();
		if (!m->framed && !m->view->empty())
		{
			m->framed = true;
			if (focusX >= 0 && focusY >= 0)
				m->lookAt(focusX, focusY);
			else
				m->showWholeMap();
		}
	}

	void MapWindow::clearMap()
	{
		m->view->clear();
		m->framed = false;
		m->glide.reset();
		m->travelTo.reset();
		m->cityView = m->battleView = false;
		m->beforeCity.reset();
		m->beforeBattle.reset();
		m->globeFromDistance = 0; // (the globe view down)
		m->worldBuilder = false;
		m->actions.clear();
		m->actionClick.reset();
		m->helpAction = -2;
		m->info.clear();
		m->messages.clear();
		m->screenMinimap = {};
		m->plotMarks = {};
		m->helpPlot = { -1, -1 };
		m->plotHelpText.clear();
		m->plotHelpSeen.clear();
		m->plotHelp = {};
		// (the game's helpers: they point into the game that was)
		m->actionHelp = {};
		m->popupHelp = {};
		m->popup.set(nullptr);
		m->busy = false;
		m->clicks.clear();
		m->keys.clear();
		m->uiClicks.clear();
		m->status.clear();
		m->updateTitle();
	}
	void MapWindow::lookAt(int x, int y, float distanceInPlots) { m->lookAt(x, y, distanceInPlots); }
	void MapWindow::enterCityView(int x, int y) { m->enterCityView(x, y); }
	void MapWindow::leaveCityView() { m->leaveCityView(); }
	void MapWindow::centerOn(int x, int y)
	{
		m->centerOn(x, y);
		// (the plot cursor goes where the game looks: the unit it selected, the city it chose)
		if (m->padMode == PadMode::Cursor)
			m->padPlotX = x, m->padPlotY = y;
	}
	void MapWindow::centerOnPoint(float x, float y) { m->centerOnPoint(x, y); }
	void MapWindow::panToBattle(float x, float y) { m->panToBattle(x, y); }
	void MapWindow::lookAtPoint(float x, float y, float distanceInPlots) { m->lookAtPoint(x, y, distanceInPlots); }
	void MapWindow::enterBattleView(float x, float y, float dirX) { m->enterBattleView(x, y, dirX); }
	void MapWindow::leaveBattleView() { m->leaveBattleView(); }
	void MapWindow::frame(float dt) { m->frame(dt); }
	void MapWindow::saveScreenshot(const std::filesystem::path& png) { m->saveScreenshot(png); }
	void MapWindow::setScreenshotFolder(const std::filesystem::path& folder) { m->screenshotFolder = folder; }
	bool MapWindow::running() const { return m->running; }
	void MapWindow::setRunning(bool running)
	{
		m->running = running;
		m->updateTitle();
	}
	bool MapWindow::takeTurnRequest() { return std::exchange(m->turnRequest, false); }
	void MapWindow::copyText(const std::string& text) { SDL_SetClipboardText(text.c_str()); }
	void MapWindow::openPage(const std::string& address)
	{
		// (web pages only: the same call opens files and programs)
		if (address.starts_with("https://") || address.starts_with("http://"))
			SDL_OpenURL(address.c_str());
	}
	void MapWindow::setStatus(const std::string& text)
	{
		m->status = text;
		m->updateTitle();
	}
	std::pair<int, int> MapWindow::hoveredPlot() const { return m->hoveredPlot(); }
	std::optional<std::pair<int, int>> MapWindow::plotPixel(int x, int y) const
	{
		float sx = 0, sy = 0;
		// (water at its level, not the sea bed)
		const float wx = m->centreX(x, y), wy = m->centreY(x, y);
		if (m->view->empty() || !m->groundToScreen(wx, wy, std::max(0.0f, 0.012f * m->plot() - m->view->groundHeight(wx, wy)), sx, sy))
			return std::nullopt;
		if (sx < 0 || sy < 0 || sx >= m->overlay->screenWidth() || sy >= m->overlay->screenHeight())
			return std::nullopt;
		return std::pair{ int(std::floor(sx)), int(std::floor(sy)) };
	}
	void MapWindow::setPlotHelp(std::function<std::string(int x, int y, bool cityBar)> help) { m->plotHelp = std::move(help); }
	void MapWindow::setPlaying(bool playing)
	{
		m->playing = playing;
		m->fogWanted = playing; // you see what your team sees
		m->updateFog();
		m->updateTitle();
	}
	std::vector<MapWindow::PlotClick> MapWindow::takeClicks() { return std::exchange(m->clicks, {}); }
	std::vector<MapWindow::KeyPress> MapWindow::takeKeys() { return std::exchange(m->keys, {}); }
	void MapWindow::setActions(const std::vector<ActionButton>& actions)
	{
		if (actions == m->actions)
			return;
		m->actions = actions;
		m->helpAction = -2; // (another unit's)
	}
	std::optional<int> MapWindow::takeActionClick() { return std::exchange(m->actionClick, std::nullopt); }
	void MapWindow::setActionHelp(std::function<std::string(int action)> help)
	{
		m->actionHelp = std::move(help);
		m->helpAction = -2;
	}
	void MapWindow::setInfo(const std::string& text) { m->info = widen(text); }
	void MapWindow::setScreenMinimap(ScreenMinimap minimap) { m->screenMinimap = std::move(minimap); }

	void MapWindow::setGoingTo(bool goingTo) { m->goingTo = goingTo; }

	std::optional<std::pair<int, int>> MapWindow::pathTarget() const
	{
		// (OC4_PATH_AT=x,y: as if the button were held there, for a scripted game's screenshot)
		if (int px = 0, py = 0; std::getenv("OC4_PATH_AT") && std::sscanf(std::getenv("OC4_PATH_AT"), "%d,%d", &px, &py) == 2)
		{
			m->pathing = true;
			const auto p = m->plotUnder(px, py);
			return p.first >= 0 ? std::optional(p) : std::nullopt;
		}
		if ((!m->pathing && !m->goingTo && !m->padShowsPath()) || m->popup.active())
			return std::nullopt;
		// (in the go-to mode not over the interface's panels or the minimap: no plot is pointed at there)
		if (m->goingTo && !m->pathing && !m->padShowsPath() && m->overInterface())
			return std::nullopt;
		const auto p = m->hoveredPlot();
		return p.first >= 0 ? std::optional(p) : std::nullopt;
	}

	void MapWindow::setPath(PathView path) { m->path = std::move(path); }

	void MapWindow::triggerEffect(const std::string& nif, int x, int y, float fx, float fy, float degrees, float scale, float rate)
	{
		if (m->view)
			m->view->triggerEffect(nif, x, y, fx, fy, degrees, scale, rate);
	}

	void MapWindow::setPlotMarks(PlotMarks marks)
	{
		// (the circles are laid on the ground in the scene, under the units, as the original's)
		std::vector<MapView::GroundCircle> circles;
		for (const auto& k : marks.marks)
			if (Impl::onGround(k))
				circles.push_back({ k.x, k.y, k.color, k.alpha });
		if (m->view)
			m->view->setGroundCircles(std::move(circles));
		m->plotMarks = std::move(marks);
	}

	void MapWindow::setLayers(Layers layers)
	{
		m->layers = layers;
		// (the grid and the bare map: the view's own toggles, when the game's change)
		if (layers.grid != m->layersApplied.grid)
			m->view->options.grid = layers.grid;
		if (layers.bare != m->layersApplied.bare)
			// (what goes, seen in the original on Windows: the units, the cities' bars and the icons over the
			// map; the rivers, roads, cities and improvements stay: testgames/shots/pn50-feedback2/k0, k1)
			m->view->options.units = m->view->options.banners = !layers.bare;
		m->layersApplied = layers;
	}

	void MapWindow::setCameraAngles(float turnDegrees, float pitchDegrees, bool satellite)
	{
		m->baseTurn = turnDegrees * 3.14159265f / 180;
		m->basePitch = pitchDegrees * 3.14159265f / 180;
		m->satellite = satellite ? 1.0f : 0.0f;
	}

	// F11 (seen in Wine, backlog #128): the camera glides out to its farthest, straight down over
	// the point it looks at, in about a second; again, back to the distance and tilt it had.
	void MapWindow::setGlobeView(bool up)
	{
		if (up == m->globeShown())
			return;
		if (up)
		{
			m->globeFromDistance = m->zoomTo > 0 ? m->zoomTo : m->camera.distance;
			m->globeFromTilt = m->tilt;
			m->tilt = 0;
			m->zoomTo = m->farthestZoom();
		}
		else
		{
			const MapSnapshot& s = m->view->map();
			m->zoomTo = m->globeFromDistance > 0 && m->globeFromDistance <= s.globeDistance ? m->globeFromDistance : s.cameraStartDistance;
			m->tilt = m->globeFromTilt;
			m->globeFromDistance = 0;
		}
		m->zoomEase = 0.19f;
		m->updatePitch();
	}

	MapView& MapWindow::mapView() { return *m->view; }
	bool MapWindow::globeShown() const { return m->globeShown(); }

	void MapWindow::setGraphics(Graphics g)
	{
		auto& o = m->view->options;
		o.healthBars = g.healthBars;
		o.frozen = g.frozen;
		o.effects = g.effects;
		o.globeBuildings = g.globeBuildings;
		m->lowMovieQuality = g.lowMovieQuality;
		if (m->renderer)
		{
			m->renderer->setLowResTextures(g.lowResTextures);
			m->renderer->setSamples(uint32_t(std::max(1, g.samples)));
		}
		setFullscreen(g.fullscreen);
	}

	void MapWindow::setArtParts(uint32_t parts)
	{
		if (parts == m->resolver.artParts())
			return;
		const auto start = std::chrono::steady_clock::now();
		const std::vector<std::string> keys = m->resolver.setArtParts(parts);
		if (keys.empty())
			return;
		m->renderer->reloadTextures(m->resolver, keys);
		m->art.forget(keys);
		m->view->reloadArt(keys);
		if (m->resolver.artTheme() != m->themeFile)
		{
			m->readTheme();
			m->ui.themeChanged();
			m->popup.themeChanged();
		}
		std::printf("  art parts %x: %zu files, %.0f ms\n", parts, keys.size(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
	}

	void MapWindow::setFullscreen(bool on)
	{
		if (!m->window || on == m->fullscreen)
			return;
		m->fullscreen = on;
		// (borderless over the whole monitor the window is on)
		SDL_SetWindowFullscreen(m->window, on);
	}

	void MapWindow::setYieldSymbols(std::array<std::string, 3> symbols)
	{
		for (size_t i = 0; i < 3; ++i)
			m->yieldSymbols[i] = widen(symbols[i]);
	}

    void MapWindow::setWorldBuilder(bool on)
    {
		if (on == m->worldBuilder)
			return;
		m->worldBuilder = on;
		m->updateFog();
    }

	void MapWindow::setFogOfWarOff(bool off)
	{
		if (off == m->fogOff)
			return;
		m->fogOff = off;
		m->updateFog();
	}

	void MapWindow::setGameFontLayout(std::vector<ButtonArt::FontGroup> groups) { m->art.setFontLayout(std::move(groups)); }

	void MapWindow::setCursorFile(const std::filesystem::path& file)
	{
		if (file == m->cursorFile)
			return;
		m->cursorFile = file;
		if (!m->window)
			return;
		auto [it, added] = m->cursors.try_emplace(file, nullptr);
		if (added && !file.empty())
			it->second = loadCursorFile(file);
		SDL_SetCursor(it->second ? it->second : SDL_GetDefaultCursor());
	}

	void MapWindow::mouseClick(int x, int y, bool twice, Modifiers held)
	{
		m->scriptHeld = held;
		m->onMouseMove(x, y);
		for (int n = 1; n <= (twice ? 2 : 1); ++n)
		{
			m->buttonClicks = n;
			m->onButton(true, true, x, y);
			m->onButton(false, false, x, y);
		}
		m->buttonClicks = 1;
		m->scriptHeld = {};
	}

	void MapWindow::mouseDrag(int x0, int y0, int x1, int y1, int steps)
	{
		m->onMouseMove(x0, y0);
		m->onButton(true, true, x0, y0);
		for (int i = 1; i <= steps; ++i)
			m->onMouseMove(x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps);
		m->onButton(true, false, x1, y1);
	}

	void MapWindow::mouseMove(int x, int y) { m->onMouseMove(x, y); }

	void MapWindow::mouseButton(int x, int y, bool left, bool down)
	{
		m->onMouseMove(x, y);
		m->onButton(left && down, down, x, y); // (as SDL's: a button let go says not which)
	}

	std::optional<MapWindow::PlotClick> MapWindow::clickAt(int x, int y, bool right) const
	{
		// (a city's bar stands for the city, as the original's)
		const auto bar = m->view->cityBarAt(float(x), float(y));
		const auto figure = bar ? std::nullopt : m->figureUnder(x, y);
		const auto p = bar ? *bar : figure ? *figure : m->plotUnder(x, y);
		if (p.first < 0)
			return std::nullopt;
		PlotClick c;
		c.x = p.first, c.y = p.second, c.right = right, c.onFigure = figure.has_value(), c.onCityBar = bar.has_value();
		return c;
	}
	void MapWindow::setMessages(const std::vector<Message>& messages)
	{
		m->messages.clear();
		for (const Message& message : messages)
			m->messages.push_back({ widen(message.text), message.color });
	}
	void MapWindow::setMessagePlaces(std::vector<MessagePlace> places) { m->messagePlaces = std::move(places); }
	void MapWindow::setUnitPlaces(std::vector<MessagePlace> places) { m->unitPlaces = std::move(places); }
	void MapWindow::setPopup(const PopupView* popup) { m->popup.set(popup); }
	std::optional<MapWindow::PopupAnswer> MapWindow::takePopupAnswer() { return m->popup.takeAnswer(); }
	void MapWindow::setBusy(bool busy) { m->busy = busy; }

	void MapWindow::askHelp()
	{
		m->askActionHelp();
		m->askPlotHelp();
	}
	void MapWindow::setEdgeScroll(bool on) { m->edgeScroll = on; }
	void MapWindow::setMaxFrameRate(int fps) { m->maxFrameRate = std::clamp(fps, 0, 1000); }
	void MapWindow::setSoundHandler(std::function<void(const std::string& tag, float x, float y)> handler)
	{
		if (m->view)
			m->view->setSoundHandler(std::move(handler));
	}
	void MapWindow::setMovieSound(std::function<uint64_t(std::shared_ptr<const audio::Pcm>)> play, std::function<void(uint64_t)> stop)
	{
		m->playMovieSound = std::move(play);
		m->stopMovieSound = std::move(stop);
	}
	std::vector<std::string> MapWindow::takeMoviesDone() { return std::exchange(m->moviesDone, {}); }
	MapWindow::Look MapWindow::look() const
	{
		const float p = m->view ? m->view->plotSize() : 1;
		const Vec3 eye = m->camera.eye();
		// (hexagons: the points in plot units, PlotGrid)
		if (m->view && m->view->map().hex)
		{
			PlotGrid::Point t = m->view->grid().units(m->camera.target.x, m->camera.target.y), e = m->view->grid().units(eye.x, eye.y);
			// (round a wrapping world the target may lie up to half a plot past the seam, where the odd
			// rows reach: still a plot of the map, not column -1; seen on Windows, "camera over plot -1,13")
			if (const float w = float(m->view->map().width); m->view->map().wrapX && w > 0)
				t.x = t.x < 0 ? t.x + w : t.x >= w ? t.x - w : t.x;
			return { t.x, t.y, m->camera.distance / p, e.x, e.y, eye.z / p };
		}
		return { m->camera.target.x / p, m->camera.target.y / p, m->camera.distance / p, eye.x / p, eye.y / p, eye.z / p };
	}
	std::vector<uint32_t> MapWindow::terrainColors() const { return m->view ? m->view->terrainColors() : std::vector<uint32_t>{}; }
	void MapWindow::setPopupHelp(std::function<std::string(int item)> help) { m->popupHelp = std::move(help); }
	void MapWindow::setUiWheel(std::function<bool(int x, int y, int delta)> wheel) { m->uiWheel = std::move(wheel); }
	void MapWindow::setUi(std::vector<UiItem> items) { m->ui.set(std::move(items)); }
	uint32_t MapWindow::width() const { return uint32_t(uiUnits(m->renderer->width(), m->overlay->scale())); }
	uint32_t MapWindow::height() const { return uint32_t(uiUnits(m->renderer->height(), m->overlay->scale())); }
	void MapWindow::setUiScale(int percent)
	{
		if (percent == m->uiPercent)
			return;
		m->uiPercent = percent;
		m->updateUiScale();
	}
	void MapWindow::setFrameRateShown(bool shown) { m->showFrameRate = shown; }
	void MapWindow::setUiTakesKeys(bool takes, bool mapBehind)
	{
		// (the next screen starts with the arrows the map's again; with none up before either, a
		// choice is the gamepad's among the main interface's buttons, and stays)
		if (!takes && m->uiTakesKeys)
			m->ui.clearKeyChoice();
		m->uiTakesKeys = takes;
		m->uiMapBehind = mapBehind;
	}
	void MapWindow::setHelpHidden(bool on) { m->helpHidden = on; }
	void MapWindow::setTalking(bool on) { m->talking = on; }
	void MapWindow::setSelectedCities(std::vector<std::pair<int, int>> cities) { m->selectedCities = std::move(cities); }
	void MapWindow::clearKeyChoice() { m->ui.clearKeyChoice(); }
	void MapWindow::setWasdPan(bool on) { m->wasdPan = on; }
	void MapWindow::setLeftDragPan(bool on) { m->leftDragPan = on; }
	bool MapWindow::wasdPan() const { return m->wasdPan; }
	std::optional<bool> MapWindow::takeWasdPanToggle() { return std::exchange(m->wasdToggled, std::nullopt); }
	void MapWindow::setAutoEndTurn(bool on) { m->autoEndTurn = on; }
	std::optional<bool> MapWindow::takeAutoEndTurnToggle() { return std::exchange(m->autoEndTurnToggled, std::nullopt); }
	unsigned MapWindow::inputCount() const { return m->inputs; }
	void MapWindow::pressKey(unsigned key) { m->onKey(key); }
	MapWindow::UiDisplay MapWindow::uiDisplay() const { return { m->renderer->width(), m->renderer->height(), m->windowDensity() }; }
	bool MapWindow::uiActive() const { return m->ui.active(); }
	std::vector<MapWindow::UiClick> MapWindow::takeUiClicks()
	{
		// (a scroll bar held: its latest, for the item as the screens have it now)
		if (const auto bar = m->ui.takeBarClick())
			m->uiClicks.push_back(*bar);
		return std::exchange(m->uiClicks, {});
	}
	void MapWindow::chooseFolder(const std::string& start)
	{
		SDL_ShowOpenFolderDialog(
			[](void* self, const char* const* files, int) {
				auto& impl = *static_cast<Impl*>(self);
				const std::lock_guard lock(impl.folderMutex);
				impl.chosenFolder = files && files[0] ? std::string(files[0]) : std::string();
			},
			m.get(), m->window, start.empty() ? nullptr : start.c_str(), false);
	}
	std::optional<std::string> MapWindow::takeChosenFolder()
	{
		const std::lock_guard lock(m->folderMutex);
		return std::exchange(m->chosenFolder, std::nullopt);
	}
	void MapWindow::setUiTextFocus(bool focus) { m->uiTextFocus = focus; }
	std::wstring MapWindow::takeUiTyped() { return std::exchange(m->uiTyped, {}); }
	void MapWindow::typeText(const std::string& utf8)
	{
		if (m->popup.active())
			for (const wchar_t c : widen(utf8))
				m->popup.character(c);
		else if (m->uiTextFocus)
			m->uiTyped += widen(utf8);
	}
	int MapWindow::uiHovered() const { return m->ui.hovered(); }
	void MapWindow::hoverUi(int item) { m->ui.hoverItem(item); }
	int MapWindow::textWidth(const std::string& markup, int font) const
	{
		const float size = font >= 0 ? m->ui.textSize(font) : m->theme.loaded() ? m->theme.font(2).size : 14;
		return int(std::ceil(m->overlay->richWidth(widen(markup), size, font == 0 || font == 4)));
	}
	int MapWindow::textHeight(const std::string& markup, int width, int font) const
	{
		return int(std::ceil(m->overlay->richHeight(widen(markup), float(std::max(20, width)), m->ui.textSize(font), font == 0 || font == 4)));
	}
	std::array<float, 8> MapWindow::tableRow(const std::string& style) const
	{
		if (const Theme::Table* t = m->theme.loaded() ? m->theme.table(style) : nullptr)
			return { t->cellHeight, t->content[1], t->content[3], t->headerHeight, t->border[0], t->border[1], t->border[2], t->border[3] };
		return { 24, 2, 2, 22, 0, 0, 0, 0 };
	}
	std::array<float, 6> MapWindow::panelLayout(const std::string& style) const
	{
		const Theme::Panel* p = m->theme.loaded() ? m->theme.panel(style) : nullptr;
		return p ? std::array<float, 6>{ p->emptyTitle, p->margin[0], p->margin[1], p->margin[2], p->margin[3], p->stoneTitle ? 1.0f : 0.0f } : std::array<float, 6>{};
	}
	std::pair<int, int> MapWindow::mousePosition() const { return { m->mouseX, m->mouseY }; }
	std::string MapWindow::cameraText() const
	{
		const float p = m->plot();
		return std::format("camera at {:.1f},{:.1f} (height {:.0f}), {:.1f} plots away, pitch {:.2f}", m->view ? m->view->grid().units(m->camera.target.x, m->camera.target.y).x : m->camera.target.x / p,
			m->view ? m->view->grid().units(m->camera.target.x, m->camera.target.y).y : m->camera.target.y / p,
			m->camera.target.z, m->camera.distance / p, m->camera.pitch);
	}
	void MapWindow::setUiHelp(const std::string& text, float x, float y, float width, bool expandRight, bool expandDown, bool framed, int fit, bool floating)
	{
		m->ui.setHelp(text, x, y, width, expandRight, expandDown, framed, fit, floating);
	}
	void MapWindow::pressKeys(const std::string& keys)
	{
		for (const char c : keys)
			if (c != 'S' && c != 's') // (not a screenshot of its own)
				m->onKey(unsigned(std::toupper(static_cast<unsigned char>(c))));
	}
	const std::vector<std::string>& MapWindow::problems() const { return m->view->problems(); }
}
