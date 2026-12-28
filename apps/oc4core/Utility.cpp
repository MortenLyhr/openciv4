#include "Utility.h"

#include "Asked.h"
#include "Starter.h"

#include "DataStream.h"
#include "GameFont.h"
#include "Net.h"
#include "OrderCheck.h"
#include "OrderRules.h"
#include "Times.h"
#include "SaveFile.h"
#include "core/FileUtil.h"
#include "render/Input.h"

#include <cstring>

#include "CvDeal.h"
#include "CvGameAI.h"
#include "CvGlobals.h"
#include "CvMap.h"
#include "CvPlot.h"
#include "CvInfos.h"
#include "CvInitCore.h"
#include "CvMessageData.h"
#include "CvPlayerAI.h"
#include "CvPopupInfo.h"
#include "CvDiploParameters.h"
#include "CvReplayInfo.h"
#include "CvGameTextMgr.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <cstdio>
#include <ctime>
#include <set>

#include <windows.h>
#include <shlobj.h>
#ifdef __EMSCRIPTEN__
#include <emscripten/em_asm.h>
#endif

namespace oc4::host
{
	std::filesystem::path documentsFolder()
	{
#ifdef _WIN32
		// (a program in a container is not told by Windows)
		if (const wchar_t* given = _wgetenv(L"OC4_DOCUMENTS"); given && *given)
			return given;
#endif
		PWSTR documents = nullptr;
		if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents)))
			return {};
		const std::filesystem::path folder = documents;
		CoTaskMemFree(documents);
		return folder;
	}

	Utility::Utility(const AssetResolver& assets, PythonHost& python, Xml& xml, std::filesystem::path logDir)
		: m_assets(assets), m_python(python), m_xml(xml), m_logDir(std::move(logDir))
	{
		if (!m_logDir.empty())
			std::filesystem::create_directories(m_logDir);
		m_text.setTagResolver(resolveTextTag);
		Asked::setText(m_text);
		m_interface.diplomacyWaiting = [this] { return m_diplomacy.active() || m_diplomacy.waiting(); };
		m_interface.diplomacyAsked = [this](CvDiploParameters* params, PlayerTypes p) {
			if (ordersHeld())
				delete params;
			else
				m_diplomacy.ask(params, p);
		};
		m_interface.sounds = &m_sounds;
		m_engine.onNewTurn = [this] {
			stamp("turn %d", GC.getGame().getGameTurn());
			if (m_watch.turnBegan())
				stopWatching();
			if (onTurnBegan)
				onTurnBegan();
		};
		m_interface.beforeRetire = [this] { stopWatching(); };
	}

	bool Utility::canWatch(const char** why)
	{
		const auto no = [&](const char* reason) {
			if (why)
				*why = reason;
			return false;
		};
		if (!GC.getGamePointer() || !m_gameActive || GC.getGame().getActivePlayer() == NO_PLAYER || m_watch.on())
			return no("");
		const CvGame& game = GC.getGame();
		if (Net::get().active() || game.isGameMultiPlayer())
			return no("Only in a single player game.");
		const CvPlayerAI& player = CvPlayerAI::getPlayerNonInl(game.getActivePlayer());
		if (game.getGameState() == GAMESTATE_OVER || !player.isAlive())
			return no("The game is over.");
		if (!player.isHuman() || !player.isTurnActive())
			return no("Only in your own turn.");
		if (m_interface.isInAdvancedStart() || m_interface.worldBuilder())
			return no("Not from here.");
		// (what the game still asks the player, a free tech or a new religion's name: nobody would answer it)
		if (m_interface.isDiploOrPopupWaiting() || m_diplomacy.active())
			return no("Answer what the game asks first.");
		return true;
	}

	bool Utility::startWatching(int turns)
	{
		if (!canWatch())
			return false;
		const PlayerTypes me = GC.getGame().getActivePlayer();
		pumpMessages(); // (the player's last orders)
		GC.getInitCore().setSlotStatus(me, SS_COMPUTER);
		CvPlayerAI::getPlayerNonInl(me).updateHuman();
		if (CvPlayerAI::getPlayerNonInl(me).isHuman()) // (a mod's game core with a mind of its own)
		{
			GC.getInitCore().setSlotStatus(me, SS_TAKEN);
			return false;
		}
		m_wonBefore = GC.getGame().getGameState() == GAMESTATE_EXTENDED;
		m_seat = me;
		m_watch.start(turns);
		m_interface.setInterfaceMode(INTERFACEMODE_SELECTION);
		m_interface.clearSelectedCities();
		m_interface.clearSelectionList();
		m_interface.setEndTurnMessage(false);
		m_interface.makeInterfaceDirty();
		return true;
	}

	void Utility::watchNewGame()
	{
		m_wonBefore = false;
		m_seat = GC.getInitCore().getActivePlayer();
		m_watch.start(0, false); // (to be watched: a turn a second at most)
		m_watch.pause(true);     // (a look round first: Resume or One Turn begins it)
	}

	void Utility::beginRefereeing(PlayerTypes as)
	{
		CvInitCore& ic = GC.getInitCore();
		const SlotClaim claim = ic.getSlotClaim(as);
		m_refereeing = true;
		m_seat = as;
		m_watch.start(0);
		Told::look(true);
		Entities::setApart(Net::hides());
		m_interface.watched = as;
		ic.setActivePlayer(as);
		ic.setSlotClaim(as, claim);
		m_interface.makeInterfaceDirty();
	}

	void Utility::endRefereeing()
	{
		setWholeMap(false);
		m_watch.stop();
		Told::look(false);
		Entities::setApart(false);
		m_interface.watched = NO_PLAYER;
		GC.getInitCore().setActivePlayer(NO_PLAYER);
		m_refereeing = false;
	}

	Utility::Hosts::Hosts(Utility& utility)
		: m_utility(utility), m_watch(utility.m_watch), m_aside(utility.m_interface.aside()), m_viewed(GC.getInitCore().getActivePlayer()), m_wholeMap(utility.m_wholeMap)
	{
		utility.m_interface.watched = m_viewed;
		utility.m_watch.stop();
		utility.m_wholeMap = false;
		Told::look(false);
		GC.getGame().updateDebugModeCache(); // (the map stays as it is drawn; only what the game core answers is a game's again)
		GC.getInitCore().setActivePlayer(NO_PLAYER);
	}

	Utility::Hosts::~Hosts()
	{
		CvInitCore& ic = GC.getInitCore();
		const SlotClaim claim = ic.getSlotClaim(m_viewed);
		ic.setActivePlayer(m_viewed);
		ic.setSlotClaim(m_viewed, claim);
		Told::look(true);
		m_utility.m_watch = m_watch;
		m_utility.m_wholeMap = m_wholeMap;
		GC.getGame().updateDebugModeCache();
		m_utility.m_interface.takeBack(m_aside);
	}

	void Utility::stopWatching()
	{
		if (!m_watch.on() || m_refereeing) // (a referee takes over nobody)
			return;
		watchLiving();
		setWholeMap(false);
		viewAs(m_seat);
		m_watch.stop();
		const PlayerTypes me = m_seat;
		CvPlayerAI& player = CvPlayerAI::getPlayerNonInl(me);
		GC.getInitCore().setSlotStatus(me, SS_TAKEN);
		player.updateHuman();
		// (in the middle of the turn: an AI whose units are done is about to end it, the player is not)
		if (player.isAlive() && player.isTurnActive())
		{
			player.setEndTurn(false);
			player.setAutoMoves(false);
			m_interface.setCycleSelectionCounter(1);
		}
		m_interface.makeInterfaceDirty();
	}

	void Utility::watchLiving()
	{
		const auto alive = [](PlayerTypes p) { return p != NO_PLAYER && CvPlayerAI::getPlayerNonInl(p).isAlive(); };
		if (!m_watch.on())
			return;
		for (int p = 0; p < GC.getMAX_CIV_PLAYERS() && !alive(GC.getGame().getActivePlayer()); ++p)
			if (alive(static_cast<PlayerTypes>(p)))
				viewAs(static_cast<PlayerTypes>(p));
		if (!alive(m_seat) && alive(GC.getGame().getActivePlayer()))
			m_seat = GC.getGame().getActivePlayer();
	}

	void Utility::watchEnd()
	{
		if (!m_watch.on())
			return;
		CvGame& game = GC.getGame();
		if (!m_wonBefore && game.getGameState() == GAMESTATE_EXTENDED)
		{
			stopWatching();
			game.setGameState(GAMESTATE_OVER);
		}
	}

	bool Utility::viewAs(PlayerTypes player)
	{
		CvGame& game = GC.getGame();
		if (!m_watch.on() || player < 0 || player >= GC.getMAX_CIV_PLAYERS() || (player != m_seat && !CvPlayerAI::getPlayerNonInl(player).isAlive()))
			return false;
		if (player == game.getActivePlayer())
			return true;
		CvInitCore& ic = GC.getInitCore();
		// (the core claims the slot for the active player: a thing of the save, so it is put back)
		const SlotClaim claim = ic.getSlotClaim(player);
		m_interface.clearSelectedCities();
		m_interface.clearSelectionList();
		game.setActivePlayer(player);
		ic.setSlotClaim(player, claim);
		m_interface.makeInterfaceDirty();
		return true;
	}

	void Utility::setWholeMap(bool on)
	{
		on = on && m_watch.on();
		if (on == m_wholeMap)
			return;
		CvGame& game = GC.getGame();
		if (on)
		{
			m_wholeMap = true;
			game.updateDebugModeCache();
			m_debugForWatch = !game.isDebugMode(); // (else on already, the cheat mode's Ctrl+Z)
			if (m_debugForWatch)
				game.toggleDebugMode();
			return;
		}
		if (m_debugForWatch && game.isDebugMode())
			game.toggleDebugMode();
		m_debugForWatch = m_wholeMap = false;
		game.updateDebugModeCache();
	}

	Utility::PlayersSlot::PlayersSlot(Utility& utility)
	{
		if (!utility.m_watch.on())
			return;
		utility.watchLiving();
		const CvInitCore& ic = GC.getInitCore();
		m_viewed = ic.getActivePlayer();
		m_status = ic.getSlotStatus(utility.m_seat);
		m_player = utility.m_seat;
		restore(m_player, SS_TAKEN);
	}

	Utility::PlayersSlot::~PlayersSlot()
	{
		if (m_player != NO_PLAYER)
			restore(m_viewed, m_status);
	}

	void Utility::PlayersSlot::restore(PlayerTypes active, SlotStatus status)
	{
		CvInitCore& ic = GC.getInitCore();
		const SlotClaim claim = ic.getSlotClaim(active);
		ic.setActivePlayer(active);
		ic.setSlotClaim(active, claim);
		ic.setSlotStatus(m_player, status);
	}

	// (as the original: Ctrl+Left/Right turn the view 45 degrees, no further than CAMERA_MIN_YAW
	// and CAMERA_MAX_YAW, -45 and 45; a second press the same way does nothing)
	void Engine::MoveBaseTurnLeft(float increment)
	{
		setBaseTurn(std::max(baseTurn - increment, std::min(GC.getDefineFLOAT("CAMERA_MIN_YAW"), float(baseTurn))));
	}

	void Engine::MoveBaseTurnRight(float increment)
	{
		setBaseTurn(std::min(baseTurn + increment, std::max(GC.getDefineFLOAT("CAMERA_MAX_YAW"), float(baseTurn))));
	}

	// (Alt+F: as seen in the running original under Wine, the line "Satellite camera enabled." or
	// "Satellite camera disabled." among the event messages at the top, for about 10 s, the game's
	// EVENT_MESSAGE_TIME; no TXT_KEY of the game's text holds it, so it is English only)
	void Engine::SetSatelliteMode(bool value)
	{
		satellite = value;
		++cameraVersion;
		if (CvDLLInterfaceIFaceBase* ui = gDLL->getInterfaceIFace(); ui && GC.getGame().getActivePlayer() != NO_PLAYER)
			ui->addMessage(GC.getGame().getActivePlayer(), true, GC.getEVENT_MESSAGE_TIME(),
				value ? L"Satellite camera enabled." : L"Satellite camera disabled.");
	}

	void Engine::setBaseTurn(float degrees)
	{
		baseTurn = degrees;
		++cameraVersion;
	}

	void Engine::setBasePitch(float degrees)
	{
		basePitch = degrees;
		++cameraVersion;
	}

	void Engine::PushFogOfWar(FogOfWarModeTypes eNewMode)
	{
		std::lock_guard lock(m_fogMutex);
		m_fogStack.push_back(eNewMode);
	}

	FogOfWarModeTypes Engine::PopFogOfWar()
	{
		std::lock_guard lock(m_fogMutex);
		if (m_fogStack.empty())
			return FOGOFWARMODE_NOVIS;
		const FogOfWarModeTypes mode = m_fogStack.back();
		m_fogStack.pop_back();
		return mode;
	}

	void Engine::setFogOfWarFromStack()
	{
		std::lock_guard lock(m_fogMutex);
		fogMode = m_fogStack.empty() ? FOGOFWARMODE_NOVIS : m_fogStack.back();
		++fogVersion;
	}

	void Engine::resetFogOfWar()
	{
		{
			std::lock_guard lock(m_fogMutex);
			m_fogStack.clear();
		}
		setFogOfWarFromStack();
	}

	void Engine::toggleGlobeview() { setGlobeviewUp(!globeUp); }

	void Engine::setGlobeviewUp(bool up)
	{
		globeUp = up;
		++globeVersion;
		// (the whole interface again: its buttons are the globe's, or the map's)
		if (CvDLLInterfaceIFaceBase* ui = gDLL->getInterfaceIFace())
			for (int bit = 0; bit < NUM_INTERFACE_DIRTY_BITS; ++bit)
				ui->setDirty(static_cast<InterfaceDirtyBits>(bit), true);
	}

	void Engine::addLandmark(CvPlot* plot, const wchar* caption)
	{
		if (plot)
			addSign({ plot->getX(), plot->getY(), -1, caption ? caption : L"", false });
	}

	void Utility::Do3DSound(int iScriptId, NiPoint3 vPosition)
	{
		std::optional<Sounds::Place> place;
		if (Interface::soundPlace(vPosition, place))
			m_sounds.play(AudioScripts::Script3D, iScriptId, place);
	}

	CvDLLUtilityIFaceBase& engineMemoryAfterShutdown()
	{
		static EngineMemory* const memory = new EngineMemory; // outlives the game core's DLL_PROCESS_DETACH
		return *memory;
	}

	void Utility::setModFolder(const std::string& folder)
	{
		m_modFolder = folder;
		// Its last part. The folder ends in '\' on every system ("Mods\Name\", or a full path and '\'),
		// which only Windows' std::filesystem takes for a separator: elsewhere it gave "Mods".
		const std::string name = folder.substr(0, folder.find_last_not_of("/\\") + 1);
		m_modName = name.substr(name.find_last_of("/\\") + 1);
	}

	void Engine::TriggerEffect(int iEffect, NiPoint3 pt3Point, float rotation)
	{
		if (iEffect < 0)
			return;
		// (the point as CvMap::plotXToPointX makes it: the map's centre at 0)
		float width = 0, height = 0;
		GetLandscapeGameDimensions(width, height);
		const float size = float(GC.getPLOT_SIZE());
		if (size <= 0)
			return;
		const float px = (pt3Point.x + width / 2) / size, py = (pt3Point.y + height / 2) / size;
		std::lock_guard lock(marksMutex);
		if (effects.size() < 64) // (none drawing: no more kept)
			effects.push_back({ iEffect, int(std::floor(px)), int(std::floor(py)), px - std::floor(px), py - std::floor(py), rotation });
	}

	void Engine::GetLandscapeDimensions(float& fWidth, float& fHeight) { GetLandscapeGameDimensions(fWidth, fHeight); }

	void Engine::GetLandscapeGameDimensions(float& fWidth, float& fHeight)
	{
		CvMap& map = GC.getMap();
		const float size = float(GC.getPLOT_SIZE());
		fWidth = float(map.getGridWidth()) * size;
		fHeight = float(map.getGridHeight()) * size;
	}

	void Utility::chooseGlobeLayer(bool layer, int index)
	{
		Engine& e = engine();
		if (layer)
		{
			std::vector<CvGlobeLayerData> layers;
			GC.getGame().getGlobeLayers(layers);
			int current = e.globeLayer;
			if (current < 0)
				for (size_t i = 0; i < layers.size(); ++i)
					if ((e.resourceLayer && layers[i].m_eType == GLOBE_LAYER_RESOURCE) || (e.unitLayer && layers[i].m_eType == GLOBE_LAYER_UNIT))
						current = int(i);
			const int chosen = index == current ? -1 : index;
			e.globeLayer = chosen;
			e.globeOption = 0;
			const GlobeLayerTypes type = chosen >= 0 && size_t(chosen) < layers.size() ? layers[size_t(chosen)].m_eType : GLOBE_LAYER_STRATEGY;
			e.resourceLayer = type == GLOBE_LAYER_RESOURCE;
			e.unitLayer = type == GLOBE_LAYER_UNIT;
			if (e.unitLayer)
				e.globeOption = e.unitOption.load();
		}
		else
		{
			e.globeOption = index;
			if (e.unitLayer)
				e.unitOption = index;
		}
		++e.globeVersion;
		if (CvDLLInterfaceIFaceBase* ui = gDLL->getInterfaceIFace())
		{
			ui->setDirty(GlobeInfo_DIRTY_BIT, true);
			ui->setDirty(GlobeLayer_DIRTY_BIT, true);
		}
	}

	// The players' orders in a multiplayer game: a command each, in the host's frames (Net), run
	// by every game alike; in a game of one, at once.
	namespace
	{
		struct CommandWriter
		{
			Net::Bytes b;
			CommandWriter(Command kind, int player)
			{
				b.push_back(std::byte(kind));
				i32(player);
			}
			void i32(int v)
			{
				for (int i = 0; i < 4; ++i)
					b.push_back(std::byte((unsigned(v) >> (8 * i)) & 0xFF));
			}
			void trades(const CLinkList<TradeData>* list)
			{
				int n = 0;
				for (CLLNode<TradeData>* t = list ? list->head() : nullptr; t; t = list->next(t))
					++n;
				i32(n);
				for (CLLNode<TradeData>* t = list ? list->head() : nullptr; t; t = list->next(t))
				{
					i32(t->m_data.m_eItemType);
					i32(t->m_data.m_iData);
					i32(t->m_data.m_bOffering ? 1 : 0);
					i32(t->m_data.m_bHidden ? 1 : 0);
				}
			}
		};

		struct CommandReader
		{
			const Net::Bytes& b;
			size_t at = 1;
			int i32()
			{
				unsigned v = 0;
				for (int i = 0; i < 4 && at < b.size(); ++i, ++at)
					v |= unsigned(b[at]) << (8 * i);
				return int(v);
			}
			void trades(CLinkList<TradeData>& list)
			{
				const int n = i32();
				for (int i = 0; i < n && at < b.size(); ++i)
				{
					TradeData t;
					t.m_eItemType = TradeableItems(i32());
					t.m_iData = i32();
					t.m_bOffering = i32() != 0;
					t.m_bHidden = i32() != 0;
					list.insertAtEnd(t);
				}
			}
		};

		// (in a multiplayer game every message goes to the host, as the original engine sends them:
		// one the game core sends while a frame runs is this game's player's too, an auto move,
		// the end of the turn, which the other games do not send)
		bool networked() { return Net::get().active(); }
	}

	void Utility::sendDiploEvent(PlayerTypes eWhoTradingWith, DiploEventTypes eDiploEvent, int iData1, int iData2)
	{
		const PlayerTypes active = GC.getGame().getActivePlayer();
		if (active == NO_PLAYER || ordersHeld())
			return;
		if (networked())
		{
			CommandWriter w(Command::DiploEvent, active);
			for (const int v : { int(eWhoTradingWith), int(eDiploEvent), iData1, iData2 })
				w.i32(v);
			Net::get().submit(std::move(w.b));
			return;
		}
		// (the leader's event, about the player: CvPlayer::handleDiploEvent keeps the leader's memory of
		// "ePlayer", and it is the leader who is told what to research)
		if (eWhoTradingWith >= 0 && eWhoTradingWith < GC.getMAX_PLAYERS() && eWhoTradingWith != active)
			CvPlayerAI::getPlayerNonInl(eWhoTradingWith).handleDiploEvent(eDiploEvent, active, iData1, iData2);
	}

	void Utility::sendImplementDealMessage(PlayerTypes eOtherWho, CLinkList<TradeData>* pOurList, CLinkList<TradeData>* pTheirList)
	{
		const PlayerTypes active = GC.getGame().getActivePlayer();
		if (active == NO_PLAYER || ordersHeld())
			return;
		if (networked())
		{
			CommandWriter w(Command::Deal, active);
			w.i32(eOtherWho);
			w.trades(pOurList);
			w.trades(pTheirList);
			Net::get().submit(std::move(w.b));
			return;
		}
		GC.getGame().implementDeal(active, eOtherWho, pOurList, pTheirList);
	}

	void Utility::sendKillDeal(int iDealID, bool)
	{
		if (ordersHeld())
			return;
		if (networked())
		{
			CommandWriter w(Command::KillDeal, GC.getGame().getActivePlayer());
			w.i32(iDealID);
			Net::get().submit(std::move(w.b));
			return;
		}
		if (CvDeal* deal = GC.getGame().getDeal(iDealID))
			deal->kill();
	}

	void Utility::sendMessageData(CvMessageData* pData)
	{
		if (!pData)
			return;
		if (ordersHeld())
		{
			delete pData;
			return;
		}
		if (networked())
		{
			if (pData->getType() == GAMEMESSAGE_TURN_COMPLETE)
				stamp("ends turn %d", GC.getGame().getGameTurn());
			CommandWriter w(Command::Message, GC.getGame().getActivePlayer());
			w.i32(pData->getType());
			MemoryStream stream;
			pData->PutInBuffer(&stream);
			w.b.insert(w.b.end(), stream.data().begin(), stream.data().end());
			delete pData;
			Net::get().submit(std::move(w.b));
			return;
		}
		m_messages.push_back(pData);
	}

	// The language of the texts (CyGame.setCurrentLanguage: the options' list, or a script). As in
	// the original the texts change at once: the game core reads them again and forgets the names
	// its infos keep. Before the texts are first read (the profile's, at the start) it is only kept.
	void Utility::setCurrentLanguage(int iNewLanguage)
	{
#ifdef __EMSCRIPTEN__
		// (the page around the game speaks it too, start.js)
		MAIN_THREAD_EM_ASM({ if (typeof localStorage !== 'undefined') localStorage.setItem('oc4Language', $0); }, iNewLanguage);
#endif
		if (iNewLanguage == m_language)
			return;
		m_language = iNewLanguage;
		if (m_text.size() == 0)
			return;
		GAMETEXT.Reset();
		GC.infosReset();
		m_interface.makeInterfaceDirty();
	}

	char* Utility::md5String(char* szString)
	{
		m_md5 = szString ? md5Hex(szString, std::strlen(szString)) : std::string();
		return m_md5.data();
	}

	void Utility::sendPlayerInfo(PlayerTypes)
	{
		// (CvDLLButtonPopup has set the leader and civ names, password and email in the init core;
		// the names show on the scoreboard, the city bars and the help texts)
		m_interface.makeInterfaceDirty();
	}

	void Utility::sendGameInfo(const CvWString& szGameName, const CvWString& szAdminPassword)
	{
		GC.getInitCore().setGameName(szGameName);
		GC.getInitCore().setAdminPassword(szAdminPassword, false); // (hashed already, or empty for none)
	}

	void Utility::sendMakeAI(PlayerTypes ePlayer)
	{
		CommandWriter w(Command::MakeAI, ePlayer);
		Net::get().submit(std::move(w.b));
	}

	namespace
	{
		Trades tradesOf(const CLinkList<TradeData>& list)
		{
			Trades all;
			for (CLLNode<TradeData>* t = list.head(); t; t = list.next(t))
				all.push_back({ int(t->m_data.m_eItemType), t->m_data.m_iData });
			return all;
		}
		// (another player, alive, played by the AI: whom a player talks and deals with)
		bool isLeader(int who, int player)
		{
			if (who < 0 || who >= GC.getMAX_CIV_PLAYERS() || who == player)
				return false;
			const CvPlayerAI& p = CvPlayerAI::getPlayerNonInl(PlayerTypes(who));
			return p.isAlive() && !p.isHuman() && !p.isBarbarian();
		}
		Ask askOf(int event)
		{
			switch (event)
			{
			case DIPLOEVENT_GIVE_HELP: case DIPLOEVENT_REFUSED_HELP: return Ask::Help;
			case DIPLOEVENT_ACCEPT_DEMAND: case DIPLOEVENT_REJECTED_DEMAND: return Ask::Tribute;
			case DIPLOEVENT_CONVERT: case DIPLOEVENT_NO_CONVERT: return Ask::Religion;
			case DIPLOEVENT_REVOLUTION: case DIPLOEVENT_NO_REVOLUTION: return Ask::Civic;
			case DIPLOEVENT_JOIN_WAR: case DIPLOEVENT_NO_JOIN_WAR: return Ask::JoinWar;
			case DIPLOEVENT_STOP_TRADING: case DIPLOEVENT_NO_STOP_TRADING: return Ask::StopTrading;
			default: return Ask::Other;
			}
		}
		int i32At(const std::vector<std::byte>& b, size_t at)
		{
			unsigned v = 0;
			for (size_t i = 0; i < 4 && at + i < b.size(); ++i)
				v |= unsigned(b[at + i]) << (8 * i);
			return int(v);
		}
	}

	void Utility::noteTalk(const CvDiploParameters* talk, PlayerTypes player)
	{
		if (talk && player != NO_PLAYER)
			owed().asked(talkOf(talk, player));
	}

	Owed::Talk Utility::talkOf(const CvDiploParameters* talk, PlayerTypes player)
	{
		static const std::pair<const char*, Ask> kinds[] = { { "AI_DIPLOCOMMENT_ASK_FOR_HELP", Ask::Help }, { "AI_DIPLOCOMMENT_DEMAND_TRIBUTE", Ask::Tribute },
			{ "AI_DIPLOCOMMENT_RELIGION_PRESSURE", Ask::Religion }, { "AI_DIPLOCOMMENT_CIVIC_PRESSURE", Ask::Civic }, { "AI_DIPLOCOMMENT_JOIN_WAR", Ask::JoinWar },
			{ "AI_DIPLOCOMMENT_STOP_TRADING", Ask::StopTrading } };
		Owed::Talk t{ int(talk->getWhoTalkingTo()), int(player), Ask::Other, talk->getData(), tradesOf(talk->getOurOfferList()), tradesOf(talk->getTheirOfferList()) };
		MemoryStream whole;
		talk->write(whole);
		t.whole.assign(reinterpret_cast<const char*>(whole.data().data()), whole.data().size());
		for (const auto& [name, ask] : kinds)
			if (const int comment = GC.getInfoTypeForString(name, true); comment >= 0 && comment == int(talk->getDiploComment()))
				t.ask = ask;
		if (t.ask != Ask::JoinWar && t.ask != Ask::StopTrading)
			t.data = -1;
		return t;
	}

	void notePopup(const CvPopupInfo* popup, int player)
	{
		// (one for "the player at this game" is no game's to count: each has another)
		if (!popup || player < 0)
			return;
		if (popup->getButtonPopupType() == BUTTONPOPUP_CHOOSETECH && !owed().inOrder)
			owed().freeTechs(int(player), popup->getData1());
		else if (popup->getButtonPopupType() == BUTTONPOPUP_FOUND_RELIGION)
			owed().religion(int(player), popup->getData1());
	}

	// The popups and talks of a player that a multiplayer game hands on (GameSession::makeSave):
	// this game's own, but those an order answers as the count of them stands (Owed), which is the
	// same in every game. "made" are new and the caller's to delete.
	void Utility::owedLists(int p, CvPopupQueue& popups, CvDiploQueue& talks, std::vector<CvPopupInfo*>& madePopups, std::vector<CvDiploParameters*>& madeTalks)
	{
		const CvPlayerAI& player = CvPlayerAI::getPlayerNonInl(PlayerTypes(p));
		const Owed& o = owed();
		for (CvPopupInfo* popup : player.getPopups())
			if (popup && !(popup->getButtonPopupType() == BUTTONPOPUP_CHOOSETECH && popup->getData1() > 0) && popup->getButtonPopupType() != BUTTONPOPUP_FOUND_RELIGION)
				popups.push_back(popup);
		if (o.freeTechs(p) > 0)
			madePopups.push_back(new CvPopupInfo(BUTTONPOPUP_CHOOSETECH, o.freeTechs(p)));
		for (const Trade& r : o.religions())
			if (r.item == p)
				madePopups.push_back(new CvPopupInfo(BUTTONPOPUP_FOUND_RELIGION, r.data));
		for (CvDiploParameters* talk : player.getDiplomacy())
			if (talk && !Owed::counts(talkOf(talk, PlayerTypes(p))))
				talks.push_back(talk);
		for (const Owed::Talk& t : o.talks())
			if (t.player == p && !t.whole.empty())
			{
				const std::byte* bytes = reinterpret_cast<const std::byte*>(t.whole.data());
				MemoryStream whole(std::vector<std::byte>(bytes, bytes + t.whole.size()));
				CvDiploParameters* talk = new CvDiploParameters(NO_PLAYER);
				talk->read(whole);
				madeTalks.push_back(talk);
			}
		popups.insert(popups.end(), madePopups.begin(), madePopups.end());
		talks.insert(talks.end(), madeTalks.begin(), madeTalks.end());
	}

	void Utility::noteOwed()
	{
		owed().clear();
		for (int p = 0; p < GC.getMAX_CIV_PLAYERS(); ++p)
		{
			const CvPlayerAI& player = CvPlayerAI::getPlayerNonInl(PlayerTypes(p));
			for (const CvPopupInfo* popup : player.getPopups())
				notePopup(popup, p);
			for (const CvDiploParameters* talk : player.getDiplomacy())
				noteTalk(talk, PlayerTypes(p));
		}
	}

	namespace
	{
		// Members the game core's library on Windows does not export to the engine, for ruled(): the same members, asked
		// through the game core's Python (PythonHost::askCore), or read as the standard game core lays them out, the only
		// one ruled() runs with (OrderLimits::knownMessages).
		bool isVassal(TeamTypes team, TeamTypes master) { return PythonHost::askCore("core_isVassal", { int(team), int(master) }, 0) != 0; }
		TeamTypes secretaryGeneral(VoteSourceTypes source) { return TeamTypes(PythonHost::askCore("core_getSecretaryGeneral", { int(source) }, long(NO_TEAM))); }

		// (CvGame::getVoteSelection: FFreeListTrashArray::getAt, which calls VoteSelectionData::getID, not exported either;
		// the struct's own iId is what that answers)
		const VoteSelectionData* voteSelection(int id)
		{
			using Votes = FFreeListTrashArray<VoteSelectionData>;
			struct Game : CvGame
			{
				static const Votes& votes(const CvGame& game) { return game.*&Game::m_voteSelections; }
			};
			struct Array : Votes
			{
				static const VoteSelectionData* at(const Votes& votes, int index) { return (votes.*&Array::m_pArray)[index].pData; }
				static bool has(const Votes& votes) { return votes.*&Array::m_pArray != nullptr; }
			};
			const Votes& votes = Game::votes(GC.getGame());
			if (id == FFreeList::INVALID_INDEX || !Array::has(votes))
				return nullptr;
			const int index = id & FLTA_INDEX_MASK;
			if (index > votes.getLastIndex())
				return nullptr;
			const VoteSelectionData* v = Array::at(votes, index);
			return v && ((id & FLTA_ID_MASK) == 0 || v->iId == id) ? v : nullptr;
		}
	}

	// What the game's state says of an order whose numbers are sound (OrderRules.h). Run as the order
	// is, in every game alike: what an order uses up is used up here.
	std::string_view Utility::ruled(const std::vector<std::byte>& command)
	{
		// (a mod's game core may number its messages and events otherwise: OrderLimits::knownMessages)
		if (!m_orderLimits.knownMessages || command.size() < 9)
			return {};
		const int player = i32At(command, 1);
		if (player < 0 || player >= GC.getMAX_CIV_PLAYERS())
			return {};
		const CvPlayerAI& me = CvPlayerAI::getPlayerNonInl(PlayerTypes(player));
		Owed& o = owed();
		switch (Command(uint8_t(command[0])))
		{
		case Command::Message:
			// ([kind][seat][message][player] and then the message's own, CvMessageData.cpp's PutInBuffer)
			switch (i32At(command, 5))
			{
			case GAMEMESSAGE_RESEARCH:
			{
				const int free = i32At(command, 13), tech = i32At(command, 18);
				const std::string_view why = researchProblem({ free, o.freeTech(player), free > 0 && me.canResearch(TechTypes(tech)) });
				if (why.empty() && free > 0)
					o.tookFreeTech(player);
				return why;
			}
			case GAMEMESSAGE_CHANGE_WAR:
			{
				const TeamTypes other = TeamTypes(i32At(command, 13));
				const bool war = command.size() > 17 && command[17] != std::byte(0);
				if (other < 0 || other >= GC.getMAX_TEAMS() || other == me.getTeam())
					return "no such team";
				// (a war that is on already is declared again by a second popup's yes: CvTeam::declareWar does nothing then)
				return warProblem({ war, CvTeamAI::getTeamNonInl(me.getTeam()).canDeclareWar(other) || CvTeamAI::getTeamNonInl(me.getTeam()).isAtWar(other), isVassal(other, me.getTeam()) });
			}
			case GAMEMESSAGE_CHANGE_VASSAL:
				return "a vassal is made in a talk"; // (no screen sends this: CvTeam::setVassal asks nobody)
			case GAMEMESSAGE_FOUND_RELIGION:
			{
				const int slot = i32At(command, 17);
				if (!o.hasReligion(player, slot))
					return "no religion to found";
				o.tookReligion(player, slot);
				return {};
			}
			case GAMEMESSAGE_CHOOSE_ELECTION:
			{
				// (the choice is the one's who leads the council, of what it was given to choose from)
				const int choice = i32At(command, 13);
				const VoteSelectionData* votes = voteSelection(i32At(command, 17));
				if (!votes || choice < 0 || choice >= int(votes->aVoteOptions.size()))
					return "no such choice";
				return secretaryGeneral(votes->eVoteSource) == me.getTeam() ? std::string_view() : "not the player's to choose";
			}
			default:
				return {};
			}
		case Command::DiploEvent:
		{
			const int who = i32At(command, 5), event = i32At(command, 9), d1 = i32At(command, 13);
			TalkFacts f;
			f.leader = isLeader(who, player);
			const Ask ask = askOf(event);
			const int data = ask == Ask::JoinWar || ask == Ask::StopTrading ? d1 : -1;
			if (f.leader)
			{
				const TeamTypes theirs = CvPlayerAI::getPlayerNonInl(PlayerTypes(who)).getTeam();
				f.asked = ask != Ask::Other && o.wasAsked(who, player, ask, data);
				f.ownSide = theirs == me.getTeam() || isVassal(theirs, me.getTeam());
				f.war = event != DIPLOEVENT_JOIN_WAR || (d1 >= 0 && d1 < GC.getMAX_TEAMS() && (CvTeamAI::getTeamNonInl(me.getTeam()).canDeclareWar(TeamTypes(d1)) || CvTeamAI::getTeamNonInl(me.getTeam()).isAtWar(TeamTypes(d1))));
			}
			static const TalkEvents events{ DIPLOEVENT_GIVE_HELP, DIPLOEVENT_ACCEPT_DEMAND, DIPLOEVENT_CONVERT, DIPLOEVENT_REVOLUTION, DIPLOEVENT_JOIN_WAR, DIPLOEVENT_STOP_TRADING,
				DIPLOEVENT_RESEARCH_TECH, DIPLOEVENT_TARGET_CITY };
			const std::string_view why = talkProblem(event, events, f);
			// (answered, yes or no: asked no longer)
			if (why.empty() && ask != Ask::Other)
				o.tookAsked(who, player, ask, data);
			return why;
		}
		case Command::Deal:
		{
			CommandReader r{ command };
			r.i32();
			const int other = r.i32();
			CLinkList<TradeData> ours, theirs;
			r.trades(ours);
			r.trades(theirs);
			DealFacts f;
			f.leader = isLeader(other, player);
			const Trades gives = tradesOf(ours), gets = tradesOf(theirs);
			if (f.leader)
			{
				for (CLLNode<TradeData>* t = ours.head(); t && f.theirs; t = ours.next(t))
					if (!(f.theirs = me.canTradeItem(PlayerTypes(other), t->m_data)))
						std::printf("  multiplayer: player %d cannot give player %d item %d (%d)\n", player, other, int(t->m_data.m_eItemType), t->m_data.m_iData);
				for (CLLNode<TradeData>* t = theirs.head(); t && f.theirs; t = theirs.next(t))
					if (!(f.theirs = CvPlayerAI::getPlayerNonInl(PlayerTypes(other)).canTradeItem(PlayerTypes(player), t->m_data)))
						std::printf("  multiplayer: player %d cannot give player %d item %d (%d)\n", other, player, int(t->m_data.m_eItemType), t->m_data.m_iData);
			}
			if (f.leader && f.theirs)
			{
				f.offered = o.wasOffered(other, player, gives, gets);
				// (as the talk asks the leader, Diplomacy::offerDeal: "theirs" is what the player gives)
				f.accepts = !f.offered && CvPlayerAI::getPlayerNonInl(PlayerTypes(other)).AI_considerOffer(PlayerTypes(player), &ours, &theirs, 1);
			}
			const std::string_view why = dealProblem(f);
			if (why.empty() && f.offered)
				o.tookOffered(other, player, gives, gets);
			return why;
		}
		default:
			return {};
		}
	}

	void Utility::runCommand(const std::vector<std::byte>& command)
	{
		// (every game checks alike, so one left out is left out of all of them)
		if (const std::string_view why = OrderCheck::problem(command, OrderCheck::seatOf(command), m_orderLimits); !why.empty())
		{
			std::printf("  multiplayer: an order left out (kind %d, player %d): %.*s\n", int(command.empty() ? 0 : uint8_t(command[0])),
				OrderCheck::seatOf(command), int(why.size()), why.data());
			return;
		}
		if (const std::string_view why = ruled(command); !why.empty())
		{
			std::printf("  multiplayer: an order left out (kind %d, player %d): %.*s\n", int(uint8_t(command[0])), OrderCheck::seatOf(command), int(why.size()), why.data());
			return;
		}
		CommandReader r{ command };
		const PlayerTypes player = PlayerTypes(r.i32());
		switch (Command(uint8_t(command[0])))
		{
		case Command::Message:
			if (CvMessageData* m = CvMessageData::createMessage(GameMessageTypes(r.i32())))
			{
				MemoryStream stream(std::vector<std::byte>(command.begin() + ptrdiff_t(r.at), command.end()));
				m->SetFromBuffer(&stream);
				owed().inOrder = true;
				m->Execute();
				owed().inOrder = false;
				delete m;
			}
			break;
		case Command::DiploEvent:
		{
			// (the leader's event, about the player who sends it: as sendDiploEvent)
			const int who = r.i32(), event = r.i32(), d1 = r.i32(), d2 = r.i32();
			if (player >= 0 && player < GC.getMAX_PLAYERS() && who >= 0 && who < GC.getMAX_PLAYERS() && who != player)
				CvPlayerAI::getPlayerNonInl(PlayerTypes(who)).handleDiploEvent(DiploEventTypes(event), player, d1, d2);
			break;
		}
		case Command::Deal:
		{
			const PlayerTypes other = PlayerTypes(r.i32());
			CLinkList<TradeData> ours, theirs;
			r.trades(ours);
			r.trades(theirs);
			// (a referee does not take a player's word for it that the other side agreed)
			if (Told::referee() && !Asked::agreed(player, other, ours, theirs))
				std::printf("  multiplayer: a deal of player %d with player %d left out: it was not agreed\n", int(player), int(other));
			else if (player >= 0 && player < GC.getMAX_PLAYERS())
				GC.getGame().implementDeal(player, other, &ours, &theirs);
			break;
		}
		case Command::KillDeal:
			// (one of the player's own)
			if (CvDeal* deal = GC.getGame().getDeal(r.i32()); deal && (deal->getFirstPlayer() == player || deal->getSecondPlayer() == player))
				deal->kill();
			break;
		case Command::PlayerOption:
		{
			const int option = r.i32(), value = r.i32();
			if (player >= 0 && player < GC.getMAX_PLAYERS())
				CvPlayerAI::getPlayerNonInl(player).setOption(PlayerOptionTypes(option), value != 0);
			break;
		}
		case Command::MakeAI:
			if (player >= 0 && player < GC.getMAX_CIV_PLAYERS() && player != GC.getGame().getActivePlayer())
			{
				GC.getInitCore().setSlotStatus(player, SS_COMPUTER);
				CvPlayerAI::getPlayerNonInl(player).updateHuman();
			}
			break;
		}
	}

	void Utility::endGame()
	{
		dropMessages();
		m_watch.stop();
		m_wholeMap = m_debugForWatch = false;
		m_diplomacy.end();
		m_interface.endGame();
		m_engine.endGame();
		m_gameActive = m_gameInitializing = false;
		m_shift = m_ctrl = m_alt = false;
	}

	void Utility::dropMessages()
	{
		for (CvMessageData* m : std::exchange(m_messages, {}))
			delete m;
	}

	void Utility::pumpMessages()
	{
		std::vector<CvMessageData*> batch;
		batch.swap(m_messages);
		for (CvMessageData* m : batch)
		{
			m->Execute();
			delete m;
		}
	}

	void Utility::sendPlayerOption(PlayerOptionTypes eOption, bool bValue)
	{
		if (Told::looking())
			return;
		setProfilePlayerOption(eOption, bValue); // (the player's choice, kept in the profile: oc4options saves it)
		const PlayerTypes active = GC.getInitCore().getActivePlayer();
		if (active == NO_PLAYER)
			return;
		// (in a multiplayer game every game learns each player's options from that player,
		// whenever the game core sends them: in a frame too, where it is this game's own)
		if (Net::get().active())
		{
			CommandWriter w(Command::PlayerOption, active);
			w.i32(eOption);
			w.i32(bValue ? 1 : 0);
			Net::get().submit(std::move(w.b));
			return;
		}
		CvPlayerAI::getPlayerNonInl(active).setOption(eOption, bValue);
	}

	bool Utility::altKey()
	{
		return m_alt || render::heldModifiers().alt;
	}

	bool Utility::shiftKey()
	{
		return m_shift || render::heldModifiers().shift;
	}

	bool Utility::ctrlKey()
	{
		return m_ctrl || render::heldModifiers().ctrl;
	}

	bool Utility::getPlayerOption(PlayerOptionTypes ePlayerOption)
	{
		if (const int state = profilePlayerOptionState(ePlayerOption))
			return state == 2;
		return ePlayerOption >= 0 && ePlayerOption < GC.getNumPlayerOptionInfos() && GC.getPlayerOptionInfo(ePlayerOption).getDefault();
	}

	bool Utility::getGraphicOption(GraphicOptionTypes eGraphicOption)
	{
		if (eGraphicOption >= 0 && size_t(eGraphicOption) < m_graphicOptions.size())
			if (const int8_t o = m_graphicOptions[size_t(eGraphicOption)])
				return o == 2;
		return eGraphicOption >= 0 && eGraphicOption < GC.getNumGraphicOptions() && GC.getGraphicOptionInfo(eGraphicOption).getDefault();
	}


	CvWString Utility::getText(CvWString szIDTag, ...)
	{
		va_list args;
		va_start(args, szIDTag);
		CvWString out(m_text.get(szIDTag, args));
		va_end(args);
		return out;
	}

	CvWString Utility::getObjectText(CvWString szIDTag, uint uiForm, bool)
	{
		return CvWString(m_text.form(szIDTag, uiForm)); // (a grammatical form: "Warrior:Warriors")
	}

	void Utility::addText(const TCHAR* szIDTag, const wchar* szString, const wchar* szGender, const wchar* szPlural)
	{
		if (szIDTag && *szIDTag)
			m_text.add(szIDTag, szString, szGender, szPlural);
	}

	uint Utility::getNumForms(CvWString szIDTag) { return uint(m_text.forms(szIDTag)); }

	namespace
	{
		// A wildcard pattern ('*' any run, '?' one character) against a key; '*' crosses folders
		// only when deep is.
		bool wildcard(std::string_view p, std::string_view s, bool deep)
		{
			if (p.empty())
				return s.empty();
			if (p.front() == '*')
			{
				for (size_t i = 0; i <= s.size(); ++i)
				{
					if (wildcard(p.substr(1), s.substr(i), deep))
						return true;
					if (i < s.size() && s[i] == '/' && !deep)
						return false;
				}
				return false;
			}
			if (s.empty() || (p.front() != '?' && p.front() != s.front()))
				return false;
			return wildcard(p.substr(1), s.substr(1), deep);
		}
	}

	void Utility::enumerateFiles(std::vector<CvString>& files, const char* szPattern)
	{
		// "xml\\text\\*.xml" -> every matching asset key across all layers (a file in a higher layer
		// replaces the same name below it), lowest layer first: the DLL adds the texts in this order
		// and the last text of a key stays, so BtS's override the base game's and a mod's both.
		// ('*' does not cross folders, but under modules\: a mod's modules are folders of folders,
		// AND2's civilization packs keep their texts three deep; "modules\\*_CIV4GameText*.xml")
		const std::string pattern = makeAssetKey(szPattern ? szPattern : "");
		const size_t star = pattern.find_first_of("*?");
		const std::string prefix = pattern.substr(0, star);
		const size_t dot = pattern.rfind('.');
		const std::string ext = dot == std::string::npos || pattern.find_first_of("*?", dot) != std::string::npos ? std::string() : pattern.substr(dot);
		const bool deep = prefix.starts_with("modules/");
		std::set<std::string> seen;
		for (const auto& loc : m_assets.listByLayer(ext))
		{
			const std::string& k = loc.key;
			if (!k.starts_with(prefix) || !wildcard(pattern, k, deep))
				continue;
			if (seen.insert(k).second)
				files.push_back(CvString(k));
		}
	}

	bool Utility::isDescFileName(const char* szFileName)
	{
		const std::string f = toLowerAscii(szFileName ? szFileName : "");
		return f.ends_with(".civbeyondswordwbsave") || f.ends_with(".civwarlordswbsave") || f.ends_with(".civ4worldbuildersave");
	}

	void Utility::logMsg(const TCHAR* pLogFileName, const TCHAR* pBuf, bool bWriteToConsole, bool bTimeStamp)
	{
		if (bWriteToConsole)
			std::fputs(pBuf ? pBuf : "", stdout);
		if (m_logDir.empty()) // like LoggingEnabled = 0 in the original ini
			return;
		const std::string name = pLogFileName && *pLogFileName ? pLogFileName : "oc4core.log";
		auto& out = m_logs[name];
		if (!out.is_open())
			out.open(m_logDir / name, std::ios::out | std::ios::trunc);
		if (bTimeStamp)
		{
			const std::time_t t = std::time(nullptr);
			char stamp[32];
			std::strftime(stamp, sizeof stamp, "[%H:%M:%S] ", std::localtime(&t));
			out << stamp;
		}
		out << (pBuf ? pBuf : "");
		if (pBuf && !std::string_view(pBuf).ends_with('\n'))
			out << '\n';
		out.flush();
	}

	void Utility::logRaw(const std::string& fileName, std::string_view text)
	{
		if (m_logDir.empty())
			return;
		auto& out = m_logs[fileName];
		if (!out.is_open())
			out.open(m_logDir / fileName, std::ios::out | std::ios::trunc | std::ios::binary);
		out.write(text.data(), std::streamsize(text.size()));
		out.flush();
	}

	void Utility::messageControlLog(char* s) { logMsg("MessageControl.log", s, false, true); }

	void Utility::NiTextOut(const TCHAR* szText) { logMsg("NiTextOut.log", szText, false, true); }

	void Utility::MessageBox(const TCHAR* szText, const TCHAR* szCaption)
	{
		std::fprintf(stderr, "[oc4core] %s: %s\n", szCaption ? szCaption : "Message", szText ? szText : "");
	}

	namespace
	{
		constexpr const wchar_t* kReplayExtension = L".CivBeyondSwordReplay";
	}

	void Engine::SaveReplay(PlayerTypes ePlayer)
	{
		if (replays.empty())
			return;
		try
		{
			CvReplayInfo info;
			info.createInfo(ePlayer);
			MemoryStream data;
			info.write(data);

			// Named as the original names them (seen in its Replays folder: crossover_BC-4000_2):
			// the leader's name, the game's date as saves give it, and how many replays the folder
			// had before (_0, _1, _2 in the order they were written).
			CvGame& game = GC.getGameINLINE();
			CvWString date;
			CvGameTextMgr::GetInstance().setYearStr(date, game.getGameTurn(), true, game.getCalendar(), GC.getDefineINT("START_YEAR"), game.getGameSpeedType());
			std::error_code ec;
			std::filesystem::create_directories(replays, ec);
			int count = 0;
			for (const auto& e : std::filesystem::directory_iterator(replays, ec))
				if (e.path().extension() == kReplayExtension)
					++count;
			std::string stem = gameText(info.getLeaderName().c_str()) + "_" + gameText(date.c_str());
			for (char& c : stem)
				if (c && std::strchr("\\/:*?\"<>|", c))
					c = '_';
			std::filesystem::path file;
			for (int n = count;; ++n)
				if (file = replays / std::filesystem::path(std::u8string(stem.begin(), stem.end()) + u8"_" + std::u8string(reinterpret_cast<const char8_t*>(std::to_string(n).c_str())) + u8".CivBeyondSwordReplay");
					!std::filesystem::exists(file, ec))
					break;
			std::ofstream out(file, std::ios::binary | std::ios::trunc);
			out.write(reinterpret_cast<const char*>(data.data().data()), std::streamsize(data.data().size()));
			std::printf("  replay saved %s\n", utf8Path(file).c_str());
		}
		catch (const std::exception& e)
		{
			std::printf("  saving the replay failed: %s\n", e.what());
		}
	}

	int Utility::loadReplays(std::vector<CvReplayInfo*>& listReplays)
	{
		std::error_code ec;
		std::vector<std::filesystem::path> files;
		for (const auto& e : std::filesystem::directory_iterator(m_engine.replays, ec))
			if (e.path().extension() == kReplayExtension)
				files.push_back(e.path());
		std::sort(files.begin(), files.end());
		for (std::filesystem::path file : files)
		{
			MemoryStream data(readWholeFile(file));
			// (the list's owner, CvHallOfFameInfo, deletes them with the game core's operator
			// delete, which frees through newMem's malloc)
			CvReplayInfo* info = new (std::malloc(sizeof(CvReplayInfo))) CvReplayInfo();
			bool ok = false;
			try
			{
				ok = info->read(data);
			}
			catch (...)
			{
			}
			// Only the games of the mod played now (none: the game itself), as the original lists
			// them: seen in Wine, the plain game's Hall of Fame left out three replays whose mod is
			// Mods\BUFFY-3.19.005\ and listed one with none. (Compared without case, '/' as '\'.)
			const auto modKey = [](std::string m) {
				for (char& c : m)
					c = c == '/' ? '\\' : char(std::tolower(static_cast<unsigned char>(c)));
				return m;
			};
			if (ok && modKey(info->getModName()) != modKey(getModName(true)))
				ok = false, file.clear();
			if (ok)
				listReplays.push_back(info);
			else
			{
				info->~CvReplayInfo();
				std::free(info);
				if (!file.empty())
					std::printf("  not a replay this game reads: %s\n", utf8Path(file).c_str());
			}
		}
		return int(listReplays.size());
	}

}
