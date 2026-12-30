#pragma once

#include "render/Input.h"
#include "audio/Audio.h"

// A window with the map view: the camera (looking north as in the game; drag or arrow keys
// to move, wheel to zoom, right drag or Q/E (Ctrl+Q/E while playing) to turn), display
// toggles and the game controls the host polls. Plain C++20 interface: the host includes it
// with the SDK's headers.
//
// Keys: Space runs or pauses the AI, N plays one turn; with Ctrl (or alone while watching):
// G grid, B borders, F features, I improvements, resources and roads, U units, P unit
// flags, C cities, L city banners, V the active player's view (fog of war), S saves a
// screenshot; Home the whole map, Esc closes. The minimap (lower right) moves the camera
// where it is clicked. While playing, clicks on plots and the other keys go to the host:
// the view's toggles are then only Ctrl+I, U, V and P (the game has hotkeys on the
// others: Ctrl+S saves, Ctrl+B bares the map, Ctrl+G is Go To Type, Ctrl+F builds a fort,
// Home is the next city) and Ctrl+Shift+S the screenshot.

#include "core/AssetResolver.h"
#include "render/ButtonArt.h"
#include "render/GpuFacts.h"
#include "render/MapSnapshot.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace oc4::render
{
	class MapView;
	// Where a model's landscape is seen from (ModelView.cpp's kSceneCameras, in this order).
	enum class SceneView { Land, LandUnit, Sea, SeaUnit, Coast, Sky };

	class MapWindow
	{
	public:
		// offscreen: no window, for screenshots.
		MapWindow(const AssetResolver& assets, uint32_t width, uint32_t height, bool offscreen);
		~MapWindow();

		// Processes window messages; false once the window is closed.
		bool pump();
		// The first map frames the camera on the active player's capital (focusX/Y) or the middle.
		// first: a game's first map, whose fog of war is there at once (it fades to later changes).
		void setMap(const MapSnapshot& snapshot, int focusX = -1, int focusY = -1, bool first = false);
		// The game left for the main menu: the window stays, empty, as before the first game; the
		// next game's setMap frames its own start.
		void clearMap();
		// (distanceInPlots below 0: the game's start distance, CAMERA_START_DISTANCE)
		void lookAt(int x, int y, float distanceInPlots = -1);
		// Moves the camera over the plot, keeping its distance.
		void centerOn(int x, int y);
		// The same over a point of the map, in plots (10.5: the middle of the plot 10): a battle's,
		// between the attacker's plot and the defender's.
		void centerOnPoint(float x, float y);
		// Whether a point of the map (plots) is in view, a share `edge` of the map's part of the
		// screen in from its sides; whether the camera is still on its way somewhere (centerOnPoint, a glide).
		bool pointInView(float x, float y, float edge = 0) const;
		bool travelling() const;
		// A battle without Combat Zoom: over its point, and back at its end (leaveBattleView).
		void panToBattle(float x, float y);
		// Jumps over a point of the map (plots) at this eye distance (plots): no travel.
		void lookAtPoint(float x, float y, float distanceInPlots);
		// Combat Zoom: the camera glides in close over a battle's point (in plots), turned towards the
		// attack (dirX: its east-west share, -1..1), and back out to where it was at the battle's end.
		void enterBattleView(float x, float y, float dirX);
		void leaveBattleView();
		// The city screen: the camera flies down to look straight down at the city (again for
		// another city's screen), and back to where it was when the screen closes.
		void enterCityView(int x, int y);
		void leaveCityView();
		// The interface's size: its units (UiScale.h), which the screens, the mouse and the
		// click positions are in.
		uint32_t width() const;
		uint32_t height() const;
		// A menu or a screen is up over the map: Tab starts choosing on it with the keys, then the
		// arrows choose instead of moving the map and Return and Space use what they chose. With
		// no map behind it (the main menu) the arrows choose at once.
		void setUiTakesKeys(bool takes, bool mapBehind = true);
		// An edit box of the screens has the keys: what is typed (Backspace '\b', Enter '\r',
		// Esc '\x1b') waits for takeUiTyped, and the game's hotkeys are left alone.
		void setUiTextFocus(bool focus);
		std::wstring takeUiTyped();
		// Text typed as the keyboard types it (a scripted menu's 'text').
		void typeText(const std::string& utf8);
		// The keyboard's choice ends (a talk's answers changed: Return is the talk's again).
		void clearKeyChoice();
		void pressKey(unsigned key); // (as if typed)
		// W A S D pan the map as the arrows do (the letters alone, no menu up; WasdPan.h).
		// Ctrl+Shift+W turns it off (only while on: BtS has the key too): takeWasdPanToggle has what it was changed to since last asked.
		void setWasdPan(bool on);
		bool wasdPan() const;
		// The left button alone drags the map while playing (both buttons always do, as the original's).
		void setLeftDragPan(bool on);
		std::optional<bool> takeWasdPanToggle();
		// Idle turns end by themselves (the game's AutoEndTurn): Ctrl+Shift+E changes it, as above.
		void setAutoEndTurn(bool on);
		std::optional<bool> takeAutoEndTurnToggle();
		// The player's keys and clicks so far (the window's own toggles not counted).
		unsigned inputCount() const;
		// The frame rate in the corner (Ctrl+Shift+F changes it).
		void setFrameRateShown(bool shown);
		// The interface's scale in percent, 0 for the window's density.
		void setUiScale(int percent);
		struct UiDisplay
		{
			uint32_t width = 0, height = 0; // pixels
			float density = 1;
		};
		UiDisplay uiDisplay() const;
		// Renders a frame (dt seconds after the last) and shows it.
		void frame(float dt);
		void saveScreenshot(const std::filesystem::path& png);
		// Where the S key saves its screenshots (default: the working folder).
		void setScreenshotFolder(const std::filesystem::path& folder);

		// Set by the user: the AI keeps playing; one more turn is asked for.
		bool running() const;
		void setRunning(bool running);
		bool takeTurnRequest();
		// Shown in the title next to the plot under the cursor.
		void setStatus(const std::string& text);
		// Puts a text (UTF-8) on the clipboard, for the player to paste elsewhere. (An edit box of
		// the screens takes what is on it with Ctrl+V.)
		static void copyText(const std::string& text);
		static void openPage(const std::string& address); // a web page, in the player's browser
		// Playing: clicks on plots (left without moving the mouse, or right) and the keys (but
		// the view's: Ctrl with its letters, Home) are the host's to take.
		struct PlotClick
		{
			int x = -1, y = -1;
			bool right = false, shift = false, ctrl = false, alt = false;
			bool onFigure = false; // on a unit's figure (the plot is the unit's)
			bool either = false;   // (the gamepad's plot cursor: `right` is the host's to say, see PadAction::Kind::PlotAct)
			bool clear = false;    // (the gamepad's B: no plot's click, the selection let go)
			bool twice = false;    // the second click of a double click
			bool onCityBar = false; // on a city's name bar (the plot is the city's)
			float fx = -1, fy = -1; // the point of the ground clicked, in plots (hoveredPoint), -1 none
		};
		void setPlaying(bool playing);
		std::vector<PlotClick> takeClicks();
		struct KeyPress
		{
			unsigned key = 0; // virtual-key code
			bool shift = false, ctrl = false, alt = false;
		};
		std::vector<KeyPress> takeKeys();

		// The selected units' actions (the game's action buttons): their icons along the bottom,
		// dimmed when they cannot be done now. A click on one is the host's to take; the help for
		// the one under the mouse comes from it.
		struct ActionButton
		{
			std::string icon; // button art, as for popups
			bool enabled = true;
			bool operator==(const ActionButton&) const = default;
		};
		void setActions(const std::vector<ActionButton>& actions);
		std::optional<int> takeActionClick();
		void setActionHelp(std::function<std::string(int action)> help);
		// Shown in the lower left corner (the selected unit), lines.
		void setInfo(const std::string& text);
		// The game's messages to the player, at the top in the middle as the original shows them:
		// lines with the screens' markup (UTF-8), newest first, each in its colour.
		struct Message
		{
			std::string text;
			Color color{ 1, 1, 1 };
		};
		void setMessages(const std::vector<Message>& messages);
		// The places of the messages that have one, each with its picture in a bubble on the map
		// (onScreen: while the plot is in view; offScreen: at the view's edge while it is not).
		struct MessagePlace
		{
			std::string button; // (empty: the game's warning sign)
			Color color{ 1, 1, 1 };
			int x = 0, y = 0;
			bool offScreen = false, onScreen = false;
		};
		void setMessagePlaces(std::vector<MessagePlace> places);
		void setUnitPlaces(std::vector<MessagePlace> places); // (the unit layer's, shown while it is on)

		// A popup to answer (the game's own: what to build, what to research, ...), over the
		// map; while it is up, clicks and keys go to it.
		struct PopupView
		{
			struct Item
			{
				enum class Kind : uint8_t
				{
					Text, Button, Radio, Check, Separator, Image, Edit
				};
				Kind kind = Kind::Text;
				std::string text; // UTF-8, lines (an edit box: what it starts with)
				std::string icon; // a DDS, or ",<file>,<atlas>,<column>,<row>" (64 pixel cells)
				int group = 0;    // radio buttons and checkboxes
				enum class Control : uint8_t
				{
					Radio, PullDown, ListBox
				};
				Control control = Control::Radio; // what a radio item is one of: a pull down's or list box's entry
				bool checked = false;
				float width = 0, height = 0; // a picture: the size it is asked at (0: its own)
				bool centred = false;        // a button: its text centred on it
				bool enabled = true;         // a button: whether it can be chosen (an event's choice the player cannot take cannot)
				int spinStep = 0, spinMin = 0, spinMax = 0; // an edit box that is a spin box: its arrows' step, its bounds
			};
			uint64_t serial = 0; // another popup when it changes
			std::string header;
			std::vector<Item> items;
			bool okButton = false;
			bool menu = false; // the game menu's style (Window_NoTitleBar_Style): narrower, at the same place
			bool escape = true; // Esc closes it (in the original only the game's menu)
		};
		void setPopup(const PopupView* popup); // nullptr: none
		struct PopupAnswer
		{
			int item = -1;            // the button clicked; -1 OK
			std::vector<int> radio;   // the radio buttons chosen (one per group)
			std::vector<int> checked; // the checkboxes ticked
			std::vector<std::pair<int, std::string>> edits; // each edit box's text (UTF-8)
			bool dismissed = false;   // closed with Esc
		};
		std::optional<PopupAnswer> takePopupAnswer();
		// The help for the popup item under the mouse (lines; the game's help for its widget).
		void setPopupHelp(std::function<std::string(int item)> help);
		// The mouse wheel at (x, y) over the screens: true if something there scrolled (the map
		// does not zoom under the screens either way).
		void setUiWheel(std::function<bool(int x, int y, int delta)> wheel);
		// The game runs on another thread now: the window asks nothing of it (no help for the
		// plot, the buttons or the popup, no scrolling of the screens) until it is idle again.
		void setBusy(bool busy);
		// Between two of the game's updates: the help for what the mouse is over, asked now.
		void askHelp();
		// The mouse at the window's edge scrolls the map (off for scripted runs).
		void setEdgeScroll(bool on);
		// At most this many frames a second (CivilizationIV.ini's SetMaxFrameRate; 0: no cap).
		void setMaxFrameRate(int fps);
		// A page nobody sees draws every picture all the same (off: one a second; the browser version only).
		void setDrawHidden(bool on);
		// Map resolution: the map drawn at this per cent of the window's width and height and
		// stretched over it (Renderer::setSceneScale); the interface keeps the window's pixels.
		void setRenderScale(int percent);
		// What the graphics card and the screen are (Renderer::gpuFacts).
		GpuFacts gpuFacts() const;
		// Low Resolution Textures: these groups' textures at half size (Renderer::TextureGroup bits).
		// A change loads the textures again at once, a part each frame, behind this picture (the
		// game's loading screen's) with this line (UTF-8) and a progress bar.
		void setHalfTextures(uint32_t groups, const std::string& picture, const std::string& line);
		// The map's view, for the debug mode's windows.
		MapView& mapView();
		// Each terrain's colour on the minimap (BGRA8), by terrain type; empty before the first map.
		std::vector<uint32_t> terrainColors() const;
		// The sounds the units' animations call for (an audio script's tag, where: plot units).
		void setSoundHandler(std::function<void(const std::string& tag, float x, float y)> handler);
		// A movie's sound started (its voice) and stopped when the movie goes.
		void setMovieSound(std::function<uint64_t(std::shared_ptr<const audio::Pcm>)> play, std::function<void(uint64_t)> stop);
		// The movies (UiItem::Movie, by their texture) shown to their end since last asked.
		std::vector<std::string> takeMoviesDone();
		// Where the camera looks (plot units: plot x spans [x, x + 1)) and from how far (plots).
		struct Look
		{
			float x = 0, y = 0, distance = 0;
			float eyeX = 0, eyeY = 0, eyeZ = 0; // where the camera is (plot units, its height too)
		};
		Look look() const;

		// The game's Python screens (the main interface, the city screen, ...): what their
		// widgets draw, back to front, in window pixels. While there are any they are the
		// interface: the window's own status, scores and action buttons give way and the
		// minimap goes where they put it.
		struct UiItem
		{
			enum class Kind : uint8_t
			{
				Panel, Image, ImageButton, Button, CheckBox, Label, Text, Multiline, Bar, Line, Header, Cell, Dropdown, EndTurnText,
				EndTurnButton, Minimap, Graphic, Separator, Edit, Slider, Graph, Flag, Scrollbar, Leaderhead, Model, Movie,
				Row, // a table's or list box's row, under its cells (flags 1: an Alt_ one; state: selected; flags 2: the table's background)
				Plot
			};
			Kind kind = Kind::Panel;
			float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
			bool clipped = false;
			float clip[4]{};
			std::string style;  // the theme's style, or a PanelStyles / ButtonStyles number
			std::string text;   // UTF-8, with the screens' markup (<font=2>, <color=...>)
			std::string texture, texture2;
			int font = 1;       // FontTypes
			int flags = 1;      // 1 left, 2 right, 4 centred (x0 is the anchor)
			bool state = false, enabled = true;
			bool hoverLight = false; // (lit under the mouse, additively, with a soft rim: the World Builder palette's pictures, as in Wine)
			bool pulse = false; // (a button that glows on and off: the action recommended, GFC's multi list pulse)
			bool listItem = false; // (a multi list's button: in the theme's MultiList_Item skins)
			bool interactive = false; // takes clicks and has help
			bool mainInterface = false; // the main interface's: under a menu the keys do not reach it
			bool besidePopup = false;   // ... but clicked though a popup is up, which keeps the rest's clicks (a multiplayer game's players)
			bool blocks = false;      // a screen's own panel or picture over the main interface: what is under it takes no clicks
			bool hasColor = false;
			Color color{};
			float alpha = 1;
			float barStart = 0, barPercent = 0; // (a scroll bar's: where its grip starts, how long it is, as parts of it)
			// A graph's filled layers (BGRA8), in the middle of its box, and its labels, under it and up its left side.
			std::shared_ptr<const std::vector<uint8_t>> picture;
			int pictureWidth = 0, pictureHeight = 0;
			uint64_t pictureVersion = 0;
			std::wstring labelX, labelY;
			bool barLast = false; // a stacked bar's last part (its rim goes over them all)
			// A slider (style "v" or "h", then "down"/"up" for the side the theme's fill is on):
			// barStart is where its grip is along it (0 top / left .. 1); it follows the mouse
			// while held.
			// A leader's head: its art (texture the NIF, texture2 the KFM, and the background
			// KFM), its button where the art cannot be drawn, its attitude (AttitudeTypes), the
			// gesture last asked of it (LeaderheadAction) and how many have been asked.
			std::string leaderBackground, leaderButton;
			int attitude = -1, action = -1, actionSerial = 0;
			// A model on its own (Model: texture the NIF, texture2 the KFM, its button in
			// leaderButton): turned so many degrees (tilted, about its up axis), so large, animated.
			float modelTilt = 0, modelTurn = 0, modelScale = 1;
			std::array<float, 3> modelColor{ -1, -1, -1 }; // the player's colour it wears (none: red below 0)
			bool modelAnimated = true;
			// ... or its KFM's clips as layers ("camera=<node>;<event code>:<e|l|o>;...", see
			// ModelView): the spaceship screen's launch pad.
			std::string modelLayers;
			bool modelMenu = false;   // the opening menu's scene, behind it all
			std::string modelScene;   // the landscape it stands in (a NIF), "": on nothing
			int modelSceneView = 0;   // ... and where that is seen from (a SceneView)
			std::string modelShadow, modelShadowNode; // a unit's shadow on that ground (a NIF, its art's), under this node
			float modelShadowScale = 1;
			int modelClip = 1;        // without an idle, its animation of this event code: 1 not improved, 2 improved, 3 worked
			// A player's flag (Flag): its era's flag model and KFM, waving, its cloth the decal
			// (texture; "opaque:" a white flag's) in the item's colour and this one.
			std::string flagNif, flagKfm;
			Color flagSecondary{};
			// The map around a plot (Plot: a screen's live picture of a city, BUG's Info screen),
			// looked at from that far (the engine's units, 180 a plot).
			int plotX = -1, plotY = -1;
			float plotDistance = 0;
		};
		void setUi(std::vector<UiItem> items);
		// A screen's own minimap (a UiItem::Minimap of style "__screenmap": the military advisor's,
		// the replay's): the map's terrain (none for a replay of another map), the owners' colours
		// over it that strong (0: none), then the plots the screen coloured (RGBA8 by plot, x + y *
		// width, y north; alpha 0 none) and those it flashes (plot, RGBA).
		struct ScreenMinimap
		{
			int width = 0, height = 0;
			bool terrain = true;
			bool wholeMap = false; // unexplored plots too (a replay's)
			float territory = 0;
			std::vector<uint32_t> colors;
			struct Flash
			{
				int x = 0, y = 0;
				uint32_t color = 0;
			};
			std::vector<Flash> flashes;
			// The land as a picture instead of the map's own (a replay's from the Hall of Fame keeps one):
			// pictureSize pixels square, BGRA8, north up.
			std::shared_ptr<const std::vector<uint8_t>> picture;
			uint32_t pictureSize = 0;
			uint64_t pictureVersion = 0;
			uint64_t version = 0; // another one when it changes
		};
		void setScreenMinimap(ScreenMinimap minimap);

		// What the game's controls show of the map (Ctrl+Y the plots' yields, Ctrl+R the
		// resources' icons, the unit icons, Ctrl+B the bare map, Ctrl+T the grid); the grid and
		// the bare map switch the view's own toggles when they change. The yields' symbols are
		// the game font's (food, production, commerce: markup).
		struct Layers
		{
			bool yields = false, resources = false, units = false, bare = false, grid = false;
			bool operator==(const Layers&) const = default;
		};
		void setLayers(Layers layers);
		// The game's graphic options the window follows (CIV4GraphicOptionInfos).
		struct Graphics
		{
			bool healthBars = false, frozen = false, effects = true, fullscreen = false;
			bool globeBuildings = false; // the cities' models in the globe view
			bool lowMovieQuality = false; // no map drawn behind a playing movie
			int samples = 0; // anti-aliasing: the map's samples a pixel (0, 2, 4, 8)
			bool highDetailTerrain = true; // the ground's mesh a height every 1/16 plot (off: every 1/4)
			int globeQuality = 0; // Globe Quality: the far ground's picture (0 high .. 2 low)
		};
		void setGraphics(Graphics graphics);
		// Only High Detail Terrain, of the graphics: before a map is set, so that it is built once.
		void setHighDetailTerrain(bool on);
		// The parts of the art pack that are on (AssetResolver::setArtParts), changed at once.
		void setArtParts(uint32_t parts);
		// Full screen or windowed (the profile's option; the menu's too, not only a game's).
		void setFullscreen(bool on);
		// The globe view: the camera out to its farthest (on), back where it was (off); whether it
		// is up (the camera out past where the globe starts, the wheel's too).
		void setGlobeView(bool up);
		bool globeShown() const;
		// The game's turn and tilt of the view, in the original's degrees (CyCamera's base turn,
		// Ctrl+Left/Right; its base pitch, which tilts the view up) and its satellite view (Alt+F:
		// straight down, north up). The camera glides there.
		void setCameraAngles(float turnDegrees, float pitchDegrees, bool satellite);
		void setYieldSymbols(std::array<std::string, 3> symbols);
		void setWorldBuilder(bool on);
		// The game's fog of war off (the engine's FOGOFWARMODE_OFF on top of its stack: debug
		// mode), or back to the player's.
		void setFogOfWarOff(bool off);

		// The plots the game marks (in the window's coordinates): a circle on a plot, or the
		// outline round each set of plots of one layer and colour (a city's radius, a ranged
		// unit's reach); and the signs and landmarks, their captions over their plots.
		struct PlotMarks
		{
			struct Mark
			{
				int x = 0, y = 0, layer = 0;
				Color color{ 1, 1, 1 };
				float alpha = 1;
				bool border = false;
				bool fill = false; // the whole plot coloured (a globe layer's)
				bool hatched = false; // (borders) as the original's AreaBorder texture: rounded, a glow inside, hatched
				int style = -1; // (coloured plots) the original's PlotStyles: 23 a dot in four corners (BUG's dot map); else a circle
			};
			struct Sign
			{
				int x = 0, y = 0;
				std::string caption; // UTF-8
				Color color{ 1, 1, 1 };
			};
			std::vector<Mark> marks;
			std::vector<Sign> signs;
		};
		void setPlotMarks(PlotMarks marks);

		// Playing, the right button held (Ctrl+right drag still turns the camera): the plot under
		// the mouse, where the selected units would go when it is let go (a right click there).
		// In the go-to mode (G, setGoingTo) the same without the button: the left click sends them.
		std::optional<std::pair<int, int>> pathTarget() const;
		// The go-to mode on while playing, set each frame (false out of the turn): the way to the plot
		// under the mouse shown without the button, and the plot help gives the odds of an attack there.
		void setGoingTo(bool goingTo);
		// The way there, drawn while the button is held: the plots from the units' to it, each with
		// the turn the units are there in (1 this turn); reachable false: they cannot go there.
		struct PathView
		{
			struct Point
			{
				int x = 0, y = 0, turn = 1;
			};
			std::vector<Point> points;
			bool reachable = true;
			bool attack = false; // the move ends in an attack: its last ring red
			bool route = false;  // a worker's road there (Route To): green rings, no turns
			// The selected units' own Go To orders: drawn with no button held. Each queued order
			// is a leg; legEnds are the points (not the last) where one ends, each with its ring.
			// The legs after the first have turn 0: dots to a green ring without a number.
			bool mission = false;
			std::vector<size_t> legEnds;
		};
		void setPath(PathView path);
		// An effect the game sets off there (MapView::triggerEffect).
		void triggerEffect(const std::string& nif, int x, int y, float fx, float fy, float degrees, float scale, float rate = 1);
		bool uiActive() const;
		struct UiClick
		{
			int item = -1; // -1: on the screens but on none of their widgets
			bool right = false, shift = false, ctrl = false, alt = false;
			int x = -1, y = -1; // where the mouse was (a slider's: where it is set to)
			bool held = false;  // (the mouse moved with the button held since it was pressed: a slider's)
			// A scroll bar held: its grip dragged to barTo (how far along what it scrolls, as a part
			// of all that it holds; -1 not dragged), or a step of a line (barStep +-1, its arrows) or
			// a page (+-2, its shaft).
			float barTo = -1;
			int barStep = 0;
		};
		std::vector<UiClick> takeUiClicks();
		// A folder chosen by the player in the system's folder dialog (from `start`), once
		// chosen: takeChosenFolder has it then (an empty string: cancelled).
		void chooseFolder(const std::string& start);
		std::optional<std::string> takeChosenFolder();
		// How wide a text with the screens' markup is, in the theme's font (size 2 outside its
		// <font> tags), as the scripts measure theirs.
		// In a widget's font (FontTypes; -1 the theme's size 2, as the scripts measure).
		int textWidth(const std::string& markup, int font = -1) const;
		// How high a text with the screens' markup is when it wraps at a width, in a widget's
		// font (FontTypes), as the screens draw their multi-line texts.
		int textHeight(const std::string& markup, int width, int font) const;
		// A table style's row (the theme's): its least height, and the room above and below a
		// cell's content.
		std::array<float, 8> tableRow(const std::string& style) const;
		// How much lower than its place a panel without a title is drawn, as the theme has it.
		std::array<float, 6> panelLayout(const std::string& style) const; // (how much lower without a title; its margins; its title dark)
		// The interactive item under the mouse, -1 none.
		int uiHovered() const;
		// As if the mouse rested on that item (a scripted game's look at its help).
		void hoverUi(int item);
		// Where the camera is (for the play log): its target in plots, its distance in plots, its pitch.
		std::string cameraText() const;
		// Where the mouse is, in window pixels ((-1, -1) before it came in).
		std::pair<int, int> mousePosition() const;
		// The help for what is under the mouse, in the screens' help area.
		// fit: a tooltip as wide as its text (up to width), not the help area's width.
		void setUiHelp(const std::string& text, float x, float y, float width, bool expandRight, bool expandDown, bool framed = false, int fit = 0, bool floating = false);

		// The text shown when the mouse rests on a plot (lines; the game's plot help).
		// (cityBar: the mouse is on the city's bar there)
		void setPlotHelp(std::function<std::string(int x, int y, bool cityBar)> help);
		// The plots of the selected cities: their bars glow.
		void setSelectedCities(std::vector<std::pair<int, int>> cities);
		// The whole interface is put away (Alt+I): no help for the plot under the mouse either.
		void setHelpHidden(bool on);
		// A talk with a leader is up: the arrows do not scroll the map.
		void setTalking(bool on);
		// As if these keys were pressed (letters as above), e.g. for screenshots.
		void pressKeys(const std::string& keys);
		// The click a press at that pixel of the window would make on the map (a scripted game).
		std::optional<PlotClick> clickAt(int x, int y, bool right) const;
		// A left click at that pixel as the mouse makes it (scripted tests): on a popup, the
		// screens, the action bar or the map, whichever takes it there; with twice, a double click
		// (its first click, then the second, as the mouse's).
		void mouseClick(int x, int y, bool twice = false, Modifiers held = {});
		// The mouse moved to that pixel; a button pressed or let go there (a scripted game's drags).
		void mouseMove(int x, int y);
		void mouseButton(int x, int y, bool left, bool down);
		// The left button pressed at x0,y0, the mouse moved to x1,y1 in steps, let go there (a drag).
		void mouseDrag(int x0, int y0, int x1, int y1, int steps = 8);
		// The mouse's cursor over the window: a cursor file (.cur, .ani: the game's res/Cursors);
		// none, the system's arrow.
		void setCursorFile(const std::filesystem::path& file);
		// Where the game font's icons lie, by the DLL's groups (ButtonArt::setFontLayout).
		void setGameFontLayout(std::vector<ButtonArt::FontGroup> groups);
		// The plot under the cursor, (-1, -1) if none.
		std::pair<int, int> hoveredPlot() const;
		// The point of the ground under the cursor, in plots (2.5 is the middle of plot 2), on the
		// map; none off it. (The WorldBuilder's river tool: the edge of a plot the mouse is on.)
		std::optional<std::array<float, 2>> hoveredPoint() const;
		// Lines and rings laid on the ground, in plots (a plot's corner at whole numbers), in groups
		// set apart (the WorldBuilder's river tool: the rivers' flow and their problems, group 0; the
		// edge under the mouse, group 1). An empty group is none.
		struct GroundLine
		{
			float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
			Color color{ 1, 1, 1 };
			float alpha = 1, width = 3; // (width in pixels)
			bool arrow = false;  // a chevron at its middle, pointing from (x0, y0) to (x1, y1)
			bool dashed = false;
		};
		struct GroundRing
		{
			float x = 0, y = 0, radius = 0.2f; // (in plots)
			Color color{ 1, 1, 1 };
			float alpha = 1, width = 2;
		};
		void setGroundLines(int group, std::vector<GroundLine> lines, std::vector<GroundRing> rings);

		// Art that could not be loaded, once per asset.
		const std::vector<std::string>& problems() const;

		struct Impl; // opaque (the window procedure reaches it)

	private:
		std::unique_ptr<Impl> m;
	};
}
