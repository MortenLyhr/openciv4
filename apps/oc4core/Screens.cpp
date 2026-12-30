#include "render/MapView.h" // (first: the game core's headers bring Windows' min and max)
#include "Screens.h"
#include "Starter.h"
#include "TailLink.h"
#include "Updates.h"

#include "Asked.h"
#include "Door.h"
#include "GameFont.h"
#include "Interface.h"
#include "MapCapture.h"
#include "Net.h"
#include "Utility.h"
#include "Sounds.h"

#include "core/FileUtil.h"
#include "gfx/DdsImage.h"
#include "media/Movie.h"
#include "render/Input.h"
#include "render/UiScale.h"

#include "CvGameCoreDLL.h"
#include "CvArtFileMgr.h"
#include "CvCity.h"
#include "FInputDevice.h"
#include "CvDLLWidgetData.h"
#include "CvGameAI.h"
#include "CvInfos.h"
#include "CvMessageControl.h"
#include "CvGameTextMgr.h"
#include "CvMap.h"
#include "CvPlayerAI.h"
#include "CvPlot.h"
#include "CvPopupInfo.h"
#include "CvSelectionGroup.h"
#include "CvTalkingHeadMessage.h"
#include "CvUnit.h"
#include "CyReplayInfo.h"

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <pybind11/eval.h>

#include <windows.h>
#include <shlobj.h>

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <utility>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <emscripten/em_js.h>
EM_JS_DEPS(oc4_servers_words, "free,$UTF8ToString,$stringToNewUTF8");
// (words to the servers' part of the page, empty: none; what there is now, if it has changed since it was last asked: to be freed)
EM_JS(char*, oc4_servers, (const char* words), {
	const now = Module['oc4Servers']?.(UTF8ToString(words)) ?? '';
	return now && stringToNewUTF8(now);
});
// (the page's notice of a new version: opened again, and where the player is; tools/wasm/notice.js)
EM_JS(void, oc4_menu_page, (int main), { parent.oc4Page?.notice?.standing('menu', !main); });
EM_JS(void, oc4_renew, (), { Module['oc4Renew']?.(); });
EM_JS(int, oc4_files, (int open), { return Module['oc4Files']?.(!!open) ?? 0; });
// (the same as the servers' for the art pack: tools/wasm/mods.js)
EM_JS(char*, oc4_art, (const char* word), {
	const now = Module['oc4Art']?.(UTF8ToString(word)) ?? '';
	return now && stringToNewUTF8(now);
});
EM_JS(void, oc4_game_folder, (const char* page), { Module['oc4GameFolder']?.(UTF8ToString(page)); });
EM_JS(char*, oc4_add_ons, (const char* words), {
	const now = Module['oc4AddOns']?.(UTF8ToString(words)) ?? '';
	return now && stringToNewUTF8(now);
});
#endif

namespace
{
	// The user's short time pattern (the clock on the main interface): the system's, else 24 hours.
	std::string clockPattern()
	{
		std::string pattern = "HH:mm";
#if defined(__APPLE__)
		if (CFLocaleRef locale = CFLocaleCopyCurrent())
		{
			if (CFDateFormatterRef f = CFDateFormatterCreate(nullptr, locale, kCFDateFormatterNoStyle, kCFDateFormatterShortStyle))
			{
				if (CFStringRef format = CFDateFormatterGetFormat(f))
				{
					char buffer[64];
					if (CFStringGetCString(format, buffer, sizeof buffer, kCFStringEncodingUTF8))
						pattern = buffer;
				}
				CFRelease(f);
			}
			CFRelease(locale);
		}
#elif defined(_WIN32)
		wchar_t buffer[64];
		if (GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SSHORTTIME, buffer, 64) > 0)
		{
			pattern.clear();
			for (const wchar_t* c = buffer; *c; ++c)
				pattern += *c < 128 ? char(*c) : ' ';
		}
#endif
		return pattern;
	}
}
#include <unordered_map>

namespace py = pybind11;

namespace oc4::host
{
	namespace
	{
		// A folder the options screen asked the player for (its Browse...: the system's folder
		// dialog, from there), until the window opens it.
		std::optional<std::string> g_folderRequest;

		// The model a unit's art shows where shaders are on: the SHADERNIF of the art define whose
		// NIF this is ("the NIF used if the graphics card supports shaders", CvInfos.h); the model
		// itself where no art has one. Not a resource's: the Civilopedia's animals (ivory, cows) are
		// the plain models, lit by the landscape's lights, warm from the right (seen in Wine and on
		// Windows).
		std::string shaderModel(const std::string& nif)
		{
			const auto same = [&](const char* other) {
				return other && std::ranges::equal(nif, std::string_view(other), [](char a, char b) {
					return std::tolower(static_cast<unsigned char>(a == '\\' ? '/' : a)) == std::tolower(static_cast<unsigned char>(b == '\\' ? '/' : b)); });
			};
			if (nif.empty())
				return nif;
			for (int i = 0; i < ARTFILEMGR.getNumUnitArtInfos(); ++i)
				if (const CvArtInfoUnit& art = ARTFILEMGR.getUnitArtInfo(i); same(art.getNIF()))
					return art.getShaderNIF() && *art.getShaderNIF() ? art.getShaderNIF() : nif;
			return nif;
		}

		// The landscape the Civilopedia shows a model in, and its size there: the art defines'
		// CIVILOPEDIA_... scenes (CIV4ArtDefines_Interface.xml), the script's scale times the art's
		// fScale and fInterfaceScale (measured in Wine on a library, a pyramid, a windmill and marble). Which one, as seen in Wine (testgames/shots/wine-pedia3d): ships, and
		// improvements and resources of the water, at sea; buildings of the water on the coast; air
		// units in the sky, but for one that acts as a land unit (bActAsLand: the tactical nuke).
		void modelScene(render::MapWindow::UiItem& item, char kind, char place, const char* tag)
		{
			const CvScalableInfo* scales = nullptr;
			if (kind == 'u')
			{
				const CvArtInfoUnit* art = ARTFILEMGR.getUnitArtInfo(tag);
				if (art && place == 'a' && art->getActAsLand())
					place = 'l';
				scales = art;
				if (art && (place == 'l' || place == 's') && art->getShadowNIF()) // (ships too: seen on Windows)
				{
					item.modelShadow = art->getShadowNIF();
					item.modelShadowNode = art->getShadowAttachNode() ? art->getShadowAttachNode() : "";
					item.modelShadowScale = art->getShadowScale();
				}
			}
			else if (kind == 'b')
				scales = ARTFILEMGR.getBuildingArtInfo(tag);
			else if (kind == 'i')
				scales = ARTFILEMGR.getImprovementArtInfo(tag);
			else if (kind == 'r')
				scales = ARTFILEMGR.getBonusArtInfo(tag);
			const CvArtInfoInterface* scene = ARTFILEMGR.getInterfaceArtInfo(place == 's' ? "CIVILOPEDIA_WATER_ENVIRONMENT" : place == 'a' ? "CIVILOPEDIA_SKY_ENVIRONMENT" :
				place == 'c' ? "CIVILOPEDIA_AMPHIB_ENVIRONMENT" : "CIVILOPEDIA_ANCIENT_BATTLEGROUND");
			if (!scales || !scene || !scene->getPath() || !*scene->getPath())
				return;
			item.modelScene = scene->getPath();
			const bool unit = kind == 'u';
			item.modelSceneView = int(place == 's' ? (unit ? render::SceneView::SeaUnit : render::SceneView::Sea) : place == 'a' ? render::SceneView::Sky :
				place == 'c' ? render::SceneView::Coast : unit ? render::SceneView::LandUnit : render::SceneView::Land);
			item.modelScale *= scales->getScale() * scales->getInterfaceScale();
			// (seen in Wine: an improvement is worked, its windows lit, its boat's net out; a resource is
			// not improved, the wine one vine)
			item.modelClip = kind == 'i' ? 3 : 1;
		}

		std::wstring toWide(py::handle o)
		{
			PyObject* p = o.ptr();
			if (PyUnicode_Check(p))
			{
				std::wstring w(size_t(PyUnicode_GetSize(p)), L'\0');
				PyUnicode_AsWideChar(reinterpret_cast<PyUnicodeObject*>(p), w.data(), Py_ssize_t(w.size()));
				return w;
			}
			if (PyString_Check(p)) // game text is Latin-1 on the Python 2 side
			{
				std::wstring w;
				for (const char* s = PyString_AsString(p); *s; ++s)
					w.push_back(static_cast<unsigned char>(*s));
				return w;
			}
			if (p == Py_None)
				return {};
			return toWide(py::str(o));
		}

		py::object wide(const std::wstring& s)
		{
			return py::reinterpret_steal<py::object>(PyUnicode_FromWideChar(s.data(), Py_ssize_t(s.size())));
		}

		// A script's arguments for a text: numbers, and texts (text keys among them).
		std::vector<TextManager::Arg> textArgs(py::handle args)
		{
			std::vector<TextManager::Arg> out;
			if (args.is_none() || !PySequence_Check(args.ptr()))
				return out;
			for (py::handle h : py::reinterpret_borrow<py::sequence>(args))
			{
				if (PyUnicode_Check(h.ptr()) || PyString_Check(h.ptr()))
					out.emplace_back(toWide(h));
				else if (PyFloat_Check(h.ptr()))
					out.emplace_back(h.cast<double>());
				else
					out.emplace_back(h.cast<long long>());
			}
			return out;
		}

		// The engine's own diplomacy screen (oc4screens.py): its file id, past the scripts' screens.
		constexpr int kDiplomacyScreen = 9000;
		render::MapView* g_mapView = nullptr; // the window's, for the debug mode's windows (Screens::frame)
		uint64_t debugUnitKey(const CvUnit& unit) { return uint64_t(uint32_t(unit.getOwner())) << 32 | uint32_t(unit.getID()); } // (MapView's)
		constexpr int kTurnLogScreen = 31001; // python/oc4turnlog.py's
		constexpr int kOptionsScreen = 31002; // python/oc4options.py's
		constexpr int kNetScreen = 31003;     // python/oc4net.py's

		std::string narrow(py::handle o)
		{
			if (PyString_Check(o.ptr()))
				return PyString_AsString(o.ptr());
			if (PyInt_Check(o.ptr()))
				return std::to_string(PyInt_AsLong(o.ptr()));
			if (PyLong_Check(o.ptr()))
				return std::to_string(PyLong_AsLong(o.ptr()));
			const std::wstring w = toWide(o);
			return std::string(w.begin(), w.end());
		}

		CvUnit* unitOf(int owner, int id)
		{
			if (owner < 0 || owner >= GC.getMAX_PLAYERS())
				return nullptr;
			return CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(owner)).getUnit(id);
		}

		CvCity* cityOf(int owner, int id)
		{
			if (owner < 0 || owner >= GC.getMAX_PLAYERS())
				return nullptr;
			return CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(owner)).getCity(id);
		}

		py::tuple idOf(const CvUnit* u) { return u ? py::make_tuple(int(u->getOwner()), u->getID()) : py::make_tuple(-1, -1); }

		std::wstring g_help; // the help shown now (CyInterface.getHelpString)
		std::function<int(const std::string&, int)> g_textWidth; // how wide a text is in the window
		render::MapWindow::UiDisplay g_display; // the window's, for the scale's choices
		// The minimap's toggles as the player's profile has them (mapToggles; none before the
		// profile is read): Screens::frame keeps it so when one is switched.
		std::optional<std::array<bool, 4>> g_profileToggles;
		std::function<int(const std::string&, int, int)> g_textHeight; // how high it is, wrapped at a width
		std::function<std::array<float, 6>(const std::string&)> g_panelLayout; // a panel style's: how much lower it is drawn without a title, its margins, its title dark
		std::function<std::array<float, 8>(const std::string&)> g_tableRow; // a table style's row: least height, room above and below; its headers' height; its border's room: left, top, right, bottom

		// (before the window is up: its markup left out, a symbol about two letters wide)
		int estimatedWidth(const std::wstring& text)
		{
			int width = 0;
			bool tag = false;
			for (const wchar_t c : text)
				if (c == L'<' || c == L'>')
					tag = c == L'<';
				else if (!tag)
					width += c < 128 ? 7 : 16;
			return width;
		}

		void printPythonError(py::error_already_set& e)
		{
			e.restore();
			PyErr_Print(); // (to the console and PythonErr.log, as the engine's errors go)
		}
	}

	SoundscapePlaces soundscapePlaces(Utility& utility)
	{
		SoundscapePlaces places;
		AudioScripts& audio = utility.audioScripts();
		try
		{
			py::gil_scoped_acquire gil;
			py::object gc = py::module_::import("CvPythonExtensions").attr("CyGlobalContext")();
			const auto types = [&](const char* count, const char* info, std::vector<int>& out) {
				const int n = gc.attr(count)().cast<int>();
				for (int i = 0; i < n; ++i)
				{
					const std::string type = py::str(gc.attr(info)(i).attr("getType")());
					const std::string tag = audio.worldSoundscape(type);
					out.push_back(tag.empty() ? -1 : audio.index(tag, AUDIOTAG_SOUNDSCAPE));
				}
			};
			types("getNumTerrainInfos", "getTerrainInfo", places.terrain);
			types("getNumFeatureInfos", "getFeatureInfo", places.feature);
			types("getNumImprovementInfos", "getImprovementInfo", places.improvement);
			const int eras = gc.attr("getNumEraInfos")().cast<int>();
			for (int e = 0; e < eras; ++e)
			{
				py::object era = gc.attr("getEraInfo")(e);
				std::vector<int> sizes;
				for (int s = 0; s < NUM_CITYSIZE_TYPES; ++s)
					sizes.push_back(era.attr("getCitySoundscapeSciptId")(s).cast<int>());
				places.city.push_back(std::move(sizes));
			}
			const int leaders = gc.attr("getNumLeaderHeadInfos")().cast<int>();
			for (int l = 0; l < leaders; ++l)
			{
				py::object leader = gc.attr("getLeaderHeadInfo")(l);
				std::vector<int> music;
				for (int e = 0; e < eras; ++e)
					music.push_back(leader.attr("getDiploPeaceMusicScriptIds")(e).cast<int>());
				places.leaderPeaceMusic.push_back(std::move(music));
			}
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		return places;
	}

	std::array<bool, 4> mapToggles(Utility& utility)
	{
		const Interface& ui = utility.gameInterface();
		return { utility.engine().grid.load(), ui.bareMap.load(), ui.showYields.load(), ui.scores.load() };
	}

	namespace
	{
		// The plot's menu up: the game core's items (CvGame::startFlyoutMenu), the one chosen
		// done by CvGame::applyFlyoutMenu.
		std::vector<CvFlyoutMenuData> g_flyout;
	}

	void registerScreenFunctions(Utility& utility)
	{
		auto host = py::reinterpret_borrow<py::module_>(PyImport_AddModule("oc4host"));
		Interface& ui = utility.gameInterface();

		// A civilization's unit art style (CIV4CivilizationInfos' UnitArtStyleType), which the SDK
		// marks "Expose to Python" but does not bind: the Civilopedia draws a unit type in the
		// active player's style (-1: none).
		host.def("unit_art_style", [](int civ) {
			return civ >= 0 && civ < GC.getNumCivilizationInfos() ? GC.getCivilizationInfo(static_cast<CivilizationTypes>(civ)).getUnitArtStyleType() : -1;
		});

		// dirty bits, what shows
		// The game core's help for a widget type and its data (the World Builder's palette: its
		// items' help is a unit's, a building's, ..., though a click on them is the palette's).
		host.def("widget_help", [](int type, int data1, int data2) {
			CvWStringBuffer text;
			CvWidgetDataStruct w{ data1, data2, false, static_cast<WidgetTypes>(type) };
			Asked::help(text, w);
			return std::wstring(text.getCString());
		});
		// A feature variety's button (CIV4ArtDefines_Feature's VarietyButton: the forest's leafy,
		// evergreen and snowy ones), as the World Builder's palette shows them; "" for none.
		host.def("feature_variety_button", [](int feature, int variety) {
			const CvArtInfoFeature* art = feature >= 0 && feature < GC.getNumFeatureInfos() ? GC.getFeatureInfo(static_cast<FeatureTypes>(feature)).getArtInfo() : nullptr;
			return art && variety >= 0 && variety < art->getNumVarieties() ? std::string(art->getVariety(variety).getVarietyButton().c_str()) : std::string();
		});
		host.def("ui_is_dirty", [&ui](int bit) { return ui.isDirty(static_cast<InterfaceDirtyBits>(bit)); });
		host.def("ui_set_dirty", [&ui](int bit, bool value) { ui.setDirty(static_cast<InterfaceDirtyBits>(bit), value); });
		host.def("ui_make_dirty", [&ui] { ui.makeInterfaceDirty(); });
		host.def("ui_show_interface", [&ui] { return int(ui.getShowInterface()); });
		host.def("ui_set_show_interface", [&ui](int v) { ui.setShowInterface(static_cast<InterfaceVisibility>(v)); });

		// cities
		host.def("ui_city_screen_up", [&ui] { return ui.isCityScreenUp(); });
		// whether the flag and the selected unit's model show (the DLL's: not in a talk, ...)
		host.def("ui_display_flag", [] { return GC.getGame().shouldDisplayFlag(); });
		host.def("ui_focused", [&ui] { return ui.isFocused(); });
		host.def("ui_display_unit_model", [] { return GC.getGame().shouldDisplayUnitModel(); });
		host.def("ui_city_selection", [&ui] { return ui.isCitySelection(); });
		host.def("ui_head_city", [&ui] {
			const CvCity* c = ui.getHeadSelectedCity();
			return c ? py::make_tuple(int(c->getOwner()), c->getID()) : py::make_tuple(-1, -1);
		});
		host.def("ui_select_city", [&ui](int owner, int id, bool test) {
			if (CvCity* c = cityOf(owner, id))
				ui.selectCity(c, test);
		});
		host.def("ui_add_city", [&ui](int owner, int id, bool toggle) {
			if (CvCity* c = cityOf(owner, id))
				ui.addSelectedCity(c, toggle);
		});
		host.def("ui_clear_cities", [&ui] { ui.clearSelectedCities(); });
		host.def("ui_city_selected", [&ui](int owner, int id) { return ui.isCitySelected(cityOf(owner, id)); });
		host.def("ui_look_at_city", [&ui](int id) { ui.lookAtCityOffset(id); });
		host.def("ui_look_at_city_building", [&ui](int id) { ui.lookAtCityBuilding(id); });
		// the turn log: the active player's messages the game core keeps, (turn, text, plot x, y,
		// type, colour), oldest first; a look at one's plot (the game core's coordinates). The
		// colour is the message's own (addMessage's: a war declared COLOR_WARNING_TEXT, a great
		// person born COLOR_UNIT_TEXT), as r, g, b, a from 0 to 255; white if it has none, as
		// the messages on the map (Interface::show)
		host.def("turnlog_messages", [] {
			py::list out;
			const PlayerTypes active = GC.getGame().getActivePlayer();
			if (active == NO_PLAYER)
				return out;
			for (const CvTalkingHeadMessage& m : CvPlayerAI::getPlayerNonInl(active).getGameMessages())
				if (m.getDescription() && *m.getDescription())
				{
					NiColorA c(1, 1, 1, 1);
					if (const ColorTypes colour = m.getFlashColor(); colour > NO_COLOR && colour < GC.getNumColorInfos())
						c = GC.getColorInfo(colour).getColor();
					const auto byte = [](float v) { return std::clamp(int(v * 255.0f + 0.5f), 0, 255); };
					out.append(py::make_tuple(m.getTurn(), wide(m.getDescription()), m.getX(), m.getY(), int(m.getMessageType()),
						py::make_tuple(byte(c.r), byte(c.g), byte(c.b), byte(c.a)), int(m.getFromPlayer())));
				}
			return out;
		});
		host.def("net_host", [] { return Net::get().active() && Net::get().isHost(); }); // (oc4net)
		// (a multiplayer game's links, for the player's statistics: asked only while that page is open. No address is in it.)
		host.def("net_stats", [] {
			py::dict out;
			Net& net = Net::get();
			out["active"] = net.active();
			out["host"] = net.hostSeat();
			out["hosting"] = net.active() && net.isHost();
			out["away"] = net.away();
			out["apart"] = net.apartNow();
			const Net::OrderTime order = net.orderTime();
			out["order"] = order.last;
			out["orderUsual"] = order.usual;
			py::list pings;
			for (const Net::Ping& p : net.active() ? net.pings() : std::vector<Net::Ping>())
				pings.append(py::make_tuple(p.seat, p.ms));
			out["pings"] = pings;
			Door* const door = Door::get();
			out["server"] = door != nullptr && door->relayed();
			if (door && door->relayed())
			{
				const Door::Links links = door->links();
				const Door::Lobby lobby = door->lobby();
				out["choice"] = links.choice;
				out["able"] = links.able;
				out["direct"] = links.direct;
				out["trying"] = links.trying;
				out["failed"] = links.failed;
				out["sentServer"] = links.sentServer;
				out["gotServer"] = links.gotServer;
				out["sentDirect"] = links.sentDirect;
				out["gotDirect"] = links.gotDirect;
				out["made"] = links.made;
				out["told"] = links.told;
				out["watchers"] = links.watchers;
				out["substitutes"] = links.substitutes;
				out["watching"] = door->watching();
				out["serverAway"] = lobby.away;
			}
			return out;
		});
		// (the player's choice of direct links, changed in the game; the browser remembers it: tools/wasm/servers.js)
		host.def("net_direct", [](bool on) {
			if (Door* const door = Door::get(); door && door->relayed())
				door->choose(on);
#ifdef __EMSCRIPTEN__
			MAIN_THREAD_ASYNC_EM_ASM({ try { localStorage.setItem('oc4-direct', $0 ? '1' : '0'); } catch {} }, int(on));
#endif
		});
		// (a vote to send a watcher away: the server counts them, watch.go)
		host.def("net_kick", [](int seat) {
			if (Door* const door = Door::get(); door && door->relayed() && !door->watching())
				door->tell("kick " + std::to_string(seat));
		});
		host.def("turnlog_chat", [&ui](int target, py::object text) {
			if (Told::looking())
				return;
			if (Net& net = Net::get(); net.active()) // (by way of the host, to all: shown when it comes back)
				net.say({ int(GC.getGame().getActivePlayer()), target, text.attr("encode")("utf-8").cast<std::string>() });
			else
				ui.chat(GC.getGame().getActivePlayer(), ChatTargetTypes(target), CvWString(toWide(text).c_str()));
		});
		host.def("turnlog_look", [&ui](int x, int y) {
			const auto [vx, vy] = windowPlot({ x, y });
			ui.lookAtX = vx, ui.lookAtY = vy;
		});
		// CyEngine's marks on the map (the game core's coordinates): coloured plots, outlines,
		// signs and landmarks
		Engine& engine = utility.engine();
		host.def("engine_mark", [&engine](int x, int y, float r, float g, float b, float a, int layer, bool border, int style) {
			engine.mark({ x, y, r, g, b, a, layer, border, true, style });
		}, py::arg("x"), py::arg("y"), py::arg("r"), py::arg("g"), py::arg("b"), py::arg("a"), py::arg("layer"), py::arg("border"), py::arg("style") = -1);
		host.def("engine_effect", [&engine](int effect, float x, float y, float z, float rotation) { engine.TriggerEffect(effect, NiPoint3(x, y, z), rotation); });
		// The interface clock's form (getClockText): the user's own short time, as the original
		// takes Windows' (its "HH.mm" on a Danish Mac in Wine); an ICU/Windows pattern such as "h:mm a".
		host.def("clock_pattern", [] { return clockPattern(); });
		// The player's profile (oc4options): where it is kept, how loud the sounds play.
		host.def("profile_path", [] {
			std::string path;
			if (const std::filesystem::path documents = documentsFolder(); !documents.empty())
			{
				const std::filesystem::path folder = documents / L"My Games" / L"openciv4";
				std::error_code ec;
				std::filesystem::create_directories(folder, ec);
				path = utf8Path(folder / L"profile.ini"); // (pybind11 takes the text as UTF-8)
			}
			return path;
		});
#ifdef __EMSCRIPTEN__
		// (the servers and their games, which the page speaks to: tools/wasm/servers.js, python/oc4lobby.py)
		host.def("servers", [](const std::string& words) {
			char* now = oc4_servers(words.c_str());
			const py::bytes said(now ? now : "");
			std::free(now);
			return said;
		});
		// (Blue Marble, which the page fetches when it is first wanted: tools/wasm/mods.js, python/oc4menu.py)
		host.def("art_pack", [](const std::string& word) {
			char* now = oc4_art(word.c_str());
			const py::bytes said(now ? now : "");
			std::free(now);
			return said;
		});
		// (BUG's add-ons for the next new game: tools/wasm/mods.js, python/oc4menu.py)
		host.def("add_ons", [](const std::string& words) {
			char* now = oc4_add_ons(words.c_str());
			const py::bytes said(now ? now : "");
			std::free(now);
			return said;
		});
		// (the player's game folder once more, for what the browser has not got of it: tools/wasm/start.js, python/oc4menu.py)
		host.def("game_folder", [](const std::string& page) { oc4_game_folder(page.c_str()); });
		// (the saves as files, out of the browser and into it: tools/wasm/saves.js; how many came in)
		host.def("save_files", [](bool open) { return oc4_files(open); });
		// (a new version of the page: its notice, over the menu's first page only)
		host.def("load_page_again", [] { oc4_renew(); });
		host.def("menu_page", [](bool main) { oc4_menu_page(main); });
#endif
		// (a text on the clipboard, for the player to paste elsewhere: a multiplayer game's address)
		host.def("copy_text", [](const std::string& text) { render::MapWindow::copyText(text); });
		// (locked in: a mod may write in this folder, if the player says so)
		host.def("ask_folder", [](const std::string& folder) {
			if (Starter* starter = Starter::get())
				starter->askFolder(folder);
		});
		// (what only the starter can do for the menu, such as installing a mod: asked without waiting, for
		// the player may have to answer or a download to end; the answer is None until it is there)
		host.def("has_starter", [] { return Starter::get() != nullptr; });
		host.def("ask_starter", [](const std::vector<std::string>& parts) {
			if (Starter* starter = Starter::get())
				starter->askMeanwhile(parts);
		});
		host.def("starter_answer", []() -> py::object {
			Starter* starter = Starter::get();
			const std::optional<std::string> answer = starter ? starter->answered() : std::nullopt;
			return answer ? py::object(py::bytes(*answer)) : py::object(py::none());
		});
		// (Tailscale's sign-in page, in the player's browser)
		host.def("open_page", [](const std::string& address) {
			if (Starter::get()) // (locked in: the starter opens the page the helper named, and no other)
				TailLink::signIn();
			else
				render::MapWindow::openPage(address);
		});
		host.def("has_tailscale", [] { return TailLink::present(); });
		// (the graphic options it has: the game core and the window ask the utility)
		host.def("set_graphic_option", [&utility](int option, bool on) { utility.setGraphicOption(option, on); });
		host.def("reset_graphic_options", [&utility] { utility.resetGraphicOptions(); });
		// The map's toggles by the minimap the original keeps in the player's profile (the plot
		// grid, the bare map, the yields, the scores: CyUserProfile's getGrid, getMap, getYields,
		// getScores): the profile's, as loaded, and what they are now (Screens::frame keeps them).
		host.def("map_toggles", [&utility] { return mapToggles(utility); });
		const auto setMapToggles = [&utility, &ui](bool grid, bool bareMap, bool yields, bool scores) {
			utility.engine().grid = grid;
			ui.bareMap = bareMap;
			ui.showYields = yields;
			ui.scores = scores;
			ui.setDirty(Score_DIRTY_BIT, true);
			ui.setDirty(GlobeLayer_DIRTY_BIT, true); // (the buttons' states)
		};
		// (the profile's, as read; a script's switch, as the game's controls do it)
		host.def("load_map_toggles", [&utility, setMapToggles](bool grid, bool bareMap, bool yields, bool scores) {
			setMapToggles(grid, bareMap, yields, scores);
			g_profileToggles = mapToggles(utility);
		});
		host.def("set_map_toggles", setMapToggles);
		host.def("set_language", [&utility](int language) { utility.setCurrentLanguage(language); });
		host.def("set_ui_scale", [&utility](int percent) { utility.setUiScale(percent); });
		host.def("set_graphic_levels", [&utility](int movieQuality, int samples) { utility.setGraphicLevels(movieQuality, samples); });
		host.def("set_globe_quality", [&utility](int level) { utility.setGlobeQuality(std::clamp(level, 0, 2)); });
		// W A S D panning: the profile's, as loaded; the player's, from the options' check box.
		host.def("set_wasd_pan", [&utility](bool on) { utility.setWasdPan(on); });
		host.def("choose_wasd_pan", [&utility](bool on) { utility.chooseWasdPan(on); });
		host.def("wasd_pan", [&utility] { return utility.wasdPan(); });
		host.def("set_city_one_click", [&utility](bool on) { utility.setCityOneClick(on); });
		host.def("city_one_click", [&utility] { return utility.cityOneClick(); });
		// Ending idle turns: the same.
		host.def("set_auto_end_turn", [&utility](bool on) { utility.setAutoEndTurn(on); });
		host.def("choose_auto_end_turn", [&utility](bool on) { utility.chooseAutoEndTurn(on); });
		host.def("auto_end_turn", [&utility] { return utility.autoEndTurn(); });
		// Edge scrolling: the same (on by default).
		host.def("set_edge_scroll", [&utility](bool on) { utility.setEdgeScroll(on); });
		host.def("choose_edge_scroll", [&utility](bool on) { utility.chooseEdgeScroll(on); });
		host.def("edge_scroll", [&utility] { return utility.edgeScroll(); });
		host.def("set_quick_enemy_moves", [&utility](bool on) { utility.setQuickEnemyMoves(on); });
		host.def("quick_enemy_moves", [&utility] { return utility.quickEnemyMoves(); });
		// The art pack (Blue Marble): the parts it has files of (none: there is no pack), and those on.
		host.def("art_parts", [&utility] {
			py::list there;
			const auto& parts = utility.assets().artPackParts();
			for (size_t i = 0; i < parts.size(); ++i)
				if (utility.assets().artPartsThere() >> i & 1)
					there.append(parts[i].id);
			return there;
		});
		host.def("set_art_parts", [&utility](const std::vector<std::string>& on) {
			uint32_t bits = 0;
			const auto& parts = utility.assets().artPackParts();
			for (size_t i = 0; i < parts.size(); ++i)
				if (std::ranges::find(on, parts[i].id) != on.end())
					bits |= 1u << i;
			utility.setArtParts(bits);
		});
		host.def("set_mac_keys", [&utility](bool on) { utility.setMacKeys(on); });
		host.def("mac_keys", [&utility] { return utility.macKeys(); });
		// The profile's player options (the game core sends them to the active player): 0 the XML's
		// default, 1 off, 2 on.
		host.def("set_player_option", [&utility](int option, bool on) { utility.setProfilePlayerOption(option, on); });
		host.def("reset_player_options", [&utility] { utility.resetProfilePlayerOptions(); });
		host.def("player_option_state", [&utility](int option) { return utility.profilePlayerOptionState(option); });
		host.def("set_keep_attacker", [&utility](bool on) { utility.setKeepAttacker(on); });
		host.def("set_left_drag_pan", [&utility](bool on) { utility.setLeftDragPan(on); });
		host.def("left_drag_pan", [&utility] { return utility.leftDragPan(); });
		host.def("keep_attacker", [&utility] { return utility.keepAttacker(); });
		host.def("set_fight_camera", [&utility](bool attack, bool defence) { utility.setFightCameraAttack(attack), utility.setFightCameraDefence(defence); });
		host.def("fight_camera", [&utility] { return std::pair{ utility.fightCameraAttack(), utility.fightCameraDefence() }; });
		host.def("ui_size_at", [](int percent) {
			const float scale = render::uiScaleFor(percent, g_display.density, g_display.width, g_display.height);
			return std::pair{ render::uiUnits(g_display.width, scale), render::uiUnits(g_display.height, scale) };
		});
		// The globe view's layers (oc4screens' CyGlobeLayerManager): the game core's, the one
		// shown and its option, chosen.
		host.def("globe_up", [&engine] { return bool(engine.globeUp); });
		host.def("globe_layers", [] {
			std::vector<CvGlobeLayerData> layers;
			GC.getGame().getGlobeLayers(layers);
			py::list out;
			for (const CvGlobeLayerData& l : layers)
				out.append(py::make_tuple(int(l.m_eType), std::string(l.m_strName.GetCString()), std::string(l.m_strButtonHelpTag.GetCString()),
					std::string(l.m_strButtonStyle.GetCString()), l.m_iNumOptions, l.m_bGlobeViewRequired));
			return out;
		});
		host.def("globe_layer", [&engine] {
			// (the icon layers the game's controls switch are the units' and resources' layers)
			int layer = engine.globeLayer;
			if (layer < 0 && (engine.resourceLayer || engine.unitLayer))
			{
				std::vector<CvGlobeLayerData> layers;
				GC.getGame().getGlobeLayers(layers);
				for (size_t i = 0; i < layers.size(); ++i)
					if ((engine.resourceLayer && layers[i].m_eType == GLOBE_LAYER_RESOURCE) || (engine.unitLayer && layers[i].m_eType == GLOBE_LAYER_UNIT))
						layer = int(i);
			}
			return py::make_tuple(layer, int(engine.globeOption));
		});
		host.def("globe_option_name", [](int type, int option) {
			CvWString name;
			GAMETEXT.getGlobeLayerName(static_cast<GlobeLayerTypes>(type), option, name);
			return wide(name.GetCString());
		});
		// (the spaceship screen's launch: as the engine sends it)
		host.def("spaceship_launch", [](int victory) {
			if (const PlayerTypes active = GC.getGame().getActivePlayer(); active != NO_PLAYER && victory >= 0)
				CvMessageControl::getInstance().sendLaunch(active, static_cast<VictoryTypes>(victory));
		});
		// (the options' Audio tab: the speakers, the player's own music, the system's sound devices,
		// a folder chosen in the system's dialog: oc4options.folderChosen hears it)
		host.def("set_mono", [](bool mono) { Sounds::setMono(mono); });
		host.def("set_music_folder", [](const std::string& folder) { Sounds::setMusicFolder(folder); });
		host.def("audio_devices", [](bool recording) { return audio::deviceNames(recording); });
		host.def("choose_folder", [](const std::string& start) { g_folderRequest = start; });
		host.def("world_sounds", [](bool on) { Sounds::setWorldSounds(on); });
		host.def("set_volumes", [](std::vector<float> volumes) {
			float v[6] = { 1, 1, 1, 1, 1, 1 };
			for (size_t i = 0; i < 6 && i < volumes.size(); ++i)
				v[i] = volumes[i];
			Sounds::setVolumes(v);
		});
		host.def("engine_clear", [&engine](int layer, bool border) { engine.clear(layer, border); });
		host.def("engine_sign", [&engine](int x, int y, int player, py::object caption) { engine.addSign({ x, y, player, toWide(caption), true }); });
		host.def("engine_unsign", [&engine](int x, int y, int player, bool anyPlayer) {
			std::lock_guard lock(engine.marksMutex);
			std::erase_if(engine.signs, [&](const Engine::Sign& s) { return s.core && s.x == x && s.y == y && (anyPlayer || s.player == player); });
			++engine.marksVersion;
		});
		host.def("engine_signs", [&engine] {
			py::list out;
			std::lock_guard lock(engine.marksMutex);
			for (const Engine::Sign& s : engine.signs)
				if (s.core)
					out.append(py::make_tuple(s.x, s.y, s.player, wide(s.caption)));
			return out;
		});
		// (CyCamera's looks: a point of the map, as CvPlot::getPoint gives it)
		host.def("camera_look_at", [&ui](float x, float y) { ui.lookAt(NiPoint3(x, y, 0), CAMERALOOKAT_NORMAL, NiPoint3(0, 0, 0)); });
		// (CyCamera's base turn and pitch, in degrees: the game's turn and tilt of the view)
		host.def("camera_base_turn", [&engine] { return float(engine.baseTurn); });
		host.def("camera_set_base_turn", [&engine](float degrees) { engine.setBaseTurn(degrees); });
		host.def("camera_move_base_turn", [&engine](float degrees) {
			if (degrees < 0)
				engine.MoveBaseTurnLeft(-degrees);
			else
				engine.MoveBaseTurnRight(degrees);
		});
		host.def("camera_base_pitch", [&engine] { return float(engine.basePitch); });
		host.def("camera_set_base_pitch", [&engine](float degrees) { engine.setBasePitch(degrees); });
		host.def("ui_orders", [&ui] {
			const CvCity* c = ui.getHeadSelectedCity();
			return c ? c->getNumOrdersQueued() : 0;
		});
		host.def("ui_order", [&ui](int i) {
			const CvCity* c = ui.getHeadSelectedCity();
			if (!c || i < 0 || i >= c->getNumOrdersQueued())
				return py::make_tuple(-1, -1, -1, false);
			const OrderData o = c->getOrderData(i);
			return py::make_tuple(int(o.eOrderType), o.iData1, o.iData2, o.bSave);
		});

		// units
		host.def("ui_head_unit", [&ui] { return idOf(ui.getHeadSelectedUnit()); });
		host.def("ui_selection_unit", [&ui](int i) { return idOf(ui.getSelectionUnit(i)); });
		host.def("ui_selection_length", [&ui] { return ui.getLengthSelectionList(); });
		host.def("ui_mirrors_selection_group", [&ui] { return ui.mirrorsSelectionGroup(); });
		host.def("ui_selection_plot", [&ui] {
			const CvPlot* p = ui.getSelectionPlot();
			if (!p)
				return py::make_tuple(-1, -1);
			const auto [x, y] = gameCorePlot({ p->getX(), p->getY() });
			return py::make_tuple(x, y);
		});
		host.def("ui_select_unit", [&ui](int owner, int id, bool clear, bool toggle) {
			if (CvUnit* u = unitOf(owner, id))
				ui.selectUnit(u, clear, toggle, false);
		});
		host.def("ui_select_group", [&ui](int owner, int id, bool shift, bool ctrl, bool alt) {
			if (CvUnit* u = unitOf(owner, id))
				ui.selectGroup(u, shift, ctrl, alt);
		});
		host.def("ui_clear_selection", [&ui] { ui.clearSelectionList(); });
		host.def("flyout_choose", [](int i) {
			if (i >= 0 && size_t(i) < g_flyout.size())
			{
				const CvFlyoutMenuData item = g_flyout[size_t(i)];
				g_flyout.clear();
				GC.getGame().applyFlyoutMenu(item);
			}
		});
		host.def("ui_insert_selection", [&ui](int owner, int id, bool clear, bool toggle, bool group) {
			if (CvUnit* u = unitOf(owner, id))
				ui.insertIntoSelectionList(u, clear, toggle, group, false, false);
		});
		host.def("ui_can_create_group", [&ui] { return ui.getLengthSelectionList() > 1 && !ui.mirrorsSelectionGroup(); });
		host.def("ui_can_delete_group", [&ui] {
			const CvUnit* head = ui.getHeadSelectedUnit();
			return head && head->getGroup() && head->getGroup()->getNumUnits() > 1;
		});

		// actions
		host.def("ui_interface_mode", [&ui] { return int(ui.getInterfaceMode()); });
		host.def("ui_set_interface_mode", [&ui](int m) { ui.setInterfaceMode(static_cast<InterfaceModeTypes>(m)); });
		// (with the right button held, the actions are those for the goto plot, as the original's: a
		// worker's buttons there are that plot's builds; CvGame::canHandleAction takes the plot)
		host.def("ui_can_handle_action", [&ui](int action, bool visible) {
			return action >= 0 && action < GC.getNumActionInfos() && GC.getGame().canHandleAction(action, ui.getGotoPlot(), visible);
		});
		host.def("ui_actions_to_show", [&ui] {
			// What the selected units can do, as the action buttons show it: in the game's order.
			std::vector<std::pair<int, int>> order;
			if (ui.getHeadSelectedUnit() && !ui.isCitySelection())
				for (int i = 0; i < GC.getNumActionInfos(); ++i)
				{
					const CvActionInfo& a = GC.getActionInfo(i);
					if (a.isVisible() && a.getControlType() == NO_CONTROL && GC.getGame().canHandleAction(i, ui.getGotoPlot(), true))
						order.push_back({ a.getOrderPriority(), i });
				}
			std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
			std::vector<int> actions;
			for (const auto& [priority, i] : order)
				actions.push_back(i);
			return actions;
		});

		// the end of the turn
		host.def("ui_turn_active", [] {
			const PlayerTypes me = GC.getGame().getActivePlayer();
			return me != NO_PLAYER && CvPlayerAI::getPlayerNonInl(me).isTurnActive();
		});
		host.def("ui_end_turn_message", [&ui] {
			const PlayerTypes me = GC.getGame().getActivePlayer();
			return me != NO_PLAYER && CvPlayerAI::getPlayerNonInl(me).isTurnActive() && ui.isEndTurnMessage();
		});
		// (the original's: END_TURN_GO, a green button, while units can still move; the turn over,
		// the end of turn message up, END_TURN_OVER_HIGHLIGHT, a red one)
		host.def("ui_end_turn_state", [&ui] { return int(ui.isEndTurnMessage() ? END_TURN_OVER_HIGHLIGHT : END_TURN_GO); });
		host.def("ui_should_show_research", [&ui] {
			const PlayerTypes me = GC.getGame().getActivePlayer();
			return me != NO_PLAYER && CvPlayerAI::getPlayerNonInl(me).getCurrentResearch() == NO_TECH && !ui.isCityScreenUp();
		});
		host.def("ui_help_string", [] { return py::reinterpret_steal<py::object>(PyUnicode_FromWideChar(g_help.data(), Py_ssize_t(g_help.size()))); });
		// The WorldBuilder: its mode, the mouse over the map (oc4wb, CyInterface)
		host.def("ui_set_world_builder", [&ui](bool on) { ui.setWorldBuilder(on); });
		host.def("ui_world_builder", [&ui] { return ui.worldBuilder(); });
		// Advanced Start: whether its buying screen is up, and what can be bought: the game core's own lists for it
		// (CvGameTextMgr's get...DataForAS), as [tab][list][(id, help, button)] with the numbers
		// CvWorldBuilderScreen.refreshAdvancedStartTabCtrl gives the tabs and lists.
		host.def("ui_in_advanced_start", [&ui] { return ui.isInAdvancedStart(); });
		host.def("ui_advanced_start_lists", [] {
			CvGameTextMgr& texts = CvGameTextMgr::GetInstance();
			std::vector<CvWBData> cities, buildings, automate, units, improvements, routes, visibility, techs;
			if (GC.getGame().getActivePlayer() != NO_PLAYER)
			{
				texts.getCityDataForAS(cities, buildings, automate);
				texts.getUnitDataForAS(units);
				texts.getImprovementDataForAS(improvements, routes);
				texts.getVisibilityDataForAS(visibility);
				texts.getTechDataForAS(techs);
			}
			const auto list = [](const std::vector<CvWBData>& items) {
				py::list out;
				for (const CvWBData& d : items)
				{
					const wchar_t* help = d.m_strHelp.GetCString();
					out.append(py::make_tuple(d.m_iId, py::reinterpret_steal<py::object>(PyUnicode_FromWideChar(help, Py_ssize_t(std::wcslen(help)))),
						std::string(d.m_strButton.GetCString())));
				}
				return out;
			};
			return py::make_tuple(py::make_tuple(list(cities), list(automate), list(buildings)), py::make_tuple(list(units)),
				py::make_tuple(list(routes), list(improvements)), py::make_tuple(list(visibility)), py::make_tuple(list(techs)));
		});
		host.def("ui_mouse_plot", [&ui] {
			if (ui.mouseX < 0)
				return py::make_tuple(ui.mouseX, ui.mouseY);
			const auto [x, y] = gameCorePlot({ ui.mouseX, ui.mouseY });
			return py::make_tuple(x, y);
		});
		host.def("ui_mouse_buttons", [&ui] { return py::make_tuple(ui.mouseLeft, ui.mouseRight); });
		host.def("ui_mouse_over_map", [&ui] { return ui.mouseOverMap; });
		host.def("ui_key", [](int which) {
			const render::Modifiers m = render::heldModifiers();
			return which == 0 ? m.shift : which == 1 ? m.ctrl : which == 2 && m.alt;
		});
		// sounds (CyInterface's, CyAudioGame's): by tag, by script id (type 1: 2D, 2: 3D), at a plot;
		// a talk's music
		Sounds& sounds = utility.sounds();
		host.def("audio_play", [&sounds](const std::string& tag) { sounds.play(tag); });
		host.def("ui_no_tech_splash", [&ui] { return ui.noTechSplash(); });
		// CivilizationIV.ini's settings the original's options screen has not (the options'
		// OpenCiv4 tab, oc4options): no tech splash, no event messages on the screen, the autosaves,
		// a frame cap.
		host.def("set_ini_options", [&ui, &utility](bool noTechSplash, bool noEventMessages, int autoSaveInterval, int autoSavesKept,
										 bool openciv4AutoSaves, int maxFrameRate) {
			ui.noTechSplashOption = noTechSplash;
			ui.noEventMessages = noEventMessages;
			utility.engine().autoSave.set({ std::max(0, autoSaveInterval), std::max(1, autoSavesKept), openciv4AutoSaves });
			utility.engine().maxFrameRate = std::max(0, maxFrameRate);
		});
		// What saves work (the options' OpenCiv4 tab, oc4options' _SPEED_FLAGS): each as before when its box is ticked.
		host.def("set_speed_options", [&utility](bool drawHidden) { utility.engine().drawHidden = drawHidden; });
		host.def("set_render_scale", [&utility](int percent) { utility.engine().renderScale = std::clamp(percent, 25, 100); });
		host.def("set_half_textures", [&utility](int groups, const std::string& picture, const std::string& line) {
			utility.engine().setHalfTextures({ uint32_t(groups) & 15u, picture, line });
		});
		// The option Cheat mode (the ini's CheatCode = chipotle): the cheat level, when it is switched
		// (Game Details' own Allow Debug Tools may have set it otherwise since).
		host.def("set_cheat_mode", [&utility](bool on) {
			static bool was = false;
			if (on == was)
				return;
			was = on;
			// (the options are applied before there is a game too; switched off in debug mode, that ends
			// first, the fog back with it)
			if (!on && GC.getGamePointer() && GC.getGame().isDebugMode() && utility.getChtLvl() > 0)
				GC.getGame().toggleDebugMode();
			utility.setChtLvl(on ? 1 : 0);
			if (GC.getGamePointer())
				GC.getGame().updateDebugModeCache();
		});
		// The debug mode's windows (oc4debug).
		host.def("debug_unit", [&ui] {
			const CvUnit* unit = ui.getHeadSelectedUnit();
			py::list figures;
			if (!unit)
				return py::make_tuple(py::none(), std::wstring(), figures);
			const EraTypes era = CvPlayerAI::getPlayerNonInl(unit->getOwner()).getCurrentEra();
			// (its formation's figures, as MapCapture has them)
			const int size = gDLL->getGraphicOption(GRAPHICOPTION_SINGLE_UNIT_GRAPHICS) ? 1 : std::clamp(unit->getGroupSize(), 1, 12);
			const int definitions = unit->getGroupDefinitions();
			std::vector<int> art;
			for (int d = 0; d < definitions; ++d)
				for (int r = 0; r < unit->getUnitGroupRequired(d) && int(art.size()) < size; ++r)
					art.push_back(d);
			for (int k = int(art.size()); definitions > 0 && k < size; ++k)
				art.push_back(k % definitions);
			if (!art.empty())
				art.resize(size_t(std::clamp(unit->getSubUnitsAlive(), 1, int(art.size()))));
			for (const int d : art)
				if (const CvArtInfoUnit* info = unit->getArtInfo(d, era))
					figures.append(std::string(info->getTag() ? info->getTag() : ""));
			return py::make_tuple(unit->getID(), std::wstring(unit->getName().GetCString()), figures);
		});
		host.def("debug_clips", [&ui](int figure) {
			py::list out;
			const CvUnit* unit = ui.getHeadSelectedUnit();
			if (!unit || !g_mapView)
				return out;
			for (const auto& c : g_mapView->debugClips(debugUnitKey(*unit), figure))
			{
				py::list keys;
				for (const auto& [at, text] : c.textKeys)
					keys.append(py::make_tuple(at, text));
				out.append(py::make_tuple(c.name, c.code, c.length, keys));
			}
			return out;
		});
		host.def("debug_play", [&ui](int figure, unsigned code, bool loop, float stagger) {
			if (const CvUnit* unit = ui.getHeadSelectedUnit(); unit && g_mapView)
				g_mapView->debugPlay(debugUnitKey(*unit), figure, code, loop, stagger);
		});
		host.def("debug_rate", [&ui](float rate) {
			if (const CvUnit* unit = ui.getHeadSelectedUnit(); unit && g_mapView)
				g_mapView->debugRate(debugUnitKey(*unit), rate);
		});
		host.def("debug_stop", [] {
			if (g_mapView)
				g_mapView->debugStop();
		});
		host.def("debug_switch", [&ui](const std::string& what, bool on) {
			if (what == "fog")
			{
				CvDLLEngineIFaceBase* engine = gDLL->getEngineIFace();
				if (on)
					engine->PushFogOfWar(FOGOFWARMODE_OFF);
				else
					engine->PopFogOfWar();
				engine->setFogOfWarFromStack();
			}
			else if (what == "interface")
				ui.toggleInterface(INTERFACE_HIDE_ALL);
			if (!g_mapView)
				return;
			auto& d = g_mapView->debug;
			static bool slow = false, superSlow = false, paused = false;
			if (what == "slow")
				slow = on;
			else if (what == "superSlow")
				superSlow = on;
			else if (what == "pause")
				paused = on;
			d.speed = paused ? 0.0f : superSlow ? 0.1f : slow ? 0.25f : 1.0f;
			for (const auto& [name, hidden] : { std::pair{ "terrain", &d.hideTerrain }, std::pair{ "water", &d.hideWater }, std::pair{ "culture", &d.hideCulture },
					 std::pair{ "features", &d.hideFeatures }, std::pair{ "improvements", &d.hideImprovements }, std::pair{ "cities", &d.hideCities },
					 std::pair{ "units", &d.hideUnits }, std::pair{ "flags", &d.hideFlags }, std::pair{ "bars", &d.hideBars }, std::pair{ "billboards", &d.hideBillboards },
					 std::pair{ "effects", &d.hideEffects }, std::pair{ "selection", &d.hideSelection }, std::pair{ "frozen", &d.frozen },
					 std::pair{ "routes", &d.hideRoutes }, std::pair{ "bonuses", &d.hideBonuses } })
				if (what == name)
					*hidden = on;
		});
		// The AI plays for the player, who watches (oc4watch; Utility's startWatching).
		host.def("watch_state", [&utility] {
			const Watch& w = utility.watch();
			return py::make_tuple(w.on(), w.paused(), w.turnsLeft(), utility.wholeMap(), int(utility.seat()), int(GC.getGame().getActivePlayer()), w.fast());
		});
		// A referee who watches (Utility::beginRefereeing): None, or whether the game is paused and each seat's state; the window asked for; to host no more.
		host.def("referee_state", [&utility]() -> py::object {
			if (!utility.refereeing())
				return py::none();
			py::list seats;
			for (const auto& [seat, state] : utility.hosted.seats)
				seats.append(py::make_tuple(seat, state));
			return py::make_tuple(utility.hosted.paused, seats);
		});
		host.def("referee_menu", [&ui] { return ui.refereeMenu.exchange(false); });
		host.def("referee_stop", [&ui] { ui.refereeStops = true; });
		host.def("net_watcher", [] { return Net::get().watcher(); }); // (one who only watches a game played elsewhere: watch.go)
		host.def("watch_moving", [&utility] { return utility.GetAutorun(); }); // (the AI's moves run right now)
		host.def("watch_problem", [&utility]() -> py::object {
			const char* why = "";
			return utility.canWatch(&why) ? py::object(py::none()) : py::object(py::str(why));
		});
		host.def("watch_start", [&utility](int turns) { return utility.startWatching(turns); });
		host.def("watch_stop", [&utility] { utility.stopWatching(); });
		host.def("watch_pause", [&utility](bool on) { utility.watch().pause(on); });
		host.def("watch_fast", [&utility](bool on) { utility.watch().setFast(on); });
		host.def("watch_whole_map", [&utility](bool on) { utility.setWholeMap(on); });
		host.def("watch_as", [&utility, &ui](int player) {
			if (!utility.viewAs(static_cast<PlayerTypes>(player)))
				return false;
			if (const CvCity* capital = CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(player)).getCapitalCity())
				ui.lookAtX = capital->getX(), ui.lookAtY = capital->getY();
			return true;
		});
		host.def("movie_playable", [&utility](const std::string& file) {
			const auto at = utility.assets().locate(file);
			return media::available() && at && !at->file.empty();
		});
		host.def("cheat_level", [&utility] { return utility.refereeing() ? 0 : utility.getChtLvl(); });
		// the scripts' messages (CyInterface.addMessage; addImmediateMessage: the active player's,
		// only shown)
		host.def("ui_add_combat_message", [&ui](int player, py::object text) {
			ui.addCombatMessage(static_cast<PlayerTypes>(player), CvWString(toWide(text).c_str()));
		});
		host.def("ui_add_message", [&ui](int player, bool force, int length, py::object text, py::object sound, int type, py::object icon, int color,
									   int x, int y, bool offArrows, bool onArrows) {
			const std::string s = sound.is_none() ? std::string() : narrow(sound), i = icon.is_none() ? std::string() : narrow(icon);
			ui.addMessage(player < 0 ? GC.getGame().getActivePlayer() : static_cast<PlayerTypes>(player), force, length < 0 ? GC.getEVENT_MESSAGE_TIME() : length,
				CvWString(toWide(text).c_str()), s.c_str(), static_cast<InterfaceMessageTypes>(type), i.c_str(), static_cast<ColorTypes>(color), x, y, offArrows,
				onArrows);
		});
		host.def("audio_play_id", [&sounds](int script, int type) {
			sounds.play(type == AUDIOTAG_3DSCRIPT ? AudioScripts::Script3D : AudioScripts::Script2D, script);
		});
		host.def("audio_play_at", [&sounds](const std::string& tag, int x, int y) {
			const CvPlot* plot = GC.getMap().plot(x, y);
			if (const TeamTypes team = GC.getGame().getActiveTeam(); plot && team != NO_TEAM && !plot->isVisible(team, false))
				return;
			sounds.play(tag, Sounds::Place{ float(x) + 0.5f, float(y) + 0.5f });
		});
		host.def("audio_talk_music", [&sounds](int intro, int loop) { sounds.setTalkMusic(intro, loop); });
		// the diplomacy screen: CyDiplomacy (what the script says and does) and what the screen shows
		Diplomacy& diplo = utility.diplomacy();
		TextManager& texts = utility.text();
		host.def("diplo_version", [&diplo] { return diplo.version(); });
		// (a hidden game, oc4referee.py: what could be traded with a leader as {(theirs, type, data): (how many, why not)}, the most
		// gold of each at once and per turn, whether trade connects the two)
		host.def("referee_table", [](int who) {
			const Diplomacy::Table& table = Diplomacy::tableOf(who);
			py::dict facts;
			for (const auto& [key, fact] : table.facts)
				facts[py::make_tuple(std::get<0>(key), std::get<1>(key), std::get<2>(key))] = py::make_tuple(fact.number, fact.denial);
			return py::make_tuple(facts, py::make_tuple(py::make_tuple(table.most[0][0], table.most[0][1]), py::make_tuple(table.most[1][0], table.most[1][1])), table.connected);
		});
		// (... and what a screen shows of all the players there are, worked out there: oc4referee.py's answer)
		host.def("referee_screen", &Asked::screen);
		host.def("diplo_who", [&diplo] { return int(diplo.who()); });
		host.def("diplo_player", [&diplo] { return int(diplo.player()); });
		host.def("diplo_data", [&diplo] { return diplo.data(); });
		host.def("diplo_comment", [&diplo] { return diplo.comment(); });
		host.def("diplo_set_ai_string", [&diplo, &texts](py::object text, py::object args) { diplo.setAIString(texts.formatRaw(toWide(text), textArgs(args))); });
		host.def("diplo_set_ai_comment", [&diplo](int comment) { diplo.setAIComment(comment); });
		host.def("diplo_ai_text", [&diplo] { return wide(diplo.aiText()); });
		host.def("diplo_clear_user", [&diplo] { diplo.clearUserComments(); });
		host.def("diplo_add_user", [&diplo, &texts](int comment, int data1, int data2, py::object text, py::object args) {
			diplo.addUserComment({ comment, data1, data2, texts.formatRaw(toWide(text), textArgs(args)) });
		});
		host.def("diplo_user", [&diplo] {
			py::list out;
			for (const Diplomacy::Comment& c : diplo.userComments())
				out.append(py::make_tuple(c.comment, c.data1, c.data2, wide(c.text)));
			return out;
		});
		host.def("diplo_start_trade", [&diplo](bool renegotiate) { diplo.startTrade(renegotiate); });
		host.def("diplo_end_trade", [&diplo] { diplo.endTrade(); });
		host.def("diplo_show_all", [&diplo](bool all) { diplo.showAllTrade(all); });
		host.def("diplo_trading", [&diplo] { return py::make_tuple(diplo.trading(), diplo.showingAll(), diplo.showingCurrent()); });
		host.def("diplo_edited", [&diplo] { return diplo.edited(); });
		host.def("diplo_our_empty", [&diplo] { return diplo.ourOfferEmpty(); });
		host.def("diplo_their_empty", [&diplo] { return diplo.theirOfferEmpty(); });
		host.def("diplo_at_war", [&diplo] { return diplo.atWar(); });
		host.def("diplo_is_ai_offer", [&diplo] { return diplo.isAIOffer(); });
		host.def("diplo_set_ai_offer", [&diplo](bool ai) { diplo.setAIOffer(ai); });
		host.def("diplo_offer", [&diplo] { return diplo.offerDeal(); });
		host.def("diplo_counter", [&diplo] { return diplo.counterPropose(); });
		host.def("diplo_implement", [&diplo] { diplo.implementDeal(); });
		host.def("diplo_declare_war", [&diplo] { diplo.declareWar(); });
		host.def("diplo_event", [&diplo](int event, int data1, int data2) { diplo.diploEvent(event, data1, data2); });
		host.def("diplo_annual", [&diplo] { return diplo.hasAnnualDeal(); });
		host.def("diplo_vassal_tribute", [&diplo] { return diplo.theirVassalTribute(); });
		host.def("diplo_close", [&diplo] { diplo.end(); });
		host.def("diplo_items", [&diplo](bool theirs, bool offered) {
			py::list out;
			for (const Diplomacy::Item& i : offered ? diplo.offer(theirs) : diplo.inventory(theirs))
				out.append(py::make_tuple(i.type, i.data, wide(i.text), i.icon, i.heading, i.denied));
			return out;
		});
		host.def("diplo_cancel", [&diplo](bool theirs, int row) {
			std::wstring reason;
			const bool done = diplo.cancelDeal(theirs, row, reason);
			return py::make_tuple(done, wide(reason));
		});
		host.def("diplo_deal_row", [&diplo](bool theirs, int row) { return diplo.isDealRow(theirs, row); });
		host.def("diplo_toggle", [&diplo](bool theirs, bool fromOffer, int type, int data, int amount) { diplo.toggle(theirs, fromOffer, type, data, amount); });
		host.def("diplo_offer_data", [&diplo](bool theirs) {
			py::list out;
			for (const auto& [type, data] : diplo.offerData(theirs))
				out.append(py::make_tuple(type, data));
			return out;
		});
		host.def("diplo_max_gold", [&diplo](bool theirs, bool perTurn) { return diplo.maxGold(theirs, perTurn); });

		// how wide a text is (CyInterface.determineWidth), in the window's font
		host.def("ui_text_width", [](py::object text, int font) {
			return g_textWidth ? g_textWidth(gameMarkup(toWide(text).c_str()), font) : estimatedWidth(toWide(text));
		}, py::arg("text"), py::arg("font") = -1);
		host.def("ui_text_measured", [] { return bool(g_textWidth); });
		// how high a text is when it wraps at a width, in a widget's font (FontTypes)
		host.def("ui_text_height", [](py::object text, int width, int font) {
			return g_textHeight ? g_textHeight(gameMarkup(toWide(text).c_str()), width, font) : (int(toWide(text).size()) * 7 / std::max(1, width) + 1) * 16;
		});

		// a panel style's layout: (how much lower than its place it is drawn when it has no title, its
		// margins: left, top, right, bottom, 1 when its title is the dark one on stone)
		host.def("ui_panel_layout", [](const std::string& style) {
			const std::array<float, 6> p = g_panelLayout ? g_panelLayout(style) : std::array<float, 6>{ 2, 0, 0, 0, 0, 0 };
			return py::make_tuple(int(p[0]), int(p[1]), int(p[2]), int(p[3]), int(p[4]), p[5] != 0);
		});

		// a table style's row, as the theme has it: (least height, room above, room below its content,
		// its headers' height, the room of its border: left, top, right, bottom)
		host.def("ui_table_row", [](const std::string& style) {
			const std::array<float, 8> r = g_tableRow ? g_tableRow(style) : std::array<float, 8>{ 24, 2, 2, 22, 0, 0, 0, 0 };
			return py::make_tuple(r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]);
		});

		// the plot list (the main interface's row size for the DLL's clicks on it)
		host.def("ui_plot_list_offset", [&ui] { return ui.getPlotListOffset(); });
		host.def("ui_city_tab", [&ui] { return ui.cityTab(); });
		host.def("ui_set_city_tab", [&ui](int tab) { ui.setCityTabSelectionRow(static_cast<CityTabTypes>(tab)); });
		host.def("ui_plot_list_column", [&ui] { return ui.getPlotListColumn(); });
		ui.plotListButtonsPerRow = [] {
			try
			{
				return py::module_::import("CvScreensInterface").attr("numPlotListButtons")().cast<int>();
			}
			catch (py::error_already_set& e)
			{
				printPythonError(e);
				return 1;
			}
		};

		// popups: a script's own (CyPopup), filled; the DLL's Python ones (CyPopupInfo)
		host.def("popup_launch", [&ui](int number, py::object header, py::list items, bool okButton, bool front) {
			Interface::Popup p;
			p.python = number;
			p.header = toWide(header);
			p.okButton = okButton;
			p.launched = true;
			for (py::handle h : items)
			{
				const py::tuple t = py::reinterpret_borrow<py::tuple>(h);
				Interface::Popup::Item& it = p.items.emplace_back();
				it.kind = static_cast<Interface::Popup::Item::Kind>(t[0].cast<int>());
				it.text = toWide(t[1]);
				it.help = toWide(t[2]);
				it.icon = narrow(t[3]);
				it.id = t[4].cast<int>();
				it.group = t[5].cast<int>();
				it.checked = t[6].cast<bool>();
				it.control = static_cast<Interface::Popup::Item::Control>(t[7].cast<int>());
				if (it.kind == Interface::Popup::Item::Kind::Button && it.icon.empty())
					it.flags = DLL_FONT_CENTER_JUSTIFY; // (a script's plain button has its text in the middle, seen in Wine)
				if (t.size() > 10) // (a spin box: its step and bounds)
				{
					it.spinStep = t[8].cast<int>();
					it.spinMin = t[9].cast<int>();
					it.spinMax = t[10].cast<int>();
				}
			}
			ui.queuePopup(std::move(p), front);
		});
		host.def("popup_info_add", [&ui](int player, int type, int data1, int data2, int data3, int flags, bool option1, bool option2, py::object text,
									   std::string onFocus, std::string onClicked, std::string module, py::list buttons) {
			auto* info = new CvPopupInfo(static_cast<ButtonPopupTypes>(type), data1, data2, data3, flags, option1, option2);
			info->setText(toWide(text).c_str());
			info->setOnFocusPythonCallback(onFocus.c_str());
			info->setOnClickedPythonCallback(onClicked.c_str());
			info->setPythonModule(module.c_str());
			for (py::handle h : buttons)
			{
				const py::tuple t = py::reinterpret_borrow<py::tuple>(h);
				info->addPythonButton(toWide(t[0]).c_str(), narrow(t[1]).c_str());
			}
			ui.addPopup(info, static_cast<PlayerTypes>(player), false, false);
		});
		ui.spaceshipScreenUp = [] {
			try
			{
				return py::module_::import("oc4screens").attr("spaceshipScreenUp")().cast<bool>();
			}
			catch (py::error_already_set& e)
			{
				printPythonError(e);
			}
			return false;
		};
		ui.screenUp = [] {
			try
			{
				return py::module_::import("oc4screens").attr("modalUp")().cast<bool>();
			}
			catch (py::error_already_set& e)
			{
				printPythonError(e);
			}
			return false;
		};
		// A script's popup answered: to the script (oc4screens: CvEventInterface.applyEvent).
		ui.onPythonAnswer = [](const Interface::Popup& p, const Interface::PopupAnswer& a) {
			try
			{
				py::list chosen, checked, edits;
				for (const auto& [key, id] : a.chosen)
					chosen.append(py::make_tuple(int(key.first), key.second, id));
				for (const auto& [group, bits] : a.checked)
					checked.append(py::make_tuple(group, bits));
				for (const auto& [group, text] : a.edits)
					edits.append(py::make_tuple(group, py::cast(text)));
				py::module_::import("oc4screens").attr("popupAnswered")(p.python, a.button, chosen, checked, edits);
			}
			catch (py::error_already_set& e)
			{
				printPythonError(e);
			}
		};
		host.def("screen_closed", [](int fileId) {
			try
			{
				py::module_::import("CvScreensInterface").attr("onClose")(py::make_tuple(fileId));
			}
			catch (py::error_already_set& e)
			{
				printPythonError(e);
			}
		});
	}

	namespace
	{
		std::pair<int, int> translatePlot(std::pair<int, int> p, const char* xName, const char* yName)
		{
			try
			{
				py::object map = py::module_::import("CvPythonExtensions").attr("CyMap")();
				if (py::hasattr(map, xName))
					return { map.attr(xName)(p.first).cast<int>(), map.attr(yName)(p.second).cast<int>() };
			}
			catch (py::error_already_set& e)
			{
				printPythonError(e);
			}
			return p;
		}
	}

	bool plotsTranslated()
	{
		try
		{
			return py::hasattr(py::module_::import("CvPythonExtensions").attr("CyMap")(), "getViewportXFromMapX");
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		return false;
	}

	std::pair<int, int> gameCorePlot(std::pair<int, int> window) { return translatePlot(window, "getMapXFromViewportX", "getMapYFromViewportY"); }
	std::pair<int, int> windowPlot(std::pair<int, int> gameCore) { return translatePlot(gameCore, "getViewportXFromMapX", "getViewportYFromMapY"); }

	EffectArt effectArt(int effect)
	{
		static std::unordered_map<int, EffectArt> cache;
		if (const auto it = cache.find(effect); it != cache.end())
			return it->second;
		EffectArt art;
		try
		{
			py::object info = py::module_::import("CvPythonExtensions").attr("CyGlobalContext")().attr("getEffectInfo")(effect);
			if (!info.is_none())
			{
				art.path = info.attr("getPath")().cast<std::string>();
				if (py::hasattr(info, "getScale"))
					art.scale = info.attr("getScale")().cast<float>();
			}
			// (not offered to Python: CvEffectInfo::getUpdateRate, DllExport)
			if (effect >= 0 && effect < GC.getNumEffectInfos())
				if (const float rate = GC.getEffectInfo(effect).getUpdateRate(); rate > 0 && rate < 100)
					art.rate = rate;
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		return cache[effect] = art;
	}

	std::vector<std::pair<int, int>> greatWallCities()
	{
		std::vector<std::pair<int, int>> out;
		try
		{
			py::dict scope;
			py::exec(R"(
import CvPythonExtensions as _c
_gc = _c.CyGlobalContext()
_walls = [b for b in range(_gc.getNumBuildingInfos()) if _gc.getBuildingInfo(b).isAreaBorderObstacle()]
found = []
if _walls:
	for _p in range(_gc.getMAX_PLAYERS()):
		_pl = _gc.getPlayer(_p)
		if not _pl.isAlive():
			continue
		(_city, _it) = _pl.firstCity(False)
		while _city:
			if [b for b in _walls if _city.getNumRealBuilding(b) > 0]:
				found.append((_city.getX(), _city.getY()))
			(_city, _it) = _pl.nextCity(_it, False)
)", scope);
			for (const auto& item : scope["found"])
			{
				const auto t = item.cast<py::tuple>();
				out.push_back({ t[0].cast<int>(), t[1].cast<int>() });
			}
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		return out;
	}

	// ---------------------------------------------------------------- the driver

	void Screens::setTextWidth(std::function<int(const std::string&, int)> width) { g_textWidth = std::move(width); }
	void Screens::setTextHeight(std::function<int(const std::string&, int, int)> height) { g_textHeight = std::move(height); }
	void Screens::setPanelLayout(std::function<std::array<float, 6>(const std::string&)> layout) { g_panelLayout = std::move(layout); }
	void Screens::setTableRow(std::function<std::array<float, 8>(const std::string&)> row) { g_tableRow = std::move(row); }

	void Screens::endGame()
	{
		try
		{
			py::module_::import("oc4screens").attr("endGame")();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
	}

	bool Screens::start(int width, int height)
	{
		try
		{
			py::module_ screens = py::module_::import("oc4screens");
			screens.attr("setResolution")(width, height);
			m_mainId = py::module_::import("CvScreenEnums").attr("MAIN_INTERFACE").cast<int>();
			m_techChooserId = py::module_::import("CvScreenEnums").attr("TECH_CHOOSER").cast<int>();
			py::module_::import("CvScreensInterface").attr("showMainInterface")();
			m_utility.gameInterface().makeInterfaceDirty();
			m_utility.gameInterface().techSplash = true;
			// (the profile's field of view, CivilizationIV.ini's FIELD_OF_VIEW, over GlobalDefines.xml's)
			py::module_::import("oc4options").attr("gameStarted")(); // (its own errors its own)
			py::module_::import("oc4debug").attr("newGame")();
			py::module_::import("oc4watch").attr("newGame")();
			if (g_mapView)
				g_mapView->debug = {}, g_mapView->debugStop();
			m_active = true;
			m_laidOut = m_seenSize = { width, height };
			m_nextMainUpdate = {};
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
			m_active = false;
		}
		return m_active;
	}

	std::string Screens::menuSoundtrack()
	{
		try
		{
			return py::module_::import("oc4menu").attr("soundtrack")().cast<std::string>();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
			return "AS2D_OPENING_MENU";
		}
	}

	bool Screens::startMenu(int width, int height, const std::string& title, const std::vector<std::string>& mapScripts,
		const std::vector<std::pair<std::filesystem::path, std::string>>& saveFolders, const std::vector<std::string>& mods,
		const std::string& message, const std::string& page)
	{
		try
		{
			py::module_::import("oc4screens").attr("setResolution")(width, height);
			py::module_ menu = py::module_::import("oc4menu");
			py::list maps, folders, others;
			for (const std::string& m : mapScripts)
				maps.append(py::bytes(m));
			for (const auto& [folder, label] : saveFolders)
				folders.append(py::make_tuple(py::bytes(utf8Path(folder)), py::bytes(label)));
			for (const std::string& m : mods)
				others.append(py::bytes(m));
			menu.attr("show")(py::bytes(title), maps, folders, py::bytes(message), py::bytes(page), others);
			m_mainId = menu.attr("MENU").cast<int>();
			m_active = m_menu = true;
			m_laidOut = m_seenSize = { width, height };
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
			m_active = m_menu = false;
		}
		return m_active;
	}

	void Screens::setWaiting(const std::string& role, const std::string& headline, const std::vector<std::string>& lines, const std::string& address,
		int here, int players)
	{
		if (!m_menu)
			return;
		try
		{
			py::list more;
			for (const std::string& line : lines)
				more.append(py::bytes(line));
			py::module_::import("oc4menu").attr("setWaiting")(py::bytes(role), py::bytes(headline), more, py::bytes(address), here, players);
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
	}

	void Screens::showNetDialog(const std::string& kind, const std::vector<int>& seats)
	{
		try
		{
			py::list who;
			for (const int seat : seats)
				who.append(seat);
			py::module_::import("oc4net").attr("show")(kind, who);
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
	}

	void Screens::closeNetDialog()
	{
		try
		{
			py::module_::import("oc4net").attr("closeForGame")();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
	}

	std::string Screens::takeNetChoice()
	{
		try
		{
			const py::object c = py::module_::import("oc4net").attr("takeChoice")();
			return c.is_none() ? std::string() : c.cast<std::string>();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
			return {};
		}
	}

	std::string Screens::netWords(const std::string& which)
	{
		try
		{
			return py::module_::import("oc4net").attr("words")(which).cast<std::string>();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
			return {};
		}
	}

	std::optional<MenuChoice> Screens::takeMenuChoice()
	{
		if (!m_menu)
			return std::nullopt;
		try
		{
			const py::object c = py::module_::import("oc4menu").attr("takeChoice")();
			if (c.is_none())
				return std::nullopt;
			const py::tuple t = c.cast<py::tuple>();
			const std::string kind = t[0].cast<std::string>();
			MenuChoice choice;
			choice.tailscale = py::module_::import("oc4menu").attr("overTailscale")().cast<bool>();
			const py::tuple patience = py::module_::import("oc4menu").attr("patience")().cast<py::tuple>();
			choice.awayMinutes = patience[0].cast<int>();
			choice.awayVotes = patience[1].cast<int>();
			choice.turnTimer = patience[2].cast<int>();
			if (kind == "load")
			{
				choice.kind = MenuChoice::Kind::Load;
				const std::string path = t[1].cast<std::string>();
				choice.save = std::filesystem::path(std::u8string(path.begin(), path.end()));
				if (py::len(t) > 2)
					choice.host = t[2].cast<int>();
			}
			else if (kind == "mod")
			{
				choice.kind = MenuChoice::Kind::Mod;
				choice.mod = t[1].cast<std::string>();
				if (py::len(t) > 2)
					choice.menuPage = t[2].cast<std::string>();
			}
			else if (kind == "join")
			{
				choice.kind = MenuChoice::Kind::Join;
				choice.join = t[1].cast<std::string>();
			}
			else if (kind == "relay")
			{
				choice.kind = MenuChoice::Kind::Relay;
				choice.join = t[1].cast<std::string>();
			}
			else if (kind == "new")
			{
				choice.kind = MenuChoice::Kind::NewGame;
				const py::dict d = t[1].cast<py::dict>();
				const auto text = [&](const char* key, std::string& to) {
					if (d.contains(key))
						to = d[key].cast<std::string>();
				};
				text("map", choice.game.mapScript);
				text("size", choice.game.worldSize);
				text("climate", choice.game.climate);
				text("sea", choice.game.seaLevel);
				text("era", choice.game.era);
				text("speed", choice.game.gameSpeed);
				text("handicap", choice.game.handicap);
				text("scenarioHandicap", choice.game.scenarioHandicap);
				text("scenarioSpeed", choice.game.scenarioSpeed);
				text("civ", choice.game.civilization);
				text("leader", choice.game.leader);
				if (d.contains("seed"))
					choice.game.seed = d["seed"].cast<unsigned>();
				if (d.contains("players"))
					choice.game.players = d["players"].cast<int>();
				if (d.contains("advancedStartPoints"))
					choice.game.advancedStartPoints = d["advancedStartPoints"].cast<int>();
				// {GAMEOPTION_...: on}, [VICTORY_...], {option: value}, {slot: {status, civ, leader, team}}
				if (d.contains("options"))
					for (const auto& [name, on] : d["options"].cast<py::dict>())
						choice.game.options.emplace_back(name.cast<std::string>(), on.cast<bool>());
				if (d.contains("victories"))
				{
					for (const py::handle v : d["victories"])
						choice.game.victories.push_back(v.cast<std::string>());
					if (choice.game.victories.empty())
						choice.game.victories.push_back("NONE");
				}
				if (d.contains("mapOptions"))
					for (const auto& [option, value] : d["mapOptions"].cast<py::dict>())
						choice.game.mapOptions[option.cast<int>()] = value.cast<int>();
				if (d.contains("slots"))
					for (const auto& [slot, value] : d["slots"].cast<py::dict>())
					{
						const py::dict v = value.cast<py::dict>();
						SlotSetting set;
						const std::string status = v.contains("status") ? v["status"].cast<std::string>() : "ai";
						set.status = status == "human" ? SlotSetting::Status::Human
							: status == "closed"       ? SlotSetting::Status::Closed
													   : SlotSetting::Status::AI;
						if (v.contains("civ"))
							set.civilization = v["civ"].cast<std::string>();
						if (v.contains("leader"))
							set.leader = v["leader"].cast<std::string>();
						if (v.contains("team"))
							set.team = v["team"].cast<int>();
						choice.game.slots[slot.cast<int>()] = std::move(set);
					}
				if (d.contains("addOns"))
					for (const py::handle a : d["addOns"])
						choice.addOns.push_back(a.cast<std::string>());
				if (d.contains("host"))
					choice.host = d["host"].cast<int>();
			}
			return choice;
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		return std::nullopt;
	}

	void Screens::closeMenu()
	{
		if (!m_menu)
			return;
		try
		{
			py::module_::import("oc4menu").attr("close")();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		m_active = m_menu = false;
		m_items.clear();
		m_version = -1;
	}

	bool Screens::menuUp()
	{
		if (!m_active)
			return false;
		if (m_menu || m_utility.diplomacy().active())
			return true;
		try
		{
			return py::module_::import("oc4screens").attr("modalUp")().cast<bool>();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
			return false;
		}
	}

	bool Screens::themeChanged()
	{
		std::filesystem::path now = m_utility.assets().artTheme();
		if (now == m_themeFile)
			return false;
		m_themeFile = std::move(now);
		py::module_::import("oc4screens").attr("themeChanged")();
		return true;
	}

	void Screens::frame(render::MapWindow& window, int width, int height)
	{
		// (a new scale: the next frame's size, which lays the screens out again)
		window.setUiScale(m_utility.uiScale());
		// (Ctrl+Shift+W in the window: the player's choice, kept in the profile)
		if (const auto toggled = window.takeWasdPanToggle())
		{
			m_utility.chooseWasdPan(*toggled);
			try
			{
				py::module_::import("oc4options").attr("setWasdPan")(*toggled);
			}
			catch (py::error_already_set& e)
			{
				printPythonError(e);
			}
		}
		window.setWasdPan(m_utility.wasdPan());
		window.setLeftDragPan(m_utility.leftDragPan());
		render::setMacKeys(m_utility.macKeys());
		// (Ctrl+Shift+E: the same)
		if (const auto toggled = window.takeAutoEndTurnToggle())
		{
			m_utility.chooseAutoEndTurn(*toggled);
			try
			{
				py::module_::import("oc4options").attr("setAutoEndTurn")(*toggled);
			}
			catch (py::error_already_set& e)
			{
				printPythonError(e);
			}
		}
		window.setAutoEndTurn(m_utility.autoEndTurn());
		// (a minimap toggle switched, by its button or its key: kept in the profile, as the
		// original keeps it at once, for every game after)
		if (const auto toggles = mapToggles(m_utility); g_profileToggles && toggles != *g_profileToggles)
		{
			g_profileToggles = toggles;
			try
			{
				py::module_::import("oc4options").attr("setMapToggles")(toggles[0], toggles[1], toggles[2], toggles[3]);
			}
			catch (py::error_already_set& e)
			{
				printPythonError(e);
			}
		}
		window.setMaxFrameRate(m_utility.engine().maxFrameRate);
		window.setDrawHidden(m_utility.engine().drawHidden);
		window.setRenderScale(m_utility.engine().renderScale);
		// (once, now that the window has its graphics card: what it is, for the options' recommendation,
		// which a first start takes)
		if (static bool told = false; !told)
		{
			told = true;
			const auto f = window.gpuFacts();
			std::printf("  graphics card: %s%s%s%s, %d threads, a screen %d pixels wide\n", f.name.c_str(), f.vendor.c_str(),
				f.architecture.empty() ? "" : " ", f.architecture.c_str(), f.threads, f.screenWidth);
			try
			{
				py::module_::import("oc4options").attr("computerSeen")(f.name, f.vendor, f.architecture, f.fallback, f.threads, f.screenWidth,
					m_utility.engine().scripted.load());
			}
			catch (py::error_already_set& e)
			{
				printPythonError(e);
			}
		}
		{
			const auto half = m_utility.engine().halfTextures();
			window.setHalfTextures(half.groups, half.picture, half.line);
		}
		g_mapView = m_menu ? nullptr : &window.mapView();
		if (!m_menu) // (the main menu has no map to scroll)
			window.setEdgeScroll(m_utility.edgeScroll());
		g_display = window.uiDisplay();
		window.setUiTakesKeys(menuUp(), !m_menu);
		// (new answers in a talk: the keyboard's choice was among the old ones, and Return is the
		// talk's own again)
		{
			std::vector<std::pair<int, std::wstring>> answers;
			for (const Diplomacy::Comment& c : m_utility.diplomacy().userComments())
				answers.emplace_back(c.comment, c.text);
			if (answers != m_talkAnswers)
			{
				window.clearKeyChoice();
				m_talkAnswers = std::move(answers);
			}
		}
		if (!m_active)
			return;
		if (m_menu)
		{
			// (the menu is no game's screen: nothing to update, no talks; another window size
			// lays it out again once the size settles)
			try
			{
				py::module_ screens = py::module_::import("oc4screens");
				const auto now = std::chrono::steady_clock::now();
				if (std::pair{ width, height } != m_seenSize)
				{
					m_seenSize = { width, height };
					m_sizeChanged = now;
				}
				const bool restyled = themeChanged();
				if (restyled || (m_seenSize != m_laidOut && now - m_sizeChanged > std::chrono::milliseconds(300)))
				{
					m_laidOut = m_seenSize;
					screens.attr("setResolution")(width, height);
					py::module_::import("oc4menu").attr("relayout")();
					py::module_::import("oc4options").attr("resized")();
					py::module_::import("oc4net").attr("resized")();
				}
				// (a newer release found in the background since the menu was drawn: its notice)
				if (const std::string update = updateAvailable(); update != m_updateShown)
				{
					m_updateShown = update;
					py::module_::import("oc4menu").attr("updateChanged")();
				}
				const auto [mouseX, mouseY] = window.mousePosition();
				screens.attr("setMouse")(std::max(mouseX, 0), std::max(mouseY, 0));
				// (the game's screens the menu opens, the Hall of Fame and the Civilopedia: updated as in a game;
				// the menu is there again when none is up)
				m_menuCovered = false;
				const float dt = m_lastUpdate.time_since_epoch().count() ? std::min(std::chrono::duration<float>(now - m_lastUpdate).count(), 0.25f) : 0.0f;
				m_lastUpdate = now;
				for (py::handle id : screens.attr("shownScreens")().cast<py::list>())
					if (const int screen = id.cast<int>(); screen != m_mainId && screen != kOptionsScreen && screen != kNetScreen)
					{
						m_menuCovered = true;
						py::module_::import("CvScreensInterface").attr("update")(py::make_tuple(screen, dt));
					}
				py::module_::import("oc4menu").attr("covered")(m_menuCovered);
				if (const long long version = screens.attr("version")().cast<long long>(); version != m_version)
				{
					m_version = version;
					rebuild(window);
				}
				screenMinimap(window);
			}
			catch (py::error_already_set& e)
			{
				printPythonError(e);
			}
			return;
		}
		Interface& ui = m_utility.gameInterface();
		try
		{
			py::module_ screens = py::module_::import("oc4screens");
			// Another window size: once it settles, the main interface is laid out again for it (the
			// scripts place everything by the resolution when they make their screens).
			const auto now = std::chrono::steady_clock::now();
			if (std::pair{ width, height } != m_seenSize)
			{
				m_seenSize = { width, height };
				m_sizeChanged = now;
			}
			const bool restyled = themeChanged();
			if (restyled || (m_seenSize != m_laidOut && now - m_sizeChanged > std::chrono::milliseconds(300)))
			{
				m_laidOut = m_seenSize;
				screens.attr("reset")(m_mainId);
				screens.attr("setResolution")(width, height);
				py::module_::import("CvScreensInterface").attr("showMainInterface")();
				py::module_::import("oc4options").attr("resized")();
				py::module_::import("oc4net").attr("resized")();
				m_utility.gameInterface().makeInterfaceDirty();
				m_nextMainUpdate = {};
			}
			screens.attr("setResolution")(m_laidOut.first, m_laidOut.second);
			const auto [mouseX, mouseY] = window.mousePosition();
			screens.attr("setMouse")(std::max(mouseX, 0), std::max(mouseY, 0));
			py::module_ entry = py::module_::import("CvScreensInterface");
			// The main interface, four times a second as the original engine updates it (its script
			// counts so: BUG's clock takes 250 ms off its alternate period at each update). What
			// changes in it is redrawn below, every frame, as the game marks it dirty.
			constexpr auto kMainUpdate = std::chrono::milliseconds(250);
			if (now >= m_nextMainUpdate)
			{
				// (a frame late now and then keeps the beat; a long stall starts it again)
				m_nextMainUpdate = now - m_nextMainUpdate < kMainUpdate ? m_nextMainUpdate + kMainUpdate : now + kMainUpdate;
				entry.attr("forceScreenUpdate")(py::make_tuple(m_mainId));
				// (Advanced Start's screen as often, "every 250 MS" says CvWorldBuilderScreen.updateScreen: it shows
				// the points left and makes its lists again after a purchase, Advanced_Start_DIRTY_BIT)
				if (ui.isInAdvancedStart() && ui.worldBuilder())
					entry.attr("forceScreenUpdate")(py::make_tuple(py::module_::import("CvScreenEnums").attr("WORLDBUILDER_SCREEN")));
				// The turn timer's time left, which the original engine draws itself
				// (CvGameTextMgr::getTurnTimerText; nothing without the timer).
				CvWString timer;
				CvGameTextMgr::GetInstance().getTurnTimerText(timer);
				// (a multiplayer game's own clock, TurnClock.h, in the game core's form)
				std::wstring text = timer.GetCString();
				if (const int s = m_netPlayers ? m_netPlayers->seconds : -1; s >= 0)
					text = std::format(L"{}:{:02}:{:02}{}", s / 3600, s / 60 % 60, s % 60, text.empty() ? L"" : L" -- ") + text;
				screens.attr("setTurnTimer")(m_mainId, wide(text));
				if (m_netPlayers)
				{
					py::list rows;
					for (const auto& r : m_netPlayers->rows)
						rows.append(py::make_tuple(r[0], r[1], r[2] != 0, r[3] != 0, r[4] != 0));
					const py::object said = py::module_::import("oc4net").attr("players")(m_mainId, rows, m_netPlayers->paused);
					// (development, OC4_MP_LOG: what the corner says, each time it says something else)
					static const bool log = std::getenv("OC4_MP_LOG") != nullptr;
					if (static std::string before; log && !said.is_none())
						if (const std::string now = said.cast<std::string>(); now != before)
						{
							std::printf("  corner: %s\n", (before = now).c_str());
							std::fflush(stdout);
						}
				}
			}
			// The turn log, as the game core asks for it.
			switch (ui.turnLogRequest.exchange(Interface::TurnLog::None))
			{
			case Interface::TurnLog::Toggle: py::module_::import("oc4turnlog").attr("toggle")(); break;
			case Interface::TurnLog::Show: py::module_::import("oc4turnlog").attr("show")(ui.turnLogTarget.exchange(-1)); break;
			case Interface::TurnLog::Refresh: py::module_::import("oc4turnlog").attr("refresh")(); break;
			default: break;
			}
			py::module_::import("oc4debug").attr("tick")(); // (the Unit Debug Menu: the unit selected now)
			py::module_::import("oc4watch").attr("tick")(); // (the AI plays for the player: its window)
			// The screens over it, as the original engine updates them every frame (the replay
			// plays its turns so, the military advisor's flashing plots end so).
			const float dt = m_lastUpdate.time_since_epoch().count() ? std::min(std::chrono::duration<float>(now - m_lastUpdate).count(), 0.25f) : 0.0f;
			m_lastUpdate = now;
			bool techChooser = false;
			for (py::handle id : screens.attr("shownScreens")().cast<py::list>())
				if (const int screen = id.cast<int>(); screen != kDiplomacyScreen)
				{
					entry.attr("update")(py::make_tuple(screen, dt));
					techChooser = techChooser || screen == m_techChooserId;
				}
			// The tech advisor told when the research changes, as the original engine does
			// (CvScreensInterface.forceScreenUpdate: "forced from net message"): a tech clicked,
			// queued with Shift, learnt, the turns left. Its techs then take their colours and
			// numbers again (CvTechChooser.updateTechRecords).
			// (read through the scripts' CyPlayer and CyTeam, oc4screens.researchState: the core's
			// own functions are not all exported to the engine on Windows)
			const std::string research = techChooser ? screens.attr("researchState")().cast<std::string>() : std::string();
			if (research.empty())
				m_research.clear();
			else if (research != m_research)
			{
				// (redrawn when it comes up: the original's shows the turns left at once)
				entry.attr(m_research.empty() ? "forceScreenRedraw" : "forceScreenUpdate")(py::make_tuple(m_techChooserId));
				m_research = research;
			}
			if (ui.anyDirty())
				entry.attr("forceScreenRedraw")(py::make_tuple(m_mainId));
			// Diplomacy: the next talk waiting, when no popup is up (the game's script says what the
			// leader says and what the player can answer), and its screen again when it changed.
			// (before the popups still queued, which wait for it, as the original's: seen in Wine)
			Diplomacy& diplomacy = m_utility.diplomacy();
			// (nor while an advisor or another screen is up: a first meeting waits until it is closed, seen
			// in Wine, testgames/shots/adv-select)
			if (diplomacy.next(ui.isPopupUp() || (ui.screenUp && ui.screenUp())))
			{
				py::list args;
				args.append(diplomacy.comment());
				const auto commentArgs = diplomacy.commentArgs();
				args.append(int(commentArgs.size()));
				for (const TextManager::Arg& a : commentArgs)
					if (const auto* s = std::get_if<std::wstring>(&a))
						args.append(wide(*s));
					else if (const auto* d = std::get_if<double>(&a))
						args.append(*d);
					else
						args.append(std::get<long long>(a));
				py::module_::import("CvDiplomacyInterface").attr("beginDiplomacy")(py::tuple(args));
			}
			if (diplomacy.version() != m_diploVersion)
			{
				m_diploVersion = diplomacy.version();
				screens.attr("diploShow")();
				// (a talk begun or ended: the interface shows what it hides in one, the flag and the
				// unit's model, again, or hides it)
				if (diplomacy.active() != m_diploActive)
				{
					m_diploActive = diplomacy.active();
					ui.makeInterfaceDirty();
				}
			}
			if (const long long version = screens.attr("version")().cast<long long>(); version != m_version)
			{
				m_version = version;
				rebuild(window);
			}
			screenMinimap(window);
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
			if (++m_failures > 20)
			{
				std::printf("  the game's screens failed too often: the host's own interface again\n");
				m_active = false;
				window.setUi({});
			}
		}
		// The help for the widget under the mouse, in the screens' help area.
		if (const int hovered = window.uiHovered(); hovered != m_hovered)
		{
			m_hovered = hovered;
			// (in a talk the answer under the mouse is the highlighted one, the keys' too: oc4screens)
			if (m_utility.diplomacy().active())
				try
				{
					const Item* h = hovered >= 0 && size_t(hovered) < m_items.size() ? &m_items[size_t(hovered)] : nullptr;
					const int answer = h && h->name.rfind("DiploAnswer", 0) == 0 ? std::atoi(h->name.c_str() + 11) : -1;
					py::module_::import("oc4screens").attr("diploHover")(answer);
				}
				catch (py::error_already_set& e)
				{
					printPythonError(e);
				}
			const std::string text = hovered >= 0 && size_t(hovered) < m_items.size() ? help(m_items[size_t(hovered)]) : std::string();
			float x = 7, y = float(height) - 172, w = 300;
			bool right = true, down = false, framed = false, floating = false;
			int fit = 0;
			try
			{
				// (a tooltip at the widget where the original shows one: the World Builder's)
				const auto [mx, my] = window.mousePosition();
				const Item* it = hovered >= 0 && size_t(hovered) < m_items.size() ? &m_items[size_t(hovered)] : nullptr;
				if (py::object tip = it && !text.empty() ? py::module_::import("oc4screens").attr("tooltipPlace")(it->screen, it->name, it->x0, it->y0, it->x1, it->y1, mx, my, width)
						: py::none(); !tip.is_none())
				{
					auto t = tip.cast<py::tuple>();
					x = t[0].cast<float>();
					y = t[1].cast<float>();
					w = t[2].cast<float>();
					right = t[3].cast<bool>();
					down = t[4].cast<bool>();
					// (in the theme's tooltip, as Wine's: the map under it at 15 %)
					framed = true;
					fit = t[5].cast<bool>() ? 2 : 1;
				}
				else if (py::object area = py::module_::import("oc4screens").attr("helpArea")(); !area.is_none())
				{
					auto t = area.cast<py::tuple>();
					x = t[0].cast<float>();
					y = t[1].cast<float>();
					// (the original wraps at the minimum width when there is one, BUG's main interface's
					// 300 of 350; the plain game's 150 gives 267 on a screen 1600 wide, whatever the text
					// and whatever is asked for later: taken as a sixth of the screen at least)
					const float minWidth = t[3].cast<float>();
					w = minWidth > 0 ? std::max(minWidth, float(width) / 6) : t[2].cast<float>();
					right = t[4].cast<bool>();
					down = t[5].cast<bool>();
					framed = t.size() > 6 && t[6].cast<bool>();
					floating = t.size() > 7 && t[7].cast<bool>();
				}
			}
			catch (py::error_already_set& e)
			{
				printPythonError(e);
			}
			window.setUiHelp(text, x, y, w, right, down, framed, fit, floating);
		}
	}

	// The picture of its land a replay keeps (CvReplayInfo::getMinimapPixels: MINIMAP_RENDER_SIZE square, half a byte a
	// pixel, DXT1's), for a replay from the Hall of Fame. This game's own is drawn from its map.
	void Screens::replayPicture(CyReplayInfo& cy, render::MapWindow::ScreenMinimap& s)
	{
		const CvReplayInfo* info = cy.getReplayInfo();
		const auto* inside = reinterpret_cast<const char*>(info);
		const py::object own = py::module_::import("CvPythonExtensions").attr("CyGame")().attr("getReplayInfo")();
		if (!info || (!own.is_none() && info == own.cast<CyReplayInfo&>().getReplayInfo()) || (inside >= reinterpret_cast<const char*>(&cy) && inside < reinterpret_cast<const char*>(&cy + 1)))
			return;
		const unsigned char* pixels = info->getMinimapPixels();
		const int size = GC.getDefineINT("MINIMAP_RENDER_SIZE");
		if (!pixels || size < 4 || size % 4)
			return;
		if (m_replayShown != info || !m_replayPicture)
		{
			gfx::Image dxt{ .format = gfx::PixelFormat::BC1, .width = uint32_t(size), .height = uint32_t(size) };
			const size_t bytes = size_t(size) * size_t(size) / 2;
			dxt.mips.push_back({ uint32_t(size), uint32_t(size), uint32_t(size) * 2, 0, bytes });
			const auto* from = reinterpret_cast<const std::byte*>(pixels);
			dxt.data.assign(from, from + bytes);
			m_replayPicture = std::make_shared<const std::vector<uint8_t>>(gfx::decodeBgra(dxt));
			m_replayShown = info;
			++m_replayPictures;
		}
		s.picture = m_replayPicture, s.pictureSize = uint32_t(size), s.pictureVersion = m_replayPictures;
	}

	// A screen's own minimap, when it changed (its plots where the window shows them, or as
	// they are on another map).
	void Screens::screenMinimap(render::MapWindow& window)
	{
		py::module_ screens = py::module_::import("oc4screens");
		if (const py::object mm = screens.attr("minimapOverlay")(m_minimapVersion); !mm.is_none())
		{
			render::MapWindow::ScreenMinimap s;
			const py::tuple t = mm.cast<py::tuple>();
			if (t.size() >= 7)
			{
				s.version = m_minimapVersion = t[0].cast<long long>();
				s.width = t[1].cast<int>(), s.height = t[2].cast<int>();
				const bool sameMap = t[3].cast<bool>();
				s.territory = t[4].cast<float>();
				s.terrain = sameMap;
				s.wholeMap = t.size() >= 8 && t[7].cast<bool>();
				if (t.size() >= 9 && !t[8].is_none())
					replayPicture(t[8].cast<CyReplayInfo&>(), s);
				CvMap& map = GC.getMap();
				const int W = sameMap ? map.getGridWidth() : s.width, H = sameMap ? map.getGridHeight() : s.height;
				const auto place = [&](int x, int y) -> std::optional<std::pair<int, int>> {
					return x >= 0 && y >= 0 && x < W && y < H ? std::optional(std::pair{ x, y }) : std::nullopt;
				};
				if (sameMap)
					s.width = W, s.height = H;
				s.colors.assign(size_t(std::max(W, 0)) * size_t(std::max(H, 0)), 0);
				for (py::handle h : t[5].cast<py::list>())
				{
					const py::tuple c = py::reinterpret_borrow<py::tuple>(h);
					if (const auto at = place(c[0].cast<int>(), c[1].cast<int>()); at && at->first >= 0 && at->first < W && at->second >= 0 && at->second < H)
						s.colors[size_t(at->first) + size_t(at->second) * size_t(W)] = c[2].cast<uint32_t>();
				}
				for (py::handle h : t[6].cast<py::list>())
				{
					const py::tuple c = py::reinterpret_borrow<py::tuple>(h);
					if (const auto at = place(c[0].cast<int>(), c[1].cast<int>()))
						s.flashes.push_back({ at->first, at->second, c[2].cast<uint32_t>() });
				}
			}
			else
				m_minimapVersion = 0;
			window.setScreenMinimap(std::move(s));
		}
	}

	std::string Screens::help(const Item& item) const
	{
		if (item.widget >= 0 && item.widget != WIDGET_GENERAL)
		{
			CvWStringBuffer text;
			CvWidgetDataStruct w{ item.data1, item.data2, item.option, static_cast<WidgetTypes>(item.widget) };
			Asked::help(text, w);
			if (!text.isEmpty())
			{
				g_help = text.getCString();
				return gameMarkup(text.getCString());
			}
			// (a widget type the game core has no help for, as the World Builder's buttons: the
			// script's own help text, else oc4screens.hostWidgetHelp's)
		}
		try
		{
			const std::wstring text = toWide(py::module_::import("oc4screens").attr("widgetText")(item.screen, item.name, item.widget != WIDGET_GENERAL ? item.widget : -1, item.data1, item.data2, item.option));
			g_help = text;
			return gameMarkup(text.c_str());
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		return {};
	}

	namespace
	{
		// A graph's layers as a picture, W by H: each fills all under its line, a later one over the ones before.
		std::vector<uint8_t> graphPicture(const py::list& layers, int W, int H)
		{
			std::vector<uint8_t> px(size_t(W) * size_t(H) * 4, 0);
			for (py::handle h : layers)
			{
				const py::tuple layer = py::reinterpret_borrow<py::tuple>(h);
				const uint32_t c = layer[0].cast<uint32_t>();
				std::vector<std::pair<float, float>> line;
				for (py::handle p : layer[1].cast<py::list>())
				{
					const py::tuple at = py::reinterpret_borrow<py::tuple>(p);
					line.emplace_back(at[0].cast<float>(), at[1].cast<float>());
				}
				size_t k = 1;
				for (int x = 0; x < W && line.size() >= 2; ++x)
				{
					const float u = (float(x) + 0.5f) / float(W);
					while (k + 1 < line.size() && line[k].first < u)
						++k;
					const auto &a = line[k - 1], &b = line[k];
					if (u < a.first || u > b.first)
						continue;
					const float value = a.second + (b.second - a.second) * (u - a.first) / std::max(b.first - a.first, 1e-6f);
					for (int y = std::clamp(int(std::lround((1 - value) * float(H))), 0, H); y < H; ++y)
					{
						uint8_t* to = &px[(size_t(y) * size_t(W) + size_t(x)) * 4];
						to[0] = uint8_t(c >> 16), to[1] = uint8_t(c >> 8), to[2] = uint8_t(c), to[3] = 255;
					}
				}
			}
			return px;
		}

		void graphItem(GraphPicture& g, render::MapWindow::UiItem& item, int version, const py::handle& layers, std::wstring labelX, std::wstring labelY)
		{
			// (the room round the filled part, for the labels: 20 and 17 pixels in the replay's, 550 by 264, on Windows)
			const int W = int(item.x1 - item.x0) - 40, H = int(item.y1 - item.y0) - 34;
			if (W > 0 && H > 0 && version > 0)
			{
				if (g.version != version || !g.pixels || g.width != W || g.height != H)
					g = { version, W, H, std::make_shared<const std::vector<uint8_t>>(graphPicture(layers.cast<py::list>(), W, H)) };
				item.picture = g.pixels, item.pictureWidth = W, item.pictureHeight = H, item.pictureVersion = uint64_t(version);
			}
			item.labelX = std::move(labelX), item.labelY = std::move(labelY);
		}
	}

	void Screens::rebuild(render::MapWindow& window)
	{
		using Kind = render::MapWindow::UiItem::Kind;
		static const std::pair<const char*, Kind> kKinds[] = { { "panel", Kind::Panel }, { "image", Kind::Image }, { "imagebutton", Kind::ImageButton },
			{ "button", Kind::Button }, { "checkbox", Kind::CheckBox }, { "label", Kind::Label }, { "text", Kind::Text }, { "multiline", Kind::Multiline },
			{ "bar", Kind::Bar }, { "line", Kind::Line }, { "header", Kind::Header }, { "cell", Kind::Cell }, { "dropdown", Kind::Dropdown },
			{ "endturn", Kind::EndTurnText }, { "endbutton", Kind::EndTurnButton }, { "minimap", Kind::Minimap }, { "graphic", Kind::Graphic },
			{ "separator", Kind::Separator }, { "edit", Kind::Edit }, { "slider", Kind::Slider }, { "graph", Kind::Graph }, { "option", Kind::Cell }, { "flag", Kind::Flag }, { "scrollbar", Kind::Scrollbar },
			{ "leaderhead", Kind::Leaderhead }, { "model", Kind::Model }, { "movie", Kind::Movie }, { "row", Kind::Row }, { "plot", Kind::Plot } };
		std::vector<render::MapWindow::UiItem> items;
		m_items.clear();
		if (const char* dump = std::getenv("OC4_UI_DUMP"))
			py::module_::import("oc4screens").attr("dump")(std::string(dump));
		const py::list list = py::module_::import("oc4screens").attr("display")();
		// (the texts that stand for a check box, setLabelFor: as HTML's <label for>)
		std::map<std::pair<int, std::string>, std::string> labelsFor;
		for (py::handle h : py::module_::import("oc4screens").attr("labelsFor")())
		{
			const py::tuple t = py::reinterpret_borrow<py::tuple>(h);
			const py::tuple key = t[0].cast<py::tuple>();
			labelsFor[{ key[0].cast<int>(), narrow(key[1]) }] = narrow(t[1]);
		}
		for (py::handle h : list)
		{
			const py::tuple t = py::reinterpret_borrow<py::tuple>(h);
			const std::string kindName = narrow(t[1]);
			const auto kind = std::ranges::find_if(kKinds, [&](const auto& k) { return kindName == k.first; });
			if (kind == std::end(kKinds))
				continue;
			render::MapWindow::UiItem item;
			item.kind = kind->second;
			item.x0 = t[2].cast<float>();
			item.y0 = t[3].cast<float>();
			item.x1 = t[4].cast<float>();
			item.y1 = t[5].cast<float>();
			if (!t[6].is_none())
			{
				const py::tuple c = t[6].cast<py::tuple>();
				item.clipped = true;
				for (size_t k = 0; k < 4; ++k)
					item.clip[k] = c[k].cast<float>();
			}
			item.style = narrow(t[7]);
			item.text = gameMarkup(toWide(t[8]).c_str());
			item.texture = narrow(t[9]);
			item.texture2 = narrow(t[10]);
			item.font = t[11].cast<int>();
			item.flags = t[12].cast<int>();
			item.state = t[13].cast<bool>();
			item.enabled = t[14].cast<bool>();
			const int hitTest = t[15].cast<int>();
			if (!t[16].is_none())
			{
				const py::tuple c = t[16].cast<py::tuple>();
				item.hasColor = true;
				item.color = { c[0].cast<float>(), c[1].cast<float>(), c[2].cast<float>() };
				item.alpha = c[3].cast<float>();
			}
			Item info;
			const py::tuple key = t[0].cast<py::tuple>();
			info.screen = key[0].cast<int>();
			info.name = narrow(key[1]);
			info.part = key[2].cast<int>();
			info.kind = kindName;
			info.widget = t[17].cast<int>();
			info.data1 = t[18].cast<int>();
			info.data2 = t[19].cast<int>();
			info.option = t[20].cast<bool>();
			info.x0 = item.x0, info.y0 = item.y0, info.x1 = item.x1, info.y1 = item.y1;
			info.checkbox = item.kind == Kind::CheckBox;
			info.enabled = item.enabled;
			if (item.kind == Kind::Label || item.kind == Kind::Text)
				if (const auto f = labelsFor.find({ info.screen, info.name }); f != labelsFor.end())
					info.labelFor = f->second;
			if (item.kind == Kind::Movie)
				info.movie = item.texture;
			if (item.kind == Kind::ImageButton && t.size() >= 24)
				item.pulse = t[23].cast<bool>();
			if (item.kind == Kind::ImageButton && t.size() >= 25)
				item.listItem = t[24].cast<bool>();
			if ((item.kind == Kind::ImageButton || item.kind == Kind::CheckBox) && t.size() >= 26)
				item.hoverLight = t[25].cast<bool>();
			if ((item.kind == Kind::Bar || item.kind == Kind::Scrollbar || item.kind == Kind::Slider) && t.size() >= 25)
			{
				item.barStart = t[23].cast<float>();
				item.barPercent = t[24].cast<float>();
				item.barLast = t.size() >= 26 && t[25].cast<bool>();
			}
			if (item.kind == Kind::Graph)
				graphItem(m_graphs[info.name], item, t[23].cast<int>(), t[24], toWide(t[8]), toWide(t[25]));
			if (item.kind == Kind::Leaderhead)
			{
				// (the leader's art: its model, its animations, its scene; "attitude action count")
				const int leader = std::atoi(item.texture.c_str());
				item.texture.clear();
				if (leader >= 0 && leader < GC.getNumLeaderHeadInfos())
				{
					const CvLeaderHeadInfo& info = GC.getLeaderHeadInfo(LeaderHeadTypes(leader));
					item.leaderButton = info.getButton();
					if (const CvArtInfoLeaderhead* art = info.getArtInfo())
					{
						item.texture = art->getNIF() ? art->getNIF() : "";
						item.texture2 = art->getKFM() ? art->getKFM() : "";
						item.leaderBackground = art->getBackgroundKFM() ? art->getBackgroundKFM() : "";
					}
				}
				std::sscanf(item.text.c_str(), "%d %d %d", &item.attitude, &item.action, &item.actionSerial);
				item.text.clear();
			}
			if (item.kind == Kind::Flag)
			{
				// (the player's: the map's flag model of its era, its colours)
				const FlagArt flag = flagArt(std::atoi(item.text.c_str()));
				if (flag.model && flag.model->getNIF())
				{
					item.flagNif = flag.model->getNIF();
					item.flagKfm = flag.model->getKFM() ? flag.model->getKFM() : "";
					item.texture = (flag.white ? "opaque:" : "") + flag.decal;
					item.hasColor = true;
					item.color = flag.primary;
					item.flagSecondary = flag.secondary;
				}
				item.text.clear();
			}
			if (item.kind == Kind::Plot)
			{
				// ("x y distance option": the map around that plot, seen from that far)
				int option = 0;
				std::sscanf(item.text.c_str(), "%d %d %f %d", &item.plotX, &item.plotY, &item.plotDistance, &option);
				item.text.clear();
			}
			if (item.kind == Kind::Model)
			{
				// (a unit's or a resource's model: its art's SHADERNIF, as on the map)
				item.texture = shaderModel(item.texture);
				// ("tilt turn scale animated|button", "...|button|layers")
				int animated = 1;
				int owner = -1;
				char kind = 0, place = 0, tag[128] = "";
				std::sscanf(item.text.c_str(), "%f %f %f %d %d %c %c %127[^| ]", &item.modelTilt, &item.modelTurn, &item.modelScale, &animated, &owner, &kind, &place, tag);
				if (*tag)
					modelScene(item, kind, place, tag);
				// (the player whose colour the model wears: the primary colour, as on the map)
				if (owner >= 0 && owner < MAX_PLAYERS)
					if (const int pc = CvPlayerAI::getPlayerNonInl(static_cast<PlayerTypes>(owner)).getPlayerColor(); pc >= 0 && pc < GC.getNumPlayerColorInfos())
					{
						const NiColorA& col = GC.getColorInfo(static_cast<ColorTypes>(GC.getPlayerColorInfo(static_cast<PlayerColorTypes>(pc)).getColorTypePrimary())).getColor();
						item.modelColor = { col.r, col.g, col.b };
					}
				item.modelAnimated = animated != 0;
				if (const size_t bar = item.text.find('|'); bar != std::string::npos)
				{
					item.leaderButton = item.text.substr(bar + 1);
					if (const size_t second = item.leaderButton.find('|'); second != std::string::npos)
					{
						item.modelLayers = item.leaderButton.substr(second + 1);
						item.leaderButton.resize(second);
						if (item.modelLayers == "menu")
							item.modelMenu = true, item.modelLayers.clear();
					}
				}
				item.text.clear();
			}
			const bool buttonLike = item.kind == Kind::ImageButton || item.kind == Kind::Button || item.kind == Kind::CheckBox ||
				item.kind == Kind::Dropdown || item.kind == Kind::EndTurnButton || item.kind == Kind::Cell || item.kind == Kind::Scrollbar ||
				item.kind == Kind::Edit || item.kind == Kind::Slider;
			// (a text, setText, is clicked as a button is: the scripts' "EXIT"s are texts)
			item.mainInterface = !m_menu && info.screen == m_mainId;
			item.besidePopup = item.mainInterface && info.name.starts_with("OC4Net");
			item.interactive = hitTest != HITTEST_NOHIT && (buttonLike || item.kind == Kind::Text || item.kind == Kind::Movie || (info.widget >= 0 && info.widget != WIDGET_GENERAL) ||
				!info.labelFor.empty() || // (a check box's text: a click on it turns the box)
				(item.kind == Kind::Header && info.part <= -100)); // (a sorting table's header)
			item.blocks = (info.screen != m_mainId && (item.kind == Kind::Panel || item.kind == Kind::Image || item.kind == Kind::Graphic || item.kind == Kind::Leaderhead ||
				item.kind == Kind::Model || item.kind == Kind::Movie || item.kind == Kind::Plot)) ||
				item.style == "__droplist";
			items.push_back(std::move(item));
			m_items.push_back(std::move(info));
		}
		window.setUi(std::move(items));
		m_hovered = -2; // (the help again, the items are new)
	}

	void Screens::input(render::MapWindow& window)
	{
		if (!m_active)
			return;
		m_mouse = window.mousePosition();
		const render::Modifiers held = render::heldModifiers();
		modifiers(held.shift, held.ctrl, held.alt);
		moveOnOff(window);
		// A movie at its end: its screen hears NOTIFY_MOVIE_DONE.
		constexpr int kMovieDone = 19; // NotifyCode in oc4engine.py
		// Keys typed into an edit box, and whether one takes them.
		try
		{
			py::module_ screens = py::module_::import("oc4screens");
			if (const std::wstring typed = window.takeUiTyped(); !typed.empty())
				screens.attr("typeIntoEdit")(typed);
			window.setUiTextFocus(screens.attr("editFocused")().cast<bool>());
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		if (g_folderRequest)
			window.chooseFolder(*std::exchange(g_folderRequest, std::nullopt));
		if (const auto folder = window.takeChosenFolder())
			try
			{
				py::module_::import("oc4options").attr("folderChosen")(*folder);
			}
			catch (py::error_already_set& e)
			{
				printPythonError(e);
			}
		for (const std::string& file : window.takeMoviesDone())
			if (const auto it = std::ranges::find(m_items, file, &Item::movie); it != m_items.end())
				scriptInput(*it, kMovieDone, 0, 0, false, false, false, false);
		for (const auto& click : window.takeUiClicks())
			if (click.item < 0)
			{
				// (a click on none of the widgets closes an open pull down's list, ends typing)
				try
				{
					py::module_::import("oc4screens").attr("closeDropdown")();
					py::module_::import("oc4screens").attr("focusEdit")(-1, "");
				}
				catch (py::error_already_set& e)
				{
					printPythonError(e);
				}
			}
			else if (size_t(click.item) < m_items.size() && (click.barTo >= 0 || click.barStep != 0))
			{
				// A scroll bar held: what it scrolls follows its grip, or steps a line or a page.
				const Item& it = m_items[size_t(click.item)];
				try
				{
					py::module_::import("oc4screens").attr("scrollBar")(it.screen, it.name, it.part, click.barTo, click.barStep);
				}
				catch (py::error_already_set& e)
				{
					printPythonError(e);
				}
			}
			else if (size_t(click.item) < m_items.size())
			{
				if (click.x >= 0)
					m_mouse = { click.x, click.y }; // (a slider's: where the mouse was then)
				m_held = click.held;
				if (std::getenv("OC4_PLAY_LOG"))
					std::printf("  mouse on %d/%s/%d\n", m_items[size_t(click.item)].screen, m_items[size_t(click.item)].name.c_str(), m_items[size_t(click.item)].part);
				this->click(m_items[size_t(click.item)], click.right, click.shift, click.ctrl, click.alt);
			}
	}

	void Screens::moveOnOff(render::MapWindow& window)
	{
		// The mouse onto a widget and off it: its script hears NOTIFY_CURSOR_MOVE_ON and _OFF, as
		// the original's widgets tell it (the civics screen shows the civic under the mouse in its
		// column's help, the religion screen and BUG's unit list theirs). The widget is known by
		// its screen, name and part: a script that redraws on it (new widgets, the same name) hears
		// it once. Only the game's screens (not the host's menu, options, turn log or talks).
		constexpr int kMoveOn = 4, kMoveOff = 5; // NotifyCode in oc4engine.py
		const int hovered = m_menu && !m_menuCovered ? -1 : window.uiHovered();
		std::optional<Item> now;
		if (hovered >= 0 && size_t(hovered) < m_items.size())
		{
			const Item& it = m_items[size_t(hovered)];
			if (it.screen != kDiplomacyScreen && it.screen != kOptionsScreen && it.screen != kTurnLogScreen && !it.name.empty() &&
				!it.name.starts_with("OC4") && it.kind != "option" && it.kind != "header" && it.kind != "scrollbar" && it.kind != "cell" && it.kind != "row")
				now = it;
		}
		const auto same = [](const Item& a, const Item& b) { return a.screen == b.screen && a.name == b.name && a.part == b.part; };
		if (now ? m_movedOn && same(*m_movedOn, *now) : !m_movedOn)
			return;
		const std::optional<Item> before = std::exchange(m_movedOn, now);
		// (what the original's say: the widget's name and number and nothing else, its type, data and
		// the mouse's place 0; a table's rows say nothing. Logged in Wine, testgames/shots/adv-select/
		// notify.py. With the widget's data the espionage advisor's + counted the mouse coming over it
		// as a click)
		const auto tell = [this](Item it, int notify) {
			it.widget = it.data1 = it.data2 = 0;
			it.option = false;
			scriptInput(it, notify, 0, 0, false, false, false, false);
		};
		if (before)
			// (if it is still there)
			if (const auto it = std::ranges::find_if(m_items, [&](const Item& i) { return same(i, *before); }); it != m_items.end())
				tell(*it, kMoveOff);
		if (now)
			tell(*now, kMoveOn);
	}

	bool Screens::click(const std::string& name, int part, bool shift, bool ctrl, bool alt)
	{
		for (const Item& it : m_items)
			if (it.name == name && (part == -1 || it.part == part))
			{
				if (std::getenv("OC4_PLAY_LOG"))
					std::printf("  clicked %s/%d (widget %d, %d, %d): %s\n", name.c_str(), it.part, it.widget, it.data1, it.data2, help(it).c_str());
				const Item clicked = it;
				modifiers(shift, ctrl, alt);
				click(clicked, false, shift, ctrl, alt);
				modifiers(false, false, false);
				return true;
			}
		return false;
	}

	bool Screens::hover(render::MapWindow& window, const std::string& name, int part)
	{
		for (size_t i = 0; i < m_items.size(); ++i)
			if (m_items[i].name == name && (part == -1 || m_items[i].part == part))
			{
				window.hoverUi(int(i));
				return true;
			}
		return false;
	}

	void Screens::click(const Item& it, bool right, bool shift, bool ctrl, bool alt)
	{
		// A check box's text (setLabelFor), as HTML's <label for>: a left click on it is a click on
		// the box, its turn, its sound and what its script hears; a box that is greyed takes none.
		// (The text keeps its own tool tip and right click.)
		if (!it.labelFor.empty() && !right)
			if (const auto box = std::ranges::find_if(m_items, [&](const Item& i) { return i.screen == it.screen && i.name == it.labelFor && i.checkbox; });
				box != m_items.end())
			{
				if (box->enabled)
				{
					const Item clicked = *box; // (the click may rebuild the items)
					click(clicked, right, shift, ctrl, alt);
				}
				return;
			}
		// (a click anywhere but on the plot's menu closes it)
		if (!it.name.starts_with("OC4Flyout"))
			hideFlyout();
		// (the button pressed, heard by the scripts first, as the original's: BUG's plot list takes
		// Shift, Ctrl and Alt from it)
		mouseEvent(right ? 3 : 1, m_mouse.first, m_mouse.second, -1, -1, true, shift, ctrl, alt);
		// What the script hears: a click (NOTIFY_CLICKED, the part), or an item of a list
		// chosen (NOTIFY_LISTBOX_ITEM_SELECTED, its index; a table's column as the mouse's x).
		constexpr int kClicked = 0, kListItem = 11;
		int notify = kClicked, data = it.part < 0 ? 0 : (it.part & 0xFFFF), column = 0;
		try
		{
			py::module_ screens = py::module_::import("oc4screens");
			// What a click sounds like, told from a recording of the original on Windows with its ambience off, each
			// click matched against the game's SND_IF files (testgames/shots/pn50-feedback2/s25.sh, snd2.m4a): a tech
			// of the tech advisor, a civic's name, the victory and info advisors' tabs SND_IF_SELECT; a religion, a
			// check box turned on, SND_IF_TOGGLEON; a unit in the city's list SND_IF_SCREENMULTI. (Their scripts'
			// names are Audio2DScripts.xml's; that one turned off is TOGGLEOFF follows from the name.)
			if (!right)
			{
				const bool takes = it.widget >= 0 && it.widget != WIDGET_GENERAL;
				if (it.kind == "checkbox")
					m_utility.sounds().play(screens.attr("isChecked")(it.screen, it.name).cast<bool>() ? "AS2D_IF_TOGGLEOFF" : "AS2D_IF_TOGGLEON");
				else if (it.kind == "imagebutton" && it.part >= 0) // (a button list's: addMultiListControlGFC)
					m_utility.sounds().play("AS2D_IF_MULTIBUTTONCLICK");
				else if (it.kind == "button" || it.kind == "imagebutton" || it.kind == "endbutton" || it.kind == "dropdown" || it.kind == "option" || it.kind == "text" || (takes && it.kind != "label" && it.kind != "cell"))
					m_utility.sounds().play("AS2D_IF_SELECT");
			}
			// (a click on an edit box types into it; on anything else, into none)
			screens.attr("focusEdit")(it.kind == "edit" && !right ? it.screen : -1, it.name);
			if (it.kind == "header")
			{
				// A sorting table's header: its rows by that column (the engine's own; the script hears nothing).
				screens.attr("closeDropdown")();
				if (!right)
					screens.attr("sortBy")(it.screen, it.name, it.part);
				return;
			}
			if (it.kind == "slider")
			{
				// A slider: set to the stop nearest the mouse (pressed or dragged there); its script hears
				// NOTIFY_SLIDER_NEWSTOP with the stop when it changes. No sound: the original's sliders
				// make none.
				constexpr int kSliderNewStop = 20; // NotifyCode in oc4engine.py
				if (it.name.starts_with("OC4Drag"))
				{
					// A window's title bar or edge (oc4screens.windowDrags): the window follows the mouse.
					if (!right)
						screens.attr("windowDrag")(it.screen, it.name, m_mouse.first, m_mouse.second, m_held);
					return;
				}
				screens.attr("closeDropdown")();
				if (right)
					return;
				if (const py::object stop = screens.attr("sliderTo")(it.screen, it.name, m_mouse.first, m_mouse.second); !stop.is_none())
					scriptInput(it, kSliderNewStop, stop.cast<int>(), 0, false, shift, ctrl, alt);
				return;
			}
			if (it.kind == "scrollbar")
			{
				// A scroll bar: what it scrolls moves so that its grip is under the mouse.
				screens.attr("closeDropdown")();
				if (!right)
					screens.attr("scrollTo")(it.screen, it.name, it.part, m_mouse.first, m_mouse.second);
				return;
			}
			if (it.screen == kDiplomacyScreen)
			{
				// The engine's own screen: its clicks are its own (an answer, an item to trade).
				screens.attr("closeDropdown")();
				screens.attr("diploClick")(it.name, it.part, right, shift);
				return;
			}
			if (it.kind == "option")
			{
				// An item of an open pull down's list: the pull down's.
				if (right || !screens.attr("chooseOption")(it.screen, it.name, it.part).cast<bool>())
					return;
				notify = kListItem;
				data = it.part;
			}
			else
			{
				// (any other click closes the open list; one on a pull down opens its own)
				screens.attr("closeDropdown")();
				if (it.kind == "dropdown")
				{
					if (!right)
						screens.attr("openDropdown")(it.screen, it.name);
					return;
				}
			}
			if (it.kind == "cell" && !right)
				if (const py::object row = screens.attr("rowClicked")(it.screen, it.name, it.part, shift, ctrl); !row.is_none())
				{
					notify = kListItem;
					data = row[py::int_(0)].cast<int>();
					column = row[py::int_(1)].cast<int>();
				}
			// The globe's layer buttons and their options: the engine's own, not the DLL's.
			if ((it.widget == WIDGET_GLOBELAYER || it.widget == WIDGET_GLOBELAYER_OPTION) && !right)
			{
				m_utility.chooseGlobeLayer(it.widget == WIDGET_GLOBELAYER, it.data1);
				return;
			}
			// The WorldBuilder's buttons (the engine's own: save, load, its modes, ...): oc4wb.
			if (it.widget >= WIDGET_WB_UNITNAME_EDITBOX && it.widget <= WIDGET_WB_REGENERATE_MAP && !right)
			{
				py::module_::import("oc4wb").attr("widgetClicked")(it.widget, it.data1, it.data2);
				return;
			}
			// The engine's own "close this screen" (a wonder's movie's OK): the screen it is on closes.
			if (it.widget == WIDGET_CLOSE_SCREEN && !right)
			{
				screens.attr("hide")(it.screen);
				py::module_::import("CvScreensInterface").attr("onClose")(py::make_tuple(it.screen));
				return;
			}
			// (one's own leader, with no one it is shown for (data2 -1): takes no click, as the foreign
			// advisor's in Wine; its help is there. With a data2 of a player it does)
			if (it.widget == WIDGET_LEADERHEAD && it.data2 < 0 && !right && it.data1 == int(GC.getGame().getActivePlayer()))
				return;
			// (a check box turns first: what its action's script then sets it to holds, the military
			// advisor's leaders)
			if (it.checkbox && !right)
				screens.attr("toggle")(it.screen, it.name);
			// (the end turn button while the AI plays for who watches: one turn, then paused)
			if (it.widget == WIDGET_END_TURN && m_utility.watch().on())
			{
				if (!right)
					m_utility.watch().step();
				return;
			}
			// The widget's own action in the DLL, as the original's widgets have it.
			if (it.widget >= 0 && it.widget != WIDGET_GENERAL)
			{
				CvWidgetDataStruct w{ it.data1, it.data2, it.option, static_cast<WidgetTypes>(it.widget) };
				m_utility.setModifierKeys(shift, ctrl, alt);
				if (right)
					CvDLLWidgetData::getInstance().executeAltAction(w);
				else
					CvDLLWidgetData::getInstance().executeAction(w);
				m_utility.setModifierKeys(false, false, false);
			}
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
			return;
		}
		scriptInput(it, notify, data, column, right, shift, ctrl, alt);
	}

	void Screens::scriptInput(const Item& it, int notify, int data, int column, bool right, bool shift, bool ctrl, bool alt, int ident)
	{
		try
		{
			// The name's digits are its item id ("CityTab2": "CityTab", 2; a name without them 0, as
			// BUG's domestic advisor finds its pull down's, "DomPagesDD" "0").
			size_t digits = it.name.size();
			while (digits > 0 && std::isdigit(static_cast<unsigned char>(it.name[digits - 1])))
				--digits;
			const std::string function = it.name.substr(0, digits);
			const int id = ident >= 0 ? ident : digits < it.name.size() ? std::atoi(it.name.c_str() + digits) : 0;
			// (the button let go; a key, and the mouse's way over a widget, have none)
			const bool button = notify < 4 || notify > 6;
			const py::object flags = button ? py::object(py::module_::import("CvPythonExtensions").attr("MouseFlags").attr(right ? "MOUSE_RBUTTONUP" : "MOUSE_LBUTTONUP")) : py::object(py::int_(0));
			py::list args;
			for (const py::object& o : { py::cast(notify), py::cast(data), flags, py::cast(id),
					 py::cast(it.screen), py::cast(function), py::cast(shift), py::cast(ctrl), py::cast(alt), py::cast(column), py::cast(notify == 11 ? data : 0), // (a row chosen: its column and row)
				
					 py::cast(it.widget), py::cast(it.data1), py::cast(it.data2), py::cast(it.option) })
				args.append(o);
			// (the host's own screens: the menu's, the turn log's)
			const char* handler = it.name.starts_with("OC4WB") ? "oc4wb" : it.name.starts_with("OC4Flyout") ? "oc4flyout" : it.name.starts_with("OC4Watch") ? "oc4watch" : it.screen == kOptionsScreen ? "oc4options" : it.screen == kNetScreen || it.name.starts_with("OC4Net") ? "oc4net" : m_menu && it.screen == m_mainId ? "oc4menu" :
				it.screen == kTurnLogScreen ? "oc4turnlog" : "CvScreensInterface";
			py::module_::import(handler).attr("handleInput")(py::tuple(args));
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
	}

	bool Screens::wheel(int x, int y, int delta)
	{
		if (!m_active)
			return false;
		try
		{
			return py::module_::import("oc4screens").attr("wheel")(x, y, delta, render::heldModifiers().shift).cast<bool>();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		return false;
	}

	void Screens::character(int key, bool down, bool shift, bool ctrl, bool alt)
	{
		if (!m_active || (m_menu && !m_menuCovered) || key < 0)
			return;
		int top = -1;
		try
		{
			top = py::module_::import("oc4screens").attr("topScreen")().cast<int>();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		if (top < 0 || top == kDiplomacyScreen || top == kOptionsScreen || top == kTurnLogScreen)
			return;
		// (what the original's hears, printed by its handleInput: [6, the key, 0, down, the screen,
		// no name, Shift, Ctrl, Alt, 0, 0, WIDGET_GENERAL, 0, 0, no option])
		constexpr int kCharacter = 6;
		Item it;
		it.screen = top;
		it.widget = WIDGET_GENERAL;
		it.data1 = it.data2 = 0;
		scriptInput(it, kCharacter, key, 0, false, shift, ctrl, alt, down ? 1 : 0);
	}

	void Screens::modifiers(bool shift, bool ctrl, bool alt)
	{
		const std::array<std::pair<int, bool>, 3> keys{ { { FInputDevice::KB_LSHIFT, shift }, { FInputDevice::KB_LCONTROL, ctrl }, { FInputDevice::KB_LALT, alt } } };
		for (size_t i = 0; i < keys.size(); ++i)
			if (std::exchange(m_modifiers[i], keys[i].second) != keys[i].second)
				character(keys[i].first, keys[i].second, shift, ctrl, alt);
	}

	bool Screens::keyEvent(int key, bool shift, bool ctrl, bool alt, int mouseX, int mouseY, int plotX, int plotY)
	{
		bool taken = false;
		m_utility.setModifierKeys(shift, ctrl, alt);
		try
		{
			py::module_ events = py::module_::import("CvEventInterface");
			for (const int type : { 6 /*EventKeyDown*/, 7 /*EventKeyUp*/ })
			{
				// (the handlers read the last six: debug, unused, Alt, Ctrl, Shift, cheats)
				const py::object r = events.attr("onEvent")(py::make_tuple("kbdEvent", type, key, mouseX, mouseY, plotX, plotY, false, false, alt, ctrl, shift, false));
				if (type == 6)
					taken = !r.is_none() && PyObject_IsTrue(r.ptr()) == 1;
			}
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		m_utility.setModifierKeys(false, false, false);
		return taken;
	}

	void Screens::mouseOverPlot()
	{
		if (!m_active || m_menu)
			return;
		try
		{
			py::module_ entry = py::module_::import("CvScreensInterface");
			for (py::handle id : py::module_::import("oc4screens").attr("shownScreens")().cast<py::list>())
				if (const int screen = id.cast<int>(); screen != kDiplomacyScreen)
					entry.attr("mouseOverPlot")(py::make_tuple(screen));
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
	}

	bool Screens::showFlyout(const CvPlot& plot, int mouseX, int mouseY)
	{
		hideFlyout();
		if (!m_active || m_menu)
			return false;
		GC.getGame().startFlyoutMenu(&plot, g_flyout);
		if (g_flyout.empty())
			return false;
		try
		{
			// (each: its text, and 0 an item to do, 1 the start of a submenu, 2 its end: the game core
			// puts a submenu's items between a NO_FLYOUT with a title and one without)
			py::list texts;
			for (const CvFlyoutMenuData& item : g_flyout)
				texts.append(py::make_tuple(wide(std::wstring(item.m_strTitle.GetCString())),
					item.m_eFlyout != NO_FLYOUT ? 0 : item.m_strTitle.empty() ? 2 : 1));
			py::module_::import("oc4flyout").attr("show")(texts, mouseX, mouseY);
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
			g_flyout.clear();
			return false;
		}
		return true;
	}

	bool Screens::hideFlyout()
	{
		if (!m_active)
			return false;
		g_flyout.clear();
		try
		{
			return py::module_::import("oc4flyout").attr("hide")().cast<bool>();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		return false;
	}

	bool Screens::mouseEvent(int type, int mouseX, int mouseY, int plotX, int plotY, bool interfaceConsumed, bool shift, bool ctrl, bool alt)
	{
		if (!m_active || m_menu)
			return false;
		bool taken = false;
		m_utility.setModifierKeys(shift, ctrl, alt);
		try
		{
			const py::list shown = py::module_::import("oc4screens").attr("shownScreens")().cast<py::list>();
			// (the handlers read the last six: debug, unused, Alt, Ctrl, Shift, cheats)
			const py::object r = py::module_::import("CvEventInterface")
									 .attr("onEvent")(py::make_tuple("mouseEvent", type, mouseX, mouseY, plotX, plotY, interfaceConsumed,
										 py::tuple(shown), false, false, alt, ctrl, shift, false));
			taken = !r.is_none() && PyObject_IsTrue(r.ptr()) == 1;
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		m_utility.setModifierKeys(false, false, false);
		return taken;
	}

	bool Screens::diploKey(unsigned key)
	{
		if (!m_active || !m_utility.diplomacy().active())
			return false;
		try
		{
			return py::module_::import("oc4screens").attr("diploKey")(key).cast<bool>();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		return false;
	}

	void Screens::debugWindow(bool unit)
	{
		if (!m_active || m_menu)
			return;
		try
		{
			py::module_::import("oc4debug").attr(unit ? "toggleUnitMenu" : "toggleMenu")();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
	}

	void Screens::watchKey()
	{
		if (!m_active || m_menu)
			return;
		try
		{
			py::module_::import("oc4watch").attr("key")();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
	}

	bool Screens::holdsInput()
	{
		if (!m_active || m_menu)
			return false;
		try
		{
			return py::module_::import("oc4screens").attr("holdsInput")().cast<bool>();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		return false;
	}

	bool Screens::holdsMessages()
	{
		if (!m_active || m_menu)
			return false;
		try
		{
			return py::module_::import("oc4screens").attr("holdsMessages")().cast<bool>();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		return false;
	}

	bool Screens::onlyTurnLog()
	{
		if (!m_active || m_menu)
			return false;
		try
		{
			return py::module_::import("oc4screens").attr("onlyTurnLog")().cast<bool>();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		return false;
	}

	bool Screens::closeTop()
	{
		if (!m_active || m_menu)
			return false;
		try
		{
			return py::module_::import("oc4screens").attr("escapeTop")().cast<bool>();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		return false;
	}

	bool Screens::escape()
	{
		if (!m_active)
			return false;
		try
		{
			py::module_ screens = py::module_::import("oc4screens");
			if (screens.attr("closeDropdown")().cast<bool>())
				return true;
			if (hideFlyout())
				return true;
			if (m_menu)
				return (m_menuCovered && screens.attr("escapeTop")().cast<bool>()) || py::module_::import("oc4menu").attr("escape")().cast<bool>();
			// (a talk: its way out, when it has one, even with an advisor opened over it: the
			// original's Esc answers the talk under it, seen in Wine)
			if (m_utility.diplomacy().active())
				return screens.attr("diploEscape")().cast<bool>();
			// The newest screen up that closes so (the Civilopedia over an advisor: back to it).
			return screens.attr("escapeTop")().cast<bool>();
		}
		catch (py::error_already_set& e)
		{
			printPythonError(e);
		}
		return false;
	}
}
