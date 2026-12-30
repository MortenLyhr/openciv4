#include "Interface.h"
#include "Told.h"
#include "OrderRules.h"

#include "CvGameCoreDLL.h"
#include "CvCity.h"
#include "CvDLLButtonPopup.h"
#include "CvDLLWidgetData.h"
#include "CvMap.h"
#include "CvMessageControl.h"
#include "CvPlayerAI.h"
#include "CvPlot.h"
#include "CvPopupInfo.h"
#include "CvPopupReturn.h"
#include "CvSelectionGroup.h"
#include "CvSelectionGroupAI.h"
#include "CvTalkingHeadMessage.h"
#include "CvUnit.h"

#include "render/MapSnapshot.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>

#include <pybind11/pybind11.h>
namespace py = pybind11;

namespace oc4::host
{
	constexpr int kMenuExtra = 31003; // (the button of menuExtra: none of the game's has such a number)

	namespace
	{
		CvUnit* unitOf(const IDInfo& info)
		{
			if (info.eOwner < 0 || info.eOwner >= GC.getMAX_PLAYERS())
				return nullptr;
			return CvPlayerAI::getPlayerNonInl(info.eOwner).getUnit(info.iID);
		}

		// A 4 by 4 block of BGRA8 pixels as DXT1: the far corners of the colours' box as its two
		// colours (four-colour mode), each pixel the nearest of the four.
		void encodeBc1(const uint32_t px[16], unsigned char out[8])
		{
			int lo[3] = { 255, 255, 255 }, hi[3] = { 0, 0, 0 };
			for (int i = 0; i < 16; ++i)
				for (int c = 0; c < 3; ++c)
				{
					const int v = int((px[i] >> (8 * c)) & 255);
					lo[c] = std::min(lo[c], v), hi[c] = std::max(hi[c], v);
				}
			const auto to565 = [](const int bgr[3]) { return uint16_t(((bgr[2] >> 3) << 11) | ((bgr[1] >> 2) << 5) | (bgr[0] >> 3)); };
			uint16_t c0 = to565(hi), c1 = to565(lo);
			if (c0 < c1)
				std::swap(c0, c1);
			const auto expand = [](uint16_t c, int out[3]) {
				out[0] = (c & 31) * 255 / 31, out[1] = ((c >> 5) & 63) * 255 / 63, out[2] = (c >> 11) * 255 / 31;
			};
			int pal[4][3];
			expand(c0, pal[0]);
			expand(c1, pal[1]);
			for (int c = 0; c < 3; ++c)
				pal[2][c] = (2 * pal[0][c] + pal[1][c]) / 3, pal[3][c] = (pal[0][c] + 2 * pal[1][c]) / 3;
			uint32_t bits = 0;
			if (c0 != c1) // (equal, it is three-colour mode: every pixel the first)
				for (int i = 0; i < 16; ++i)
				{
					int best = 0, bestDistance = INT_MAX;
					for (int k = 0; k < 4; ++k)
					{
						int d = 0;
						for (int c = 0; c < 3; ++c)
						{
							const int e = int((px[i] >> (8 * c)) & 255) - pal[k][c];
							d += e * e;
						}
						if (d < bestDistance)
							best = k, bestDistance = d;
					}
					bits |= uint32_t(best) << (2 * i);
				}
			out[0] = uint8_t(c0), out[1] = uint8_t(c0 >> 8), out[2] = uint8_t(c1), out[3] = uint8_t(c1 >> 8);
			for (int i = 0; i < 4; ++i)
				out[4 + i] = uint8_t(bits >> (8 * i));
		}
	}

	unsigned char* Interface::getMinimapBaseTexture() const
	{
		const int size = std::max(GC.getDefineINT("MINIMAP_RENDER_SIZE"), 4) & ~3;
		m_minimapBase.assign(size_t(size) * size_t(size) / 2, 0);
		CvMap& map = GC.getMap();
		const int w = map.getGridWidth(), h = map.getGridHeight();
		if (w <= 0 || h <= 0)
			return m_minimapBase.data();
		// Each plot's colour, as the window's minimap has it without owners or fog.
		std::vector<uint32_t> plots(size_t(w) * size_t(h), 0xFF000000);
		for (int i = 0; i < map.numPlots(); ++i)
		{
			const CvPlot* plot = map.plotByIndex(i);
			if (!plot || plot->getX() < 0 || plot->getY() < 0 || plot->getX() >= w || plot->getY() >= h)
				continue;
			const int t = plot->getTerrainType();
			uint32_t c = t >= 0 && size_t(t) < minimapTerrainColors.size() ? minimapTerrainColors[size_t(t)] : plot->isWater() ? 0xFF8C5A28 : 0xFF808080;
			if (plot->isPeak())
				c = 0xFFBFBFBF;
			else if (plot->isHills())
				c = 0xFF000000 | (((c >> 16 & 255) * 4 / 5) << 16) | (((c >> 8 & 255) * 4 / 5) << 8) | ((c & 255) * 4 / 5);
			plots[size_t(plot->getX()) + size_t(plot->getY()) * size_t(w)] = c;
		}
		// The texture's rows from the north, in blocks of four by four.
		const int blocks = size / 4;
		for (int by = 0; by < blocks; ++by)
			for (int bx = 0; bx < blocks; ++bx)
			{
				uint32_t px[16];
				for (int j = 0; j < 4; ++j)
					for (int i = 0; i < 4; ++i)
					{
						const int x = (bx * 4 + i) * w / size, y = h - 1 - (by * 4 + j) * h / size;
						px[j * 4 + i] = plots[size_t(x) + size_t(y) * size_t(w)];
					}
				encodeBc1(px, &m_minimapBase[(size_t(by) * size_t(blocks) + size_t(bx)) * 8]);
			}
		return m_minimapBase.data();
	}

	void Interface::setDiploQueue(CvDiploParameters* pDiploParams, PlayerTypes ePlayer)
	{
		if (Told::looking())
		{
			delete pDiploParams;
			return;
		}
		if (pDiploParams && Told::referee() && (ePlayer == NO_PLAYER || Told::talk(ePlayer, *pDiploParams)))
		{
			delete pDiploParams;
			return;
		}
		// (the active player's own contact: at once; another's waits in the player's queue)
		if (pDiploParams && ePlayer != NO_PLAYER && diplomacyAsked && ePlayer == GC.getGame().getActivePlayer())
			diplomacyAsked(pDiploParams, ePlayer);
		else if (pDiploParams && ePlayer != NO_PLAYER)
			CvPlayerAI::getPlayerNonInl(ePlayer).addDiplomacy(pDiploParams);
	}

	bool Interface::selected(const CvUnit* pUnit) const
	{
		for (CLLNode<IDInfo>* n = m_selection.head(); n; n = m_selection.next(n))
			if (n->m_data.eOwner == pUnit->getOwner() && n->m_data.iID == pUnit->getID())
				return true;
		return false;
	}

	CvUnit* Interface::getHeadSelectedUnit()
	{
		// Units that died since are dropped on the way.
		CvUnit* first = nullptr;
		while (CLLNode<IDInfo>* n = m_selection.head())
		{
			if ((first = unitOf(n->m_data)))
				break;
			m_selection.deleteNode(n);
		}
		// A selection that is a whole group of several has that group's head at its head (the
		// group's order: CvSelectionGroup::addUnit, by AI_groupFirstVal). Seen in Wine (backlog
		// #113): after Alt or Select All on a stack the head is one of its Workers.
		if (first && m_selection.getLength() > 1)
			if (CvSelectionGroup* group = first->getGroup(); group && group->getNumUnits() == m_selection.getLength())
			{
				bool whole = true;
				for (CLLNode<IDInfo>* n = group->headUnitNode(); n && whole; n = group->nextUnitNode(n))
					whole = unitOf(n->m_data) && selected(unitOf(n->m_data));
				if (whole)
					if (CvUnit* head = group->getHeadUnit())
						return head;
			}
		return first;
	}

	CvUnit* Interface::getSelectionUnit(int iIndex)
	{
		int i = 0;
		for (CLLNode<IDInfo>* n = m_selection.head(); n; n = m_selection.next(n), ++i)
			if (i == iIndex)
				return unitOf(n->m_data);
		return nullptr;
	}

	CvPlot* Interface::getSelectionPlot()
	{
		// (cities selected, as next/previous city leaves them: the first city's plot)
		if (CvCity* city = getHeadSelectedCity())
			return city->plot();
		CvUnit* head = getHeadSelectedUnit();
		return head ? head->plot() : nullptr;
	}

	CvPlot* Interface::getLookAtPlot()
	{
		return cameraX >= 0 ? GC.getMap().plot(cameraX, cameraY) : nullptr;
	}

	bool Interface::soundPlace(const NiPoint3& point, std::optional<Sounds::Place>& place)
	{
		place.reset();
		if (point.x == -1.0f && point.y == -1.0f)
			return true; // (no place)
		CvMap& map = GC.getMap();
		const float width = float(map.getGridWidth()) * float(GC.getPLOT_SIZE()), height = float(map.getGridHeight()) * float(GC.getPLOT_SIZE());
		if (map.getGridWidth() <= 0 || map.getGridHeight() <= 0 || width <= 0 || height <= 0)
			return true;
		// (CvMap::plotXToPointX: the plot's middle, the landscape centred on 0)
		const Sounds::Place p{ (point.x + width / 2) * float(map.getGridWidth()) / width, (point.y + height / 2) * float(map.getGridHeight()) / height };
		if (const CvPlot* plot = map.plot(int(std::floor(p.x)), int(std::floor(p.y))))
			if (const TeamTypes team = GC.getGame().getActiveTeam(); team != NO_TEAM && !plot->isVisible(team, false))
				return false;
		place = p;
		return true;
	}

	void Interface::playGeneralSound(LPCTSTR pszSound, NiPoint3 vPos)
	{
		if (Told::referee())
			return Told::sound(pszSound, -1, 0, vPos.x, vPos.y, vPos.z);
		std::optional<Sounds::Place> place;
		if (sounds && pszSound && *pszSound && soundPlace(vPos, place))
			sounds->play(pszSound, place);
	}

	void Interface::playGeneralSound(int iSoundId, int iSoundType, NiPoint3 vPos)
	{
		if (Told::referee())
			return Told::sound(nullptr, iSoundId, iSoundType, vPos.x, vPos.y, vPos.z);
		std::optional<Sounds::Place> place;
		if (sounds && soundPlace(vPos, place))
			sounds->play(iSoundType == AUDIOTAG_3DSCRIPT ? AudioScripts::Script3D : AudioScripts::Script2D, iSoundId, place);
	}

	// A message to a player, as the original engine takes it: into the player's messages (the
	// turn log, saved with the game; not one only to be shown; an open log shows it at once, as
	// Wine's does: testgames/shots/combatlog/pics/r2-event.png), and for the active player on
	// the screen for its length in seconds (EVENT_MESSAGE_TIME if none), its sound played.
	void Interface::addMessage(PlayerTypes ePlayer, bool bForce, int iLength, CvWString szString, LPCTSTR pszSound,
		InterfaceMessageTypes eType, LPCSTR pszIcon, ColorTypes eFlashColor, int iFlashX, int iFlashY, bool bShowOffScreenArrows,
		bool bShowOnScreenArrows)
	{
		if (ePlayer < 0 || ePlayer >= GC.getMAX_PLAYERS())
			return;
		if (eType != MESSAGE_TYPE_DISPLAY_ONLY && !Told::looking()) // (what a referee's own screen says is not the player's)
		{
			CvPlayerAI::getPlayerNonInl(ePlayer).addMessage(CvTalkingHeadMessage(GC.getGame().getGameTurn(), iLength, szString.c_str(), pszSound, eType,
				pszIcon, eFlashColor, iFlashX, iFlashY, bShowOffScreenArrows, bShowOnScreenArrows));
			dirtyTurnLog(ePlayer);
		}
		if (Told::referee())
			Told::message(ePlayer, CvTalkingHeadMessage(GC.getGame().getGameTurn(), iLength, szString.c_str(), pszSound, eType, pszIcon, eFlashColor, iFlashX, iFlashY, bShowOffScreenArrows, bShowOnScreenArrows), bForce);
		if (ePlayer != (watched != NO_PLAYER ? watched : Told::referee() ? NO_PLAYER : GC.getGame().getActivePlayer()))
			return;
		// (a length under 0, the game core's for a message the player sees elsewhere: in the log
		// only, never on the screen. CvTeam::announceTechToPlayers gives "You have discovered X!"
		// -1 when the tech's window shows, CvCity::doFoundMessage "X has been founded." always; in
		// Wine both are in the Event Log and neither on the screen: testgames/shots/msgtime)
		const std::string sound = pszSound ? pszSound : "";
		if (!noEventMessages && iLength >= 0 && !szString.empty())
			show(szString.c_str(), iLength, eFlashColor, { pszIcon ? pszIcon : "", {}, iFlashX, iFlashY, bShowOffScreenArrows, bShowOnScreenArrows }, bForce, sound);
		else if (sounds && !sound.empty())
			sounds->play(sound, std::nullopt, true);
	}

	void Interface::addCombatMessage(PlayerTypes ePlayer, CvWString szString)
	{
		if (Told::looking())
			return;
		if (Told::referee())
			Told::message(ePlayer, CvTalkingHeadMessage(GC.getGame().getGameTurn(), GC.getEVENT_MESSAGE_TIME(), szString.c_str(), nullptr, MESSAGE_TYPE_COMBAT_MESSAGE), false);
		if (ePlayer >= 0 && ePlayer < GC.getMAX_PLAYERS())
			CvPlayerAI::getPlayerNonInl(ePlayer).addMessage(CvTalkingHeadMessage(GC.getGame().getGameTurn(), GC.getEVENT_MESSAGE_TIME(), szString.c_str(),
				nullptr, MESSAGE_TYPE_COMBAT_MESSAGE));
		dirtyTurnLog(ePlayer);
	}

	namespace
	{
		// What a player says is words: no colours or links, with which it could look like the game's own.
		CvWString plain(const CvWString& said)
		{
			std::wstring out;
			const std::wstring all = said.GetCString();
			for (size_t i = 0; i < all.size(); ++i)
			{
				if (all[i] < 32)
					continue;
				if (all[i] == L'<')
				{
					const size_t name = i + 1 + (i + 1 < all.size() && all[i + 1] == L'/');
					size_t end = name;
					while (end < all.size() && ((all[end] | 32) >= L'a' && (all[end] | 32) <= L'z'))
						++end;
					std::wstring tag = all.substr(name, end - name);
					for (wchar_t& c : tag)
						c |= 32;
					if (tag == L"color" || tag == L"font" || tag == L"link" || tag == L"img")
					{
						const size_t close = all.find(L'>', end);
						if (close == std::wstring::npos)
							break;
						i = close;
						continue;
					}
				}
				out += all[i];
			}
			return CvWString(out.c_str());
		}
	}

	void Interface::chat(PlayerTypes from, ChatTargetTypes target, const CvWString& said)
	{
		const CvWString text = plain(said);
		// (seen in Wine, testgames/shots/chatsend: "hi" said to all in a game of one human is in that
		// player's Chat Log as "Julius Caesar> hi" and on the screen as "[Julius Caesar to all]:  hi",
		// both in the sender's colour; the recipients by the target: all humans, the sender's team's,
		// or that player, the sender too, as ChatTargetTypes has them)
		if (from < 0 || from >= GC.getMAX_PLAYERS() || text.empty() || target >= GC.getMAX_PLAYERS() || target < CHATTARGET_TEAM)
			return; // (the target is another game's word: a player, all or the team)
		const CvPlayerAI& sender = CvPlayerAI::getPlayerNonInl(from);
		for (int p = 0; p < GC.getMAX_PLAYERS(); ++p)
		{
			const CvPlayerAI& to = CvPlayerAI::getPlayerNonInl(PlayerTypes(p));
			if (!to.isAlive() || !to.isHuman())
				continue;
			const bool gets = p == from || target == CHATTARGET_ALL || (target == CHATTARGET_TEAM && to.getTeam() == sender.getTeam()) || target == p;
			if (!gets)
				continue;
			CvTalkingHeadMessage m(GC.getGame().getGameTurn(), GC.getEVENT_MESSAGE_TIME(), text.c_str(), nullptr, MESSAGE_TYPE_CHAT);
			m.setFromPlayer(from);
			m.setTarget(target);
			CvPlayerAI::getPlayerNonInl(PlayerTypes(p)).addMessage(m);
			dirtyTurnLog(PlayerTypes(p));
		}
		if (GC.getGame().getActivePlayer() == NO_PLAYER || (from != GC.getGame().getActivePlayer() && target != CHATTARGET_ALL &&
			!(target == CHATTARGET_TEAM && CvPlayerAI::getPlayerNonInl(GC.getGame().getActivePlayer()).getTeam() == sender.getTeam()) && target != GC.getGame().getActivePlayer()))
			return;
		const CvWString whom = target == CHATTARGET_ALL ? gDLL->getText("TXT_KEY_SYSTEM_ALL") : target == CHATTARGET_TEAM ? gDLL->getText("TXT_KEY_SYSTEM_TEAM")
			: target >= 0 ? CvWString(CvPlayerAI::getPlayerNonInl(PlayerTypes(target)).getName()) : CvWString();
		const CvWString line = gDLL->getText("TXT_KEY_SYSTEM_CHAT_STRING", sender.getName(), whom.GetCString(), text.GetCString());
		ColorTypes colour = NO_COLOR;
		if (sender.getPlayerColor() != NO_PLAYERCOLOR)
			colour = ColorTypes(GC.getPlayerColorInfo(sender.getPlayerColor()).getTextColorType());
		if (!noEventMessages)
			show(line.GetCString(), GC.getEVENT_MESSAGE_TIME(), colour);
	}

	void Interface::addQuestMessage(PlayerTypes ePlayer, CvWString szString, int /*iQuestId*/)
	{
		if (Told::looking())
			return;
		if (Told::referee())
			Told::message(ePlayer, CvTalkingHeadMessage(GC.getGame().getGameTurn(), GC.getEVENT_MESSAGE_TIME(), szString.c_str(), nullptr, MESSAGE_TYPE_QUEST), false);
		if (ePlayer >= 0 && ePlayer < GC.getMAX_PLAYERS())
			CvPlayerAI::getPlayerNonInl(ePlayer).addMessage(CvTalkingHeadMessage(GC.getGame().getGameTurn(), GC.getEVENT_MESSAGE_TIME(), szString.c_str(),
				nullptr, MESSAGE_TYPE_QUEST));
		dirtyTurnLog(ePlayer);
	}

	// (the messages of the last turn again, when a game is loaded: CvPlayer::showMissedMessages)
	void Interface::showMessage(CvTalkingHeadMessage& msg)
	{
		if (!noEventMessages && msg.getLength() >= 0) // (as addMessage: one under 0 is the log's only)
			show(msg.getDescription(), msg.getLength(), msg.getFlashColor(),
				{ msg.getIcon().c_str(), {}, msg.getX(), msg.getY(), msg.getOffScreenArrows(), msg.getOnScreenArrows() });
	}

	void Interface::clearEventMessages()
	{
		std::lock_guard lock(m_shownMutex);
		m_shown.clear();
		m_places.clear();
		m_waiting.clear();
		m_forcedForFight.clear();
	}

	// (one with no colour has no picture on the map, only its line: addMessage with ColorTypes(-1) in
	// the original, as all of BUG's city alerts; testgames/shots/pn50-cheat q1 to q4, c4)
	void Interface::showPlace(MessagePlace place, std::chrono::steady_clock::time_point until) const
	{
		if (!place.coloured || place.x < 0 || place.y < 0 || (!place.offScreen && !place.onScreen))
			return;
		std::erase_if(m_places, [&](const ShownPlace& p) { return p.place.x == place.x && p.place.y == place.y && p.place.icon == place.icon; });
		m_places.push_back({ std::move(place), until });
		while (m_places.size() > 64) // (our own limit)
			m_places.pop_front();
	}

	std::vector<Interface::MessagePlace> Interface::messagePlaces() const
	{
		const auto now = std::chrono::steady_clock::now();
		std::lock_guard lock(m_shownMutex);
		std::erase_if(m_places, [&](const ShownPlace& p) { return p.until <= now; });
		std::vector<MessagePlace> out;
		for (const ShownPlace& p : m_places)
			out.push_back(p.place);
		return out;
	}

	// The messages at the top of the screen, as the original's (filmed on Windows with
	// CyInterface.addMessage at 60 frames a second, testgames/shots/pn50-cheat war1 to war3, r1 to r5,
	// e0 to e7, and with BUG and BULL war-bull):
	// - a forced one (addMessage's bForce: a war with the player, all of BUG's alerts) shows at once,
	//   also under a popup, a talk, a new tech's window and an advisor;
	// - another waits its turn: one at a time, EVENT_MESSAGE_STAGGER_TIME after the last line shown of
	//   either kind, and none while such a window is up. Its sound comes with its line;
	// - the newest is at the top; the newest six are shown, and one pushed out does not come back;
	// - the same text again is a line of its own;
	// - a city's screen takes the lines away, those that come while it is up too, and they are not
	//   back after it; their places on the map stay, their time standing still (city1's film).
	void Interface::show(const std::wstring& text, int seconds, ColorTypes color, MessagePlace place, bool force, const std::string& sound)
	{
		if (text.empty())
			return;
		if (seconds <= 0)
			seconds = GC.getEVENT_MESSAGE_TIME();
		NiColorA colour(1, 1, 1, 1);
		place.coloured = color > NO_COLOR && color < GC.getNumColorInfos();
		if (place.coloured)
			colour = GC.getColorInfo(color).getColor();
		place.color = colour;
		Waiting message{ text, colour, std::move(place), seconds, sound };
		std::lock_guard lock(m_shownMutex);
		const auto now = std::chrono::steady_clock::now();
		// (OpenCiv4's options to look at quick fights: while the camera is on its way to one, a forced
		// line, the fight's own "... has destroyed ..." with its sound, waits for it, in shownMessages)
		if (force && Entities::fightTravelling())
		{
			m_forcedForFight.push_back(std::move(message));
			return;
		}
		if (force)
		{
			showLine(std::move(message), now);
			return;
		}
		// (a script's screen queued and not up yet, a new tech's: CvEventManager.onTechAcquired
		// queues showTechSplash before CvTeam::setHasTech founds the tech's religion, and Wine shows
		// that line only once the window is gone: testgames/shots/msgtime m1/m2)
		message.forScreen = !screensHoldInput && screenPopupQueued();
		message.since = now;
		// (3.3 s seen for the game's 3)
		m_stagger = std::chrono::milliseconds(GC.getDefineINT("EVENT_MESSAGE_STAGGER_TIME") * 1000 + 300);
		m_waiting.push_back(std::move(message));
	}

	// (m_shownMutex held)
	void Interface::showLine(Waiting message, std::chrono::steady_clock::time_point now) const
	{
		// (a line is up four tenths longer than its length: 5.4 and 10.4 s seen for 5 and 10)
		const auto until = now + std::chrono::seconds(std::max(message.seconds, 1)) + std::chrono::milliseconds(400);
		showPlace(std::move(message.place), until);
		std::erase_if(m_shown, [&](const Shown& s) { return s.until <= now; });
		m_shown.push_back({ std::move(message.text), message.color, until });
		while (m_shown.size() > kShownLines)
			m_shown.pop_front();
		m_lastLine = now;
		if (sounds && !message.sound.empty())
			sounds->play(message.sound, std::nullopt, true);
	}

	bool Interface::screenPopupQueued() const
	{
		for (const Queued& q : m_queued)
			if (q.info && q.info->getButtonPopupType() == BUTTONPOPUP_PYTHON_SCREEN)
				return true;
		const PlayerTypes active = GC.getGame().getActivePlayer();
		if (active != NO_PLAYER)
			for (const CvPopupInfo* p : CvPlayerAI::getPlayerNonInl(active).getPopups())
				if (p && p->getButtonPopupType() == BUTTONPOPUP_PYTHON_SCREEN)
					return true;
		return false;
	}

	// The lines up stay while a popup or a screen that holds the input is up, and have the rest of
	// their time when it goes. Seen in Wine: the war declarations (EVENT_MESSAGE_TIME, 10 s) go after
	// 10 s with no window up (wine-films/ev), but stay the 30 s a tech's window or a religion's movie
	// is up (wine-films/rl-*); "Confucianism has been founded" (EVENT_MESSAGE_TIME_LONG, 20 s) is
	// there 36 s later when the question to convert was up for 22 of them (msgtime). The Event Log's
	// window does not stop it (wine-films/ev). An advisor, a talk and a city's screen do (pn50-cheat e5
	// to e7, b3 to b5, city1).
	void Interface::passMessageTime() const
	{
		const auto now = std::chrono::steady_clock::now();
		if (messagesStopped)
		{
			for (Shown& s : m_shown)
				if (s.until > m_messageTime) // (one whose time was up before stays gone)
					s.until += now - m_messageTime;
			for (ShownPlace& p : m_places)
				if (p.until > m_messageTime)
					p.until += now - m_messageTime;
		}
		m_messageTime = now;
	}

	bool Interface::isSpaceshipScreenUp() const
	{
		return spaceshipScreenUp && spaceshipScreenUp();
	}

	// (asked every frame, also while the other civilizations play: the next one waiting is shown here)
	std::vector<Interface::ShownMessage> Interface::shownMessages() const
	{
		std::lock_guard lock(m_shownMutex);
		passMessageTime();
		const auto now = std::chrono::steady_clock::now();
		if (messagesCleared)
			m_shown.clear();
		if (!Entities::fightTravelling())
			for (; !m_forcedForFight.empty(); m_forcedForFight.pop_front())
				showLine(std::move(m_forcedForFight.front()), now);
		if (screensHoldInput)
			for (Waiting& w : m_waiting)
				w.forScreen = false; // (its screen is up: it goes when the screen does)
		// (the next screen queued, the religion's movie after the tech's window: still waiting, as in
		// Wine's wine-films/fm-rl01, where the line is not shown between the two; one waiting for a
		// screen that never came: after 3 s, as if it had)
		if (!messagesStopped && !screenQueued && !Entities::fightTravelling() && !m_waiting.empty() && now >= m_lastLine + m_stagger
			&& (!m_waiting.front().forScreen || now - m_waiting.front().since > std::chrono::seconds(3)))
		{
			Waiting next = std::move(m_waiting.front());
			m_waiting.pop_front();
			showLine(std::move(next), now);
		}
		std::vector<ShownMessage> out;
		for (auto s = m_shown.rbegin(); s != m_shown.rend(); ++s)
			if (s->until > now)
				out.push_back({ s->text, s->color });
		return out;
	}

	// A unit of the active player picked, or sent somewhere: its sound for it (the art's, else
	// its people's voice, as CvSelectionGroup::playActionSound picks an order's), where it is.
	void Interface::unitSound(const CvUnit* pUnit, bool order)
	{
		if (!sounds || !pUnit || pUnit->getOwner() != GC.getGame().getActivePlayer())
			return;
		const CvPlayer& owner = CvPlayerAI::getPlayerNonInl(pUnit->getOwner());
		const CvArtInfoUnit* art = pUnit->getArtInfo(0, owner.getCurrentEra());
		int script = art ? (order ? art->getActionSoundScriptId() : art->getSelectionSoundScriptId()) : -1;
		if (script < 0 && owner.getCivilizationType() != NO_CIVILIZATION)
		{
			const CvCivilizationInfo& civ = GC.getCivilizationInfo(owner.getCivilizationType());
			script = order ? civ.getActionSoundScriptId() : civ.getSelectionSoundScriptId();
		}
		sounds->play(AudioScripts::Script3D, script, Sounds::Place{ float(pUnit->getX()) + 0.5f, float(pUnit->getY()) + 0.5f });
	}

	// One unit, never its whole group: the game core inserts a group unit by unit itself
	// (CvGame::selectUnit), and with bGroup set it picks single units out of their groups: Ctrl's
	// units of one type, Alt's units that can still move (CvGame::selectGroup), the hurt ones
	// (CONTROL_SELECT_HEALTHY). bGroup makes the selection one group: the unit joins the head
	// unit's group at once, as the original's (seen in Wine 2026-11-27, backlog #113: after Ctrl,
	// Alt, Shift, Ctrl+Shift or a double click the selected units are one group, a unit the head
	// was grouped with stays in it unselected, and one Shift-clicked off stays in the group).
	void Interface::insertIntoSelectionList(CvUnit* pUnit, bool bClear, bool bToggle, bool bGroup, bool bSound, bool /*bMinimalChange*/)
	{
		if (bSound && (bClear || m_selection.getLength() == 0)) // (once for a group, inserted unit by unit)
			unitSound(pUnit, false);
		bool changed = bClear && m_selection.getLength() > 0;
		if (bClear)
			m_selection.clear();
		if (!pUnit)
		{
			if (changed)
				leaveInterfaceMode();
			return;
		}
		if (!selected(pUnit))
		{
			m_selection.insertAtEnd(pUnit->getIDInfo());
			changed = true;
			if (const CvUnit* head = getHeadSelectedUnit(); bGroup && head && head != pUnit && head->getGroup() != pUnit->getGroup() &&
				pUnit->getOwner() == GC.getGame().getActivePlayer() && head->getOwner() == pUnit->getOwner())
				CvMessageControl::getInstance().sendJoinGroup(pUnit->getID(), head->getID());
		}
		else if (bToggle)
			removeFromSelectionList(pUnit);
		m_lastSelected = pUnit;
		selectionChanged();
		if (changed)
			leaveInterfaceMode();
	}

	// The game decides: a unit of another group brings its whole group, alt and ctrl the units on the plot that can still move.
	void Interface::selectUnit(CvUnit* pUnit, bool bClear, bool bToggle, bool bSound)
	{
		if (pUnit)
			GC.getGame().selectUnit(pUnit, bClear, bToggle, bSound);
	}

	void Interface::selectGroup(CvUnit* pUnit, bool bShift, bool bCtrl, bool bAlt)
	{
		if (pUnit)
			GC.getGame().selectGroup(pUnit, bShift, bCtrl, bAlt);
	}

	void Interface::selectAll(CvPlot* pPlot)
	{
		if (m_selection.getLength() > 0)
			leaveInterfaceMode();
		m_selection.clear();
		// (as the game core's CvGame::selectAll: Alt on the plot's unit, so the units there that can
		// still move, one group; seen in Wine, backlog #113: the plot menu's Select All on a stack
		// of 11 selects all 11 as one group)
		const PlayerTypes me = GC.getGame().getActivePlayer();
		CvUnit* unit = nullptr;
		for (int i = 0; pPlot && i < pPlot->getNumUnits() && !unit; ++i)
			if (CvUnit* u = pPlot->getUnitByIndex(i); u && u->getOwner() == me)
				unit = u;
		if (unit)
			selectGroup(unit, false, false, true);
	}

	bool Interface::removeFromSelectionList(CvUnit* pUnit)
	{
		for (CLLNode<IDInfo>* n = m_selection.head(); n; n = m_selection.next(n))
			if (n->m_data.eOwner == pUnit->getOwner() && n->m_data.iID == pUnit->getID())
			{
				m_selection.deleteNode(n);
				selectionChanged();
				leaveInterfaceMode();
				return true;
			}
		return false;
	}

	// Whether the selected units are exactly the head unit's group (no need to join them).
	bool Interface::mirrorsSelectionGroup()
	{
		CvUnit* head = getHeadSelectedUnit();
		CvSelectionGroup* group = head ? head->getGroup() : nullptr;
		if (!group || group->getNumUnits() != m_selection.getLength())
			return false;
		for (CLLNode<IDInfo>* n = group->headUnitNode(); n; n = group->nextUnitNode(n))
			if (CvUnit* u = unitOf(n->m_data); !u || !selected(u))
				return false;
		return true;
	}

	// The selected units as a group, which the game core asks what they can do (CvGame::
	// canHandleAction: the action buttons; the lead and load popups, the attack odds, the path).
	// When they are the head unit's group, that group; otherwise a group of the selected units
	// that belongs to no one, as the SDK expects the interface's list to be (CvSelectionGroup::
	// addUnit and deleteUnitNode, isHuman and AI_compareStacks all allow for an ownerless group).
	// With the head's group only, a Great General selected with a Chariot under it offered no
	// Lead button: only the Chariot's group was asked.
	CvSelectionGroup* Interface::getSelectionList()
	{
		CvUnit* head = getHeadSelectedUnit();
		if (!head || mirrorsSelectionGroup())
			return head ? head->getGroup() : nullptr;
		if (!m_selectionGroup)
		{
			// (room to spare: the constructor is the mod's, and its class can be larger than the one here, as Chronicles of Mankind's is)
			constexpr size_t kRoom = sizeof(CvSelectionGroupAI) + 4096;
			m_selectionGroup = std::shared_ptr<CvSelectionGroupAI>(new (::operator new(kRoom)) CvSelectionGroupAI, [](CvSelectionGroupAI* group) {
				group->~CvSelectionGroupAI();
				::operator delete(group);
			});
			m_selectionGroup->init(FFreeList::INVALID_INDEX, NO_PLAYER);
		}
		CvSelectionGroup& list = *m_selectionGroup;
		list.clearUnits();
		list.addUnit(head, true);
		for (CLLNode<IDInfo>* n = m_selection.head(); n; n = m_selection.next(n))
			if (CvUnit* u = unitOf(n->m_data); u && u != head)
				list.addUnit(u, true);
		return &list;
	}

	bool Interface::canSelectionListFound()
	{
		CvUnit* head = getHeadSelectedUnit();
		return head && head->getGroup() && head->getGroup()->canStartMission(MISSION_FOUND, -1, -1, head->plot(), true);
	}

	namespace
	{
		std::mutex g_entityEraMutex;
		std::unordered_map<const void*, int> g_entityEras; // a unit's entity: the era it was made in (-1: no era change since: the owner's now)
	}

	void Entities::createUnitEntity(CvUnit* pUnit)
	{
		pUnit->setEntity(reinterpret_cast<CvEntity*>(pUnit));
		// (the constructor makes it before the unit has an owner: its era is the one before the
		// first era change after this, or the owner's now)
		std::lock_guard lock(g_entityEraMutex);
		g_entityEras[pUnit] = -1;
	}

	void Entities::updateGraphicEra(CvUnitEntity* pEntity, EraTypes eOldEra)
	{
		std::lock_guard lock(g_entityEraMutex);
		if (const auto it = g_entityEras.find(pEntity); pEntity && eOldEra != NO_ERA && it != g_entityEras.end() && it->second < 0)
			it->second = eOldEra;
	}

	int Entities::entityEra(const CvUnit& unit, int era)
	{
		std::lock_guard lock(g_entityEraMutex);
		const auto it = g_entityEras.find(&unit);
		return it != g_entityEras.end() && it->second >= 0 ? it->second : era;
	}

	bool Entities::IsSelected(const CvEntity* pEntity) const
	{
		return pEntity && m_selection.isSelected(reinterpret_cast<const CvUnit*>(pEntity));
	}

	std::unordered_map<const void*, MissionTypes> Entities::s_missions;

	namespace
	{
		// The units whose damage changed lately (MISSION_DAMAGE), when: a battle's collateral damage.
		std::mutex g_damageMutex;
		std::unordered_map<const CvUnit*, std::chrono::steady_clock::time_point> g_damaged;

		void forgetDamage(const void* entity)
		{
			std::lock_guard lock(g_damageMutex);
			g_damaged.erase(static_cast<const CvUnit*>(entity));
		}
	}

	namespace
	{
		std::mutex g_movementMutex;
		std::unordered_map<uint64_t, Entities::Movement> g_movements;
		std::unordered_map<uint64_t, Entities::Movement> g_movementsShown; // (Entities::setApart)
		std::atomic<bool> g_apart{ false };
		std::set<uint64_t> g_walked; // (on a referee: whose have changed since Entities::takeSeen)

		uint64_t movementKey(const IDInfo& unit)
		{
			return uint64_t(uint32_t(unit.eOwner)) << 32 | uint32_t(unit.iID);
		}
	}

	void Entities::destroyEntity(CvEntity*& pEntity, bool)
	{
		s_missions.erase(pEntity);
		{
			std::lock_guard lock(g_entityEraMutex);
			g_entityEras.erase(pEntity);
		}
		forgetDamage(pEntity);
		{
			std::lock_guard lock(g_movementMutex);
			if (const auto* unit = reinterpret_cast<const CvUnit*>(pEntity))
			{
				g_movements.erase(movementKey(unit->getIDInfo()));
				g_movementsShown.erase(movementKey(unit->getIDInfo()));
			}
		}
		pEntity = nullptr;
	}

	void Entities::updateEnemyGlow(CvUnitEntity* pEntity)
	{
		// (CvUnit::setXY's, once the unit is on its new plot; the game's and the player's own,
		// for every unit when a war starts or ends: no new plot then)
		const auto* unit = reinterpret_cast<const CvUnit*>(pEntity);
		if (!unit || unit->getOwner() < 0 || unit->getID() < 0 || unit->getX() < 0)
			return;
		const std::pair at{ unit->getX(), unit->getY() };
		std::lock_guard lock(g_movementMutex);
		Movement& m = g_movements[movementKey(unit->getIDInfo())];
		if (m.unit.eOwner < 0)
			m.unit = unit->getIDInfo();
		if (m.plots.empty() || m.plots.back() != at)
		{
			m.plots.push_back(at);
			if (Told::referee())
				g_walked.insert(movementKey(unit->getIDInfo()));
		}
		// (only the last few: a unit no snapshot shows, in a stack or out of sight, keeps no more)
		if (m.plots.size() > 32)
			m.plots.erase(m.plots.begin(), m.plots.end() - 32);
	}

	namespace
	{
		std::atomic<bool> g_quickShownMoves{ false };
	}

	void Entities::setQuickShownMoves(bool on)
	{
		g_quickShownMoves = on;
	}

	void Entities::ExecuteMove(CvUnitEntity* pEntity, float, bool bCombat)
	{
		// CvSelectionGroup::groupMove's, once the group's moves this update are done: the original
		// engine walks the plots queued since in a second (the DLL asks for MISSION_MOVE_TO's 4
		// turn slices), half that for a human player's units with Quick Moves (Wine film,
		// testgames/shots/walk).
		const auto* unit = reinterpret_cast<const CvUnit*>(pEntity);
		if (!unit || bCombat || unit->getOwner() < 0)
			return;
		const CvPlayer& owner = CvPlayerAI::getPlayerNonInl(unit->getOwner()); // (exported: GET_PLAYER inlines a static the Windows DLL does not export)
		// (the others' with OpenCiv4's Quick enemy moves too: their walk ends before the next shown move)
		const float seconds = (owner.isHuman() && owner.isOption(PLAYEROPTION_QUICK_MOVES)) || (!owner.isHuman() && g_quickShownMoves) ? 0.5f : 1.0f;
		std::lock_guard lock(g_movementMutex);
		if (const auto it = g_movements.find(movementKey(unit->getIDInfo())); it != g_movements.end())
			it->second.seconds = seconds;
	}

	std::optional<Entities::Movement> Entities::movement(const IDInfo& unit, int x, int y)
	{
		std::lock_guard lock(g_movementMutex);
		auto& movements = g_apart ? g_movementsShown : g_movements;
		const auto it = movements.find(movementKey(unit));
		if (it == movements.end())
			return std::nullopt;
		// The walk up to the plot it is shown on (all of it, but for a plot it came back to).
		const auto reached = std::ranges::find(it->second.plots.rbegin(), it->second.plots.rend(), std::pair{ x, y });
		if (reached == it->second.plots.rend())
		{
			it->second.plots.clear();
			return std::nullopt;
		}
		Movement out = it->second;
		out.plots.resize(size_t(std::distance(reached, it->second.plots.rend())));
		it->second.plots.erase(it->second.plots.begin(), it->second.plots.begin() + std::ptrdiff_t(out.plots.size()) - 1);
		it->second.seconds = 0;
		// (the plot it is on stays: where the next walk starts)
		return out;
	}

	namespace
	{
		std::mutex g_foundingMutex;
		std::vector<Entities::Founding> g_foundings, g_foundingsShown;
	}

	void Interface::setWorldBuilder(bool bTurnOn)
	{
		if (bTurnOn == m_worldBuilder || Told::looking())
			return;
		// Advanced Start's Begin! button, which the script answers with setWorldBuilder(false): the player is
		// done, told to the game core as every other purchase is (ADVANCEDSTARTACTION_EXIT, which nothing in
		// the core or the scripts sends for a human). It ends the mode (setInAdvancedStart) when it is carried out.
		if (!bTurnOn && m_advancedStart)
		{
			CvMessageControl::getInstance().sendAdvancedStartAction(ADVANCEDSTARTACTION_EXIT, GC.getGame().getActivePlayer(), -1, -1, -1, true);
			return;
		}
		m_worldBuilder = bTurnOn;
		if (bTurnOn)
		{
			m_showBeforeWorldBuilder = m_show;
			// (the original's, logged on Windows: in the WorldBuilder only the minimap stays, bare in its
			// corner, and nothing is selected any more)
			// (in Advanced Start INTERFACE_ADVANCED_START, logged on Windows: the minimap with its buttons and
			// the scores too)
			m_show = m_advancedStart ? INTERFACE_ADVANCED_START : INTERFACE_MINIMAP_ONLY;
			clearSelectionList();
		}
		else
			m_show = m_showBeforeWorldBuilder;
		// Debug mode while the WorldBuilder is up: in the original (seen in Wine, BtS 3.19 + BUG + BULL, backlog
		// #107) CyGame().isDebugMode() is 1 in the WorldBuilder and 0 again after it, so that every
		// city's bar shows what it builds (CvCity::canBeSelected). The game core leaves the cache to
		// the engine (CvGame::updateDebugModeCache, exported, true only with cheats or the
		// WorldBuilder); turned on here, and off again on the way out if it was turned on here.
		CvGame& game = GC.getGame();
		if (bTurnOn)
		{
			if (!m_advancedStart)
				game.updateDebugModeCache();
			// (not in Advanced Start: there the original logs 0)
			m_debugForWorldBuilder = !m_advancedStart && !game.isDebugMode();
			if (m_debugForWorldBuilder)
				game.toggleDebugMode();
		}
		else
		{
			if (m_debugForWorldBuilder)
				game.toggleDebugMode();
			m_debugForWorldBuilder = false;
			game.updateDebugModeCache();
		}
		m_dirty.set();
		try
		{
			// (the tool palettes start afresh each time, as the executable makes them anew)
			auto wb = py::module_::import("oc4wb");
			if (bTurnOn)
				wb.attr("reset")();
			py::module_::import("CvScreensInterface").attr(bTurnOn ? "showWorldBuilderScreen" : "hideWorldBuilderScreen")();
			if (!bTurnOn)
				wb.attr("reset")();
		}
		catch (py::error_already_set& e)
		{
			std::fprintf(stderr, "[oc4core] world builder: %s\n", e.what());
		}
	}

	void Interface::setInAdvancedStart(bool bAdvancedStart)
	{
		if (bAdvancedStart == m_advancedStart)
			return;
		m_advancedStart = bAdvancedStart;
		m_endTurnMessage = m_forcePopup = false; // (nor "Press <ENTER>" over the buying)
		m_dirty.set();
		if (!bAdvancedStart)
			setWorldBuilder(false);
	}

	void Interface::toggleInterface(InterfaceVisibility eHidden)
	{
		if (m_advancedStart)
			return; // (Ctrl+I changes nothing in Advanced Start: logged in the original on Windows)
		// (in the WorldBuilder either key first brings the whole interface back, as the original's on Windows)
		m_show = m_show == eHidden || m_show == INTERFACE_MINIMAP_ONLY ? INTERFACE_SHOW : eHidden;
		m_dirty.set();
	}

	CvPlot* Interface::getMouseOverPlot() { return mouseX >= 0 ? GC.getMap().plot(mouseX, mouseY) : nullptr; }

	namespace
	{
		std::mutex g_siegeMutex;
		std::set<std::pair<int, int>> g_siegeTowers; // owner, unit id
	}

	void Entities::SetSiegeTower(CvUnitEntity* pEntity, bool show)
	{
		if (!pEntity)
			return;
		const CvUnit& unit = *reinterpret_cast<const CvUnit*>(pEntity);
		std::lock_guard lock(g_siegeMutex);
		if (show)
			g_siegeTowers.insert({ unit.getOwner(), unit.getID() });
		else
			g_siegeTowers.erase({ unit.getOwner(), unit.getID() });
	}

	bool Entities::GetSiegeTower(CvUnitEntity* pEntity)
	{
		return pEntity && siegeTower(*reinterpret_cast<const CvUnit*>(pEntity));
	}

	bool Entities::siegeTower(const CvUnit& unit)
	{
		std::lock_guard lock(g_siegeMutex);
		return g_siegeTowers.contains({ unit.getOwner(), unit.getID() });
	}

	void Entities::NotifyEntity(CvUnitEntity* pEntity, MissionTypes eMission)
	{
		if (!pEntity)
			return;
		s_missions[pEntity] = eMission;
		if (eMission == MISSION_DAMAGE)
		{
			std::lock_guard lock(g_damageMutex);
			g_damaged[reinterpret_cast<const CvUnit*>(pEntity)] = std::chrono::steady_clock::now();
		}
		if (eMission == MISSION_FOUND)
		{
			// (its figures as the capture lays a formation out: each art as often as required)
			const CvUnit& unit = *reinterpret_cast<const CvUnit*>(pEntity);
			Founding f;
			f.x = unit.getX(), f.y = unit.getY(), f.owner = unit.getOwner(), f.direction = int(unit.getFacingDirection(false));
			const EraTypes era = CvPlayerAI::getPlayerNonInl(unit.getOwner()).getCurrentEra();
			const int figures = std::clamp(unit.getGroupSize(), 1, 12), definitions = unit.getGroupDefinitions();
			std::vector<int> art;
			for (int d = 0; d < definitions; ++d)
				for (int r = 0; r < unit.getUnitGroupRequired(d) && int(art.size()) < figures; ++r)
					art.push_back(d);
			for (int k = int(art.size()); definitions > 0 && k < figures; ++k)
				art.push_back(k % definitions);
			for (const int d : art)
				if (const CvArtInfoUnit* info = unit.getArtInfo(d, era))
					f.figures.push_back(info);
			f.at = std::chrono::steady_clock::now();
			std::lock_guard lock(g_foundingMutex);
			g_foundings.push_back(std::move(f));
		}
	}

	std::vector<Entities::Founding> Entities::foundings()
	{
		const auto now = std::chrono::steady_clock::now();
		std::lock_guard lock(g_foundingMutex);
		auto& foundings = g_apart ? g_foundingsShown : g_foundings;
		std::erase_if(foundings, [&](const Founding& f) { return now - f.at > std::chrono::seconds(6); });
		return foundings;
	}

	namespace
	{
		std::mutex g_battleMutex;
		std::vector<Entities::Battle> g_battles, g_battlesShown;
		uint64_t g_battleSerial = 0;
		std::chrono::steady_clock::time_point g_lastSlice{};

		std::chrono::steady_clock::time_point battleEnd(const Entities::Battle& b)
		{
			return b.start + std::chrono::milliseconds(int(1000 * render::kBattleSliceSeconds * float(b.slices + b.held)) + 500);
		}
	}

	namespace
	{
		std::mutex g_actionMutex;
		std::vector<Entities::Action> g_actions, g_actionsShown;
	}

	std::vector<Entities::Action> Entities::actions()
	{
		const auto now = std::chrono::steady_clock::now();
		std::lock_guard lock(g_actionMutex);
		auto& actions = g_apart ? g_actionsShown : g_actions;
		std::erase_if(actions, [&](const Action& a) { return std::chrono::duration<float>(now - a.start).count() > a.seconds + 1; });
		return actions;
	}

	void Entities::setApart(bool on) { g_apart = on; }
	bool Entities::apart() { return g_apart; }

	Entities::Seen Entities::takeSeen()
	{
		Seen seen;
		{
			std::lock_guard lock(g_movementMutex);
			for (const uint64_t key : std::exchange(g_walked, {}))
				if (const auto it = g_movements.find(key); it != g_movements.end())
				{
					seen.walks.push_back(it->second);
					it->second.plots.erase(it->second.plots.begin(), it->second.plots.end() - 1); // (where the next walk starts)
					it->second.seconds = 0;
				}
		}
		{
			std::lock_guard lock(g_battleMutex);
			seen.battles = std::exchange(g_battles, {});
		}
		{
			std::lock_guard lock(g_actionMutex);
			seen.actions = std::exchange(g_actions, {});
		}
		std::lock_guard lock(g_foundingMutex);
		seen.foundings = std::exchange(g_foundings, {});
		return seen;
	}

	void Entities::show(Seen seen)
	{
		const auto now = std::chrono::steady_clock::now();
		{
			std::lock_guard lock(g_movementMutex);
			for (Movement& w : seen.walks)
			{
				Movement& m = (g_apart ? g_movementsShown : g_movements)[movementKey(w.unit)];
				m.unit = w.unit;
				m.seconds = w.seconds;
				for (const auto& plot : w.plots)
					if (m.plots.empty() || m.plots.back() != plot)
						m.plots.push_back(plot);
				if (m.plots.size() > 32) // (as updateEnemyGlow's)
					m.plots.erase(m.plots.begin(), m.plots.end() - 32);
			}
		}
		{
			std::lock_guard lock(g_battleMutex);
			for (Battle& b : seen.battles)
			{
				b.start = g_lastSlice = now;
				b.serial = ++g_battleSerial;
				(g_apart ? g_battlesShown : g_battles).push_back(std::move(b));
			}
		}
		{
			std::lock_guard lock(g_actionMutex);
			for (Action& a : seen.actions)
			{
				a.start = now;
				(g_apart ? g_actionsShown : g_actions).push_back(std::move(a));
			}
		}
		std::lock_guard lock(g_foundingMutex);
		for (Founding& f : seen.foundings)
		{
			f.at = now;
			(g_apart ? g_foundingsShown : g_foundings).push_back(std::move(f));
		}
	}

	namespace
	{
		std::atomic<unsigned> g_shownMissions{ 0 };
		Interface* g_heldFightUi = nullptr; // (the game's thread only: Interface::noteQuickFight's while its fight is told)
	}

	unsigned Entities::shownMissions() { return g_shownMissions; }

	void Entities::AddMission(const CvMissionDefinition* pDefinition)
	{
		++g_shownMissions;
		// (a battle or surrender shown: the fight told as it began was not a quick one; added in the
		// same CvUnit::updateCombat call, before the main loop shows anything of it)
		if (Interface* ui = g_heldFightUi)
			ui->fightShownAsBattle();
		struct Over
		{
			~Over() { Told::over(); }
		} over;
		if (!pDefinition)
			return;
		if (pDefinition->getMissionType() == MISSION_SURRENDER)
		{
			// (CvUnit::updateCombat: its mission time is the combat timer before the surrender's is set,
			// so the length is the mission's own, MISSION_SURRENDER's iTime: 10 updates, 2.5 s in Wine)
			const CvUnit* attacker = pDefinition->getUnit(BATTLE_UNIT_ATTACKER);
			const CvUnit* defender = pDefinition->getUnit(BATTLE_UNIT_DEFENDER);
			if (!attacker || !defender)
				return;
			Battle b;
			b.attacker = attacker->getIDInfo(), b.defender = defender->getIDInfo();
			b.hides[0] = attacker->getUnitInfo().isHiddenNationality(), b.hides[1] = defender->getUnitInfo().isHiddenNationality();
			b.attackerX = attacker->getX(), b.attackerY = attacker->getY(), b.defenderX = defender->getX(), b.defenderY = defender->getY();
			b.surrender = true;
			b.slices = std::max(1, GC.getMissionInfo(MISSION_SURRENDER).getTime());
			b.start = std::chrono::steady_clock::now();
			std::lock_guard lock(g_battleMutex);
			b.serial = ++g_battleSerial;
			g_battles.push_back(std::move(b));
			if (std::getenv("OC4_PLAY_LOG"))
				std::printf("  surrender %llu: %d slices\n", static_cast<unsigned long long>(g_battleSerial), g_battles.back().slices);
			return;
		}
		if (const MissionTypes m = pDefinition->getMissionType(); m != MISSION_BEGIN_COMBAT)
		{
			// (the missions the units act out)
			if (m != MISSION_PILLAGE && m != MISSION_BOMBARD && m != MISSION_RANGE_ATTACK && m != MISSION_AIRSTRIKE && m != MISSION_AIRBOMB &&
				m != MISSION_PARADROP && m != MISSION_RECON && m != MISSION_NUKE && m != MISSION_CAPTURED)
				return;
			const CvUnit* unit = pDefinition->getUnit(BATTLE_UNIT_ATTACKER);
			if (!unit)
				return;
			Action a;
			a.unit = unit->getIDInfo();
			a.mission = m == MISSION_PILLAGE ? 1 : m == MISSION_CAPTURED ? 3 : 2; // (the way it acts: render::UnitView::action)
			const CvPlot* target = pDefinition->getPlot();
			a.targetX = target ? target->getX() : unit->getX();
			a.targetY = target ? target->getY() : unit->getY();
			if (const int event = GC.getMissionInfo(m).getEntityEvent(); event >= 0 && event < GC.getNumEntityEventInfos())
				if (const EffectTypes e = GC.getEntityEventInfo(EntityEventTypes(event)).getEffectType(0); e >= 0 && e < GC.getNumEffectInfos())
					a.effect = GC.getEffectInfo(e).getType();
			a.seconds = std::clamp(pDefinition->getMissionTime() * render::kBattleSliceSeconds, 0.6f, 6.0f);
			if (unit->getDomainType() == DOMAIN_AIR)
				a.seconds = std::max(a.seconds, 3.0f); // (flown there and back: render::MapView's flight)
			a.start = std::chrono::steady_clock::now();
			if (std::getenv("OC4_PLAY_LOG"))
				std::printf("  action %d of unit %d: %.2fs at %d,%d%s%s\n", a.mission, a.unit.iID, a.seconds, a.targetX, a.targetY, a.effect.empty() ? "" : ", ", a.effect.c_str());
			// (a plane intercepted: the interceptor shoots at it over the plot it flies to, a SAM its
			// missile; a plane flies there as to a strike)
			const CvUnit* interceptor = (m == MISSION_AIRSTRIKE || m == MISSION_PARADROP) ? pDefinition->getUnit(BATTLE_UNIT_DEFENDER) : nullptr;
			std::lock_guard lock(g_actionMutex);
			if (interceptor && interceptor != unit)
			{
				a.mission = 5; // (it is shot at on its way: it strikes nothing)
				Action i = a;
				i.unit = interceptor->getIDInfo();
				i.mission = interceptor->getDomainType() == DOMAIN_AIR ? 6 : 4;
				i.effect.clear();
				if (std::getenv("OC4_PLAY_LOG"))
					std::printf("  intercepted by unit %d (%s)\n", i.unit.iID, i.mission == 4 ? "from the ground" : "in the air");
				g_actions.push_back(std::move(i));
			}
			g_actions.push_back(std::move(a));
			return;
		}
		const auto& def = *static_cast<const CvBattleDefinition*>(pDefinition);
		const CvUnit* attacker = def.getUnit(BATTLE_UNIT_ATTACKER);
		const CvUnit* defender = def.getUnit(BATTLE_UNIT_DEFENDER);
		if (!attacker || !defender)
			return;
		Battle b;
		b.attacker = attacker->getIDInfo(), b.defender = defender->getIDInfo();
		b.hides[0] = attacker->getUnitInfo().isHiddenNationality(), b.hides[1] = defender->getUnitInfo().isHiddenNationality();
		b.attackerX = attacker->getX(), b.attackerY = attacker->getY(), b.defenderX = defender->getX(), b.defenderY = defender->getY();
		// (CvUnit::collateralCombat damaged others there just now: each told its entity so)
		if (const CvPlot* at = defender->plot())
		{
			const auto now = std::chrono::steady_clock::now();
			std::lock_guard lock(g_damageMutex);
			for (int i = 0; i < at->getNumUnits(); ++i)
				if (const CvUnit* u = at->getUnitByIndex(i); u && u != defender)
					if (const auto it = g_damaged.find(u); it != g_damaged.end() && now - it->second < std::chrono::milliseconds(50))
						++b.collateral;
			g_damaged.clear();
		}
		for (int i = 0; i < def.getNumBattleRounds(); ++i)
		{
			const CvBattleRound& r = def.getBattleRound(i);
			Battle::Round& round = b.rounds.emplace_back();
			round.ranged = r.isRangedRound();
			for (int side = 0; side < BATTLE_UNIT_COUNT; ++side)
			{
				round.killed[side] = r.getNumKilled(BattleUnitTypes(side));
				round.alive[side] = r.getNumAlive(BattleUnitTypes(side));
			}
		}
		for (int side = 0; side < BATTLE_UNIT_COUNT; ++side)
			b.firstStrikes[side] = def.getFirstStrikes(BattleUnitTypes(side));
		// (its length in the DLL's updates: the combat timer it set, as the mission time says at
		// Utility::getSecsPerTurn's 1 second a turn)
		b.slices = std::max(1, int(std::lround(def.getMissionTime() / 1.0f)));
		// (a battle a lone figure loses, a vehicle's or a ship's, is shown a slice longer, its wreck
		// standing still after its death clip: seen in Wine, the lengths against the slices planned,
		// within 0.07 s in seven battles lost by formations (fm-cb01, cb02, cb03, cb05, cb11, cb12,
		// cb16) and 0.14 to 0.20 s over in all four lost by one figure (fm-cb13 an armor, cb15 a tank,
		// cb19 a trireme, cb20 a frigate); in cb15 the tank's fire stops at its clip's end, 9.73 s,
		// and the battle ends at 9.97 s. The rule is inferred: the SDK's planBattle has no such turn.
		// The game core's updates wait for it: see battleWait.)
		for (int side = 0; side < BATTLE_UNIT_COUNT; ++side)
			if (!b.rounds.empty() && b.rounds.back().alive[side] == 0 && b.rounds.front().alive[side] + b.rounds.front().killed[side] == 1)
				b.held = 1;
		b.start = std::chrono::steady_clock::now();
		std::lock_guard lock(g_battleMutex);
		// (its first update a slice from now, not at once: the timer's last one, which ends the battle
		// and takes the dead away, then falls at its end, as in Wine, where a tank killed in a battle
		// of 20 slices goes 5.2 s after the battle began (fm-cb15), not 19 slices after)
		g_lastSlice = b.start;
		b.serial = ++g_battleSerial;
		g_battles.push_back(std::move(b));
		if (std::getenv("OC4_PLAY_LOG"))
			std::printf("  battle %llu: %zu rounds (%d ranged), %d slices, first strikes %d/%d\n", static_cast<unsigned long long>(g_battleSerial),
				g_battles.back().rounds.size(), def.getNumRangedRounds(), g_battles.back().slices, g_battles.back().firstStrikes[0], g_battles.back().firstStrikes[1]);
	}

	std::vector<Entities::Battle> Entities::battles()
	{
		const auto now = std::chrono::steady_clock::now();
		std::lock_guard lock(g_battleMutex);
		auto& battles = g_apart ? g_battlesShown : g_battles;
		std::erase_if(battles, [&](const Battle& b) { return now > battleEnd(b); });
		// (a new battle's clock starts when it is first taken for drawing, not where the game core
		// planned it: the rest of that game update, 0.04 to 0.1 s, would otherwise be gone from
		// the run-up before its first frame. Seen in Wine, fm-cb02-axe-spear-hold30: the picture
		// stands still about 0.2 s as the battle begins (4.93 to 5.13 s), then the attackers run
		// up from where they stood; ours showed them 40% of the way in on the first frame)
		for (Battle& b : battles)
			if (!b.shown)
			{
				b.shown = true;
				b.start = g_lastSlice = now;
			}
		return battles;
	}

	namespace
	{
		std::atomic<bool> g_fightCameraAttack{ false }, g_fightCameraDefence{ false }, g_fightMayHold{ false }, g_fightShowing{ false }, g_fightTravelling{ false };
	}

	void Entities::setFightCamera(bool attack, bool defence, bool mayHold)
	{
		g_fightCameraAttack = attack, g_fightCameraDefence = defence, g_fightMayHold = mayHold;
	}

	bool Entities::fightCameraAttack() { return g_fightCameraAttack; }
	bool Entities::fightCameraDefence() { return g_fightCameraDefence; }
	bool Entities::fightMayHold() { return g_fightMayHold; }

	void Entities::setFightShowing(bool on) { g_fightShowing = on; }
	void Entities::setFightTravelling(bool on) { g_fightTravelling = on; }
	bool Entities::fightTravelling() { return g_fightTravelling; }
	bool Entities::fightHeld() { return g_fightShowing; }

	bool Entities::battleWait()
	{
		// (never over the network: every player's game would wait for this one; there only the
		// picture waits)
		if (g_fightShowing && g_fightMayHold)
			return true;
		const auto now = std::chrono::steady_clock::now();
		std::lock_guard lock(g_battleMutex);
		std::erase_if(g_battles, [&](const Battle& b) { return now > battleEnd(b); });
		if (g_battles.empty())
			return false;
		const auto slice = std::chrono::milliseconds(int(1000 * render::kBattleSliceSeconds));
		if (now - g_lastSlice < slice)
			return true;
		// (a battle shown longer: the game core's updates that end it, which take the dead unit
		// away, wait until it is over as shown. Logged: it is gone after the update a slice
		// before the planned end, about 4.85 s into a battle of 20 slices.)
		for (const Battle& b : g_battles)
			if (b.held > 0 && now >= b.start + slice * (b.slices - 1) && now < b.start + slice * (b.slices + b.held))
				return true;
		g_lastSlice = now;
		return false;
	}

	bool Entities::resting(const CvUnit& unit)
	{
		if (!unit.isWaiting())
			return false;
		const auto it = s_missions.find(&unit);
		if (it == s_missions.end())
			return true;
		return it->second == MISSION_FORTIFY || it->second == MISSION_SLEEP || it->second == MISSION_SENTRY || it->second == MISSION_HEAL;
	}

	int Entities::restingEvent(const CvUnit& unit)
	{
		if (!unit.isWaiting())
			return -1;
		const auto it = s_missions.find(&unit);
		return it == s_missions.end() || it->second < 0 || it->second >= GC.getNumMissionInfos() ? -1 : int(GC.getMissionInfo(it->second).getEntityEvent());
	}

	// ---------------------------------------------------------------- cities

	namespace
	{
		CvCity* cityOf(const IDInfo& info)
		{
			if (info.eOwner < 0 || info.eOwner >= GC.getMAX_PLAYERS())
				return nullptr;
			return CvPlayerAI::getPlayerNonInl(info.eOwner).getCity(info.iID);
		}
	}

	// The bits as the original sets them (asked in Wine with CyInterface().isDirty after each kind of
	// selection, testgames/shots/adv-select). CityScreen_DIRTY_BIT only for the city screen itself: the
	// main interface answers it by having the domestic advisor drawn anew, so a click on a city in the
	// advisor's table would otherwise take away the table's sorting and the row a Shift click starts from.
	void Interface::selectionChanged()
	{
		for (const InterfaceDirtyBits bit : { SelectionButtons_DIRTY_BIT, InfoPane_DIRTY_BIT, PlotListButtons_DIRTY_BIT, CitizenButtons_DIRTY_BIT,
				 SelectionCamera_DIRTY_BIT, Help_DIRTY_BIT, MiscButtons_DIRTY_BIT, ColoredPlots_DIRTY_BIT })
			m_dirty[bit] = true;
		if (isCityScreenUp())
			m_dirty[CityScreen_DIRTY_BIT] = true;
	}

	void Interface::cityScreenChanged(bool wasUp)
	{
		if (wasUp && !isCityScreenUp())
		{
			for (const IDInfo& id : m_citiesShown)
				if (CvCity* c = cityOf(id); c && c->getOwner() == id.eOwner)
					c->updateSelectedCity(true);
			m_citiesShown.clear();
		}
		// (the coloured plots too: the city's worked plots are circled only while its screen is up,
		// and the city may have been selected already, by the first click of a double click on its
		// bar, so the selection alone does not say they changed)
		if (isCityScreenUp() != wasUp)
			for (const InterfaceDirtyBits bit : { CityScreen_DIRTY_BIT, PercentButtons_DIRTY_BIT, ResearchButtons_DIRTY_BIT, GameData_DIRTY_BIT, Score_DIRTY_BIT, ColoredPlots_DIRTY_BIT })
				m_dirty[bit] = true;
	}

	void Interface::selectCity(CvCity* pNewValue, bool /*bTestProduction*/)
	{
		const bool wasUp = isCityScreenUp();
		const bool same = wasUp && pNewValue && m_cities.getLength() == 1 && getHeadSelectedCity() == pNewValue;
		if (wasUp)
			m_citiesShown.push_back(getHeadSelectedCity()->getIDInfo());
		m_cities.clear();
		if (pNewValue)
		{
			leaveInterfaceMode(); // (as the original's: a city selected ends Go To)
			// The selected units stay selected under the city's screen, as the original's (seen in
			// Wine: CyInterface().selectCity with a warrior selected, its head still the warrior).
			// They take no orders there: CvGame::canHandleAction refuses a unit's action while a
			// city is selected, and the screen's clicks are the city's (main.cpp).
			m_cities.insertAtEnd(pNewValue->getIDInfo());
			m_cityScreen = true;
			lookAtX = pNewValue->getX();
			lookAtY = pNewValue->getY();
		}
		if (!same)
			selectionChanged();
		cityScreenChanged(wasUp);
	}

	void Interface::selectLookAtCity(bool bAdd)
	{
		const PlayerTypes me = GC.getGame().getActivePlayer();
		const int x = cameraPlotX, y = cameraPlotY;
		if (me == NO_PLAYER || x < 0 || y < 0)
			return;
		CvMap& map = GC.getMap();
		const int width = map.getGridWidth(), height = map.getGridHeight();
		const bool wrapX = map.isWrapX(), wrapY = map.isWrapY();
		// (CvGameCoreUtils' plotDistance: the longer of the two steps and half the shorter)
		const auto distance = [&](int cx, int cy) {
			int dx = std::abs(cx - x), dy = std::abs(cy - y);
			if (wrapX)
				dx = std::min(dx, width - dx);
			if (wrapY)
				dy = std::min(dy, height - dy);
			return std::max(dx, dy) + std::min(dx, dy) / 2;
		};
		CvCity* nearest = nullptr;
		int best = 0;
		int loop = 0;
		const CvPlayer& player = CvPlayerAI::getPlayerNonInl(me);
		for (CvCity* city = player.firstCity(&loop); city; city = player.nextCity(&loop))
			if (const int d = distance(city->getX(), city->getY()); !nearest || d < best)
			{
				nearest = city;
				best = d;
			}
		if (!nearest)
			return;
		if (bAdd)
		{
			clearSelectedCities();
			addSelectedCity(nearest, false);
		}
		else
			selectCity(nearest, false);
	}

	void Interface::addSelectedCity(CvCity* pNewValue, bool bToggle)
	{
		if (!pNewValue)
			return;
		for (CLLNode<IDInfo>* n = m_cities.head(); n; n = m_cities.next(n))
			if (n->m_data.eOwner == pNewValue->getOwner() && n->m_data.iID == pNewValue->getID())
			{
				if (bToggle)
					m_cities.deleteNode(n);
				selectionChanged();
				return;
			}
		m_cities.insertAtEnd(pNewValue->getIDInfo());
		selectionChanged();
	}

	void Interface::clearSelectedCities()
	{
		const bool wasUp = isCityScreenUp();
		const bool had = m_cities.getLength() > 0;
		if (wasUp)
			m_citiesShown.push_back(getHeadSelectedCity()->getIDInfo());
		m_cities.clear();
		m_cityScreen = false;
		if (had)
			selectionChanged();
		cityScreenChanged(wasUp);
	}

	bool Interface::isCitySelected(CvCity* pCity)
	{
		for (CLLNode<IDInfo>* n = m_cities.head(); pCity && n; n = m_cities.next(n))
			if (n->m_data.eOwner == pCity->getOwner() && n->m_data.iID == pCity->getID())
				return true;
		return false;
	}

	CvCity* Interface::getHeadSelectedCity()
	{
		// Cities lost since are dropped on the way.
		while (CLLNode<IDInfo>* n = m_cities.head())
		{
			if (CvCity* c = cityOf(n->m_data); c && c->getOwner() == n->m_data.eOwner)
				return c;
			m_cities.deleteNode(n);
		}
		m_cityScreen = false;
		return nullptr;
	}

	void Interface::lookAtCityOffset(int iCity)
	{
		const PlayerTypes active = GC.getGame().getActivePlayer();
		if (active == NO_PLAYER || m_quietFocus)
			return;
		if (const CvCity* city = CvPlayerAI::getPlayerNonInl(active).getCity(iCity))
		{
			lookAtX = city->getX();
			lookAtY = city->getY();
		}
	}

	void Interface::lookAtCityBuilding(int iCity)
	{
		// As the original, seen in Wine (testgames/shots/wine-films/fm-rl01-confucianism-hold36,
		// its camera log): as the movie's screen comes up the camera jumps from zoom 0.200 to 0.096
		// (CyCamera.GetZoom), an eye distance of 5.1 plots (oc4-film.sh's table of the original's
		// zooms), and the city shows at 17% of the view's width and 46% of its height (x 265 of
		// 1600, y 415 of 900), left of the window. The look-at point that puts it there, 1 plot
		// east and 0.4 north of the city, is measured on OpenCiv4's view at that distance (the
		// look-at plot drawn at x 790, y 330; a plot east moves the city 480 px left, a plot
		// north 210 px down), not documented.
		constexpr float kDistance = 5.1f, kRight = 1.0f, kUp = 0.4f;
		const PlayerTypes active = GC.getGame().getActivePlayer();
		if (active == NO_PLAYER || m_quietFocus)
			return;
		if (const CvCity* city = CvPlayerAI::getPlayerNonInl(active).getCity(iCity))
		{
			lookAtPointX = float(city->getX()) + 0.5f + kRight;
			lookAtPointY = float(city->getY()) + 0.5f + kUp;
			lookAtBattleZoom = false;
			lookAtJumpDistance = kDistance;
		}
	}

	bool Interface::canHandleAction(int iAction, CvPlot* pPlot, bool bTestVisible)
	{
		return iAction >= 0 && iAction < GC.getNumActionInfos() && GC.getGame().canHandleAction(iAction, pPlot, bTestVisible);
	}

	bool Interface::canDoInterfaceMode(InterfaceModeTypes eInterfaceMode, CvSelectionGroup* pSelectionGroup)
	{
		return eInterfaceMode != NO_INTERFACEMODE && pSelectionGroup && pSelectionGroup->canDoInterfaceMode(eInterfaceMode);
	}

	// ---------------------------------------------------------------- popups

	void Interface::addPopup(CvPopupInfo* pInfo, PlayerTypes ePlayer, bool bImmediate, bool bFront)
	{
		if (!pInfo)
			return;
		notePopup(pInfo, int(ePlayer));
		// (the game goes on by itself, the AI in the player's place: a wonder's movie, a tech's splash would hold it up)
		// (who referees and watches has one window of their own, which the game's menu makes way for)
		if (Told::looking() && pInfo->getButtonPopupType() == BUTTONPOPUP_MAIN_MENU)
			refereeMenu = true;
		if (gDLL->GetAutorun() || Told::looking())
		{
			delete pInfo;
			return;
		}
		const PlayerTypes player = ePlayer == NO_PLAYER ? GC.getGame().getActivePlayer() : ePlayer;
		if (std::getenv("OC4_PLAY_LOG"))
			std::printf("  popup %d queued for player %d\n", int(pInfo->getButtonPopupType()), int(player));
		if (Told::referee() && (player == NO_PLAYER || Told::popup(player, *pInfo, bFront)))
		{
			delete pInfo;
			return;
		}
		// The player's list is what a save keeps of the popups not yet shown.
		if (!bImmediate || Told::referee())
		{
			CvPlayerAI::getPlayerNonInl(player).addPopup(pInfo, bFront);
			return;
		}
		m_queued.push_front({ pInfo, player, nullptr, true });
	}

	void Interface::showDetails(bool bPasswordOnly)
	{
		CvPopupInfo* const info = new CvPopupInfo(BUTTONPOPUP_DETAILS);
		info->setOption1(bPasswordOnly); // (launchDetailsPopup: the civ's password alone, when it has none yet)
		addPopup(info, GC.getGame().getActivePlayer(), true, false);
	}

	void Interface::showAdminDetails()
	{
		addPopup(new CvPopupInfo(BUTTONPOPUP_ADMIN), GC.getGame().getActivePlayer(), true, false);
	}

	bool Interface::isPopupQueued()
	{
		const PlayerTypes active = GC.getGame().getActivePlayer();
		if (Told::looking()) // (they are the players')
			return false;
		return !m_queued.empty() || (active != NO_PLAYER && !CvPlayerAI::getPlayerNonInl(active).getPopups().empty());
	}

	void Interface::queuePopup(Popup popup, bool front)
	{
		if (gDLL->GetAutorun() || Told::looking()) // (as addPopup's)
			return;
		Queued q{ nullptr, popup.player == NO_PLAYER ? GC.getGame().getActivePlayer() : popup.player, std::make_unique<Popup>(std::move(popup)) };
		q.ready->player = q.player;
		if (std::getenv("OC4_PLAY_LOG"))
			std::printf("  script popup %d queued for player %d\n", q.ready->python, int(q.player));
		if (front)
			m_queued.push_front(std::move(q));
		else
			m_queued.push_back(std::move(q));
	}

	void Interface::getDisplayedButtonPopups(CvPopupQueue& infos)
	{
		// (the game's menu, and its "are you sure", are not part of the game: a save made from it
		// does not bring it back)
		if (m_popup && m_popup->info && m_popup->info->getButtonPopupType() != BUTTONPOPUP_MAIN_MENU &&
			m_popup->info->getButtonPopupType() != BUTTONPOPUP_CONFIRM_MENU)
			infos.push_back(m_popup->info);
	}

	void Interface::beforeReplaced()
	{
		m_lastSelectedId = m_lastSelected ? std::optional(m_lastSelected->getIDInfo()) : std::nullopt;
		m_lastSelected = nullptr;
		m_gotoPlot = nullptr; // (asked for again as the mouse moves)
	}

	Interface::Aside Interface::aside()
	{
		Aside a{ lookAtX, lookAtY, m_endTurnCounter, m_cycleSelectionCounter, lookAtPointX, lookAtPointY, lookAtJumpDistance, lookAtBattleZoom, releaseCamera, m_endTurnMessage, m_forcePopup,
			m_hasMovedUnit, m_combatFocus, m_cityScreen, m_interfaceMode, m_show, {}, m_heldFight };
		for (CLLNode<IDInfo>* n = m_cities.head(); n; n = m_cities.next(n))
			a.cities.push_back(n->m_data);
		return a;
	}

	void Interface::takeBack(const Aside& before)
	{
		lookAtX = before.lookAtX, lookAtY = before.lookAtY, lookAtPointX = before.lookAtPointX, lookAtPointY = before.lookAtPointY;
		lookAtJumpDistance = before.lookAtJumpDistance, lookAtBattleZoom = before.lookAtBattleZoom, releaseCamera = before.releaseCamera;
		m_endTurnCounter = before.endTurnCounter, m_cycleSelectionCounter = before.cycleSelectionCounter, m_endTurnMessage = before.endTurnMessage, m_forcePopup = before.forcePopup;
		m_hasMovedUnit = before.hasMovedUnit, m_combatFocus = before.combatFocus, m_interfaceMode = before.mode, m_show = before.show;
		m_heldFight = before.heldFight;
		m_focusAttacker.reset();
		if (m_selection.getLength() > 0) // (who watches selects no units)
			clearSelectionList();
		m_citiesShown.clear();
		m_cities.clear();
		for (const IDInfo& id : before.cities) // (one taken or razed meanwhile is not looked at any more)
			if (const CvCity* c = cityOf(id); c && c->getOwner() == id.eOwner)
				m_cities.insertAtEnd(id);
		m_cityScreen = before.cityScreen && m_cities.getLength() > 0;
		if (before.cityScreen && !m_cityScreen)
		{
			selectionChanged();
			m_dirty.set();
		}
	}

	void Interface::afterReplaced()
	{
		if (m_lastSelectedId)
			m_lastSelected = unitOf(*m_lastSelectedId);
		m_lastSelectedId.reset();
		bool lost = false;
		for (CLLNode<IDInfo>* n = m_selection.head(); n;)
			if (unitOf(n->m_data))
				n = m_selection.next(n);
			else
			{
				n = m_selection.deleteNode(n);
				lost = true;
			}
		const bool wasUp = m_cityScreen;
		std::erase_if(m_citiesShown, [](const IDInfo& id) { return !cityOf(id); });
		for (CLLNode<IDInfo>* n = m_cities.head(); n;)
			if (const CvCity* c = cityOf(n->m_data); c && c->getOwner() == n->m_data.eOwner)
				n = m_cities.next(n);
			else
				n = m_cities.deleteNode(n);
		if (lost)
		{
			leaveInterfaceMode();
			if (m_selection.getLength() == 0)
				setCycleSelectionCounter(1); // (the next unit that waits for orders)
		}
		getHeadSelectedCity(); // (none left: its screen goes)
		cityScreenChanged(wasUp);
		m_dirty.set();
	}

	void Interface::endGame()
	{
		m_exiting = false;
		{
			std::lock_guard lock(m_shownMutex);
			m_shown.clear();
			m_places.clear();
			m_waiting.clear();
			m_forcedForFight.clear();
		}
		m_minimapBase.clear();
		m_selection.clear();
		m_gotoPlot = nullptr;
		m_lastSelected = nullptr;
		m_endTurnMessage = m_hasMovedUnit = m_forcePopup = false;
		m_endTurnCounter = m_cycleSelectionCounter = 0;
		m_combatFocus = false;
		m_focusAttacker.reset();
		clearQueuedPopups();
		closePopup();
		m_quietFocus = false;
		m_interfaceMode = INTERFACEMODE_SELECTION;
		m_dirty.set();
		m_show = INTERFACE_SHOW;
		m_worldBuilder = m_advancedStart = false;
		m_debugForWorldBuilder = false; // (the next game's core starts out of debug mode)
		m_showBeforeWorldBuilder = INTERFACE_SHOW;
		m_cities.clear();
		m_citiesShown.clear();
		m_cityScreen = false;
		lookAtX = lookAtY = -1;
		lookAtPointX = lookAtPointY = -1;
		lookAtBattleZoom = false;
		lookAtBattleDirX = 0;
		m_heldFight = false;
		releaseCamera = false;
		mouseX = mouseY = -1;
		mouseLeft = mouseRight = mouseOverMap = false;
		techSplash = false;
		turnLogRequest.store(TurnLog::None);
		Entities::endGame();
	}

	void Interface::clearQueuedPopups()
	{
		for (const Queued& q : m_queued)
			delete q.info;
		m_queued.clear();
	}

	void Interface::popupSetHeaderString(CvPopup* pPopup, CvWString szText, uint)
	{
		if (pPopup)
			popupOf(pPopup)->header = szText;
	}

	void Interface::popupSetBodyString(CvPopup* pPopup, CvWString szText, uint, char*, CvWString szHelpText)
	{
		if (pPopup)
			popupOf(pPopup)->items.push_back({ .kind = Popup::Item::Kind::Text, .text = szText, .help = szHelpText });
	}

	void Interface::popupLaunch(CvPopup* pPopup, bool bCreateOkButton, PopupStates, int)
	{
		if (!pPopup)
			return;
		popupOf(pPopup)->launched = true;
		popupOf(pPopup)->okButton = bCreateOkButton;
	}

	void Interface::popupAddDDS(CvPopup* pPopup, const char* szIconFilename, int iWidth, int iHeight, CvWString szHelpText)
	{
		if (pPopup && szIconFilename)
			popupOf(pPopup)->items.push_back({ .kind = Popup::Item::Kind::Image, .help = szHelpText, .icon = szIconFilename, .width = iWidth, .height = iHeight });
	}

	void Interface::popupAddSeparator(CvPopup* pPopup, int)
	{
		if (pPopup)
			popupOf(pPopup)->items.push_back({ .kind = Popup::Item::Kind::Separator });
	}

	void Interface::popupCreateEditBox(CvPopup* pPopup, CvWString szDefaultString, WidgetTypes, CvWString szHelpText, int iGroup, PopupControlLayout,
		unsigned int, unsigned int)
	{
		if (pPopup)
			popupOf(pPopup)->items.push_back({ .kind = Popup::Item::Kind::Edit, .text = szDefaultString, .help = szHelpText, .group = iGroup });
	}

	void Interface::popupAddGenericButton(CvPopup* pPopup, CvWString szText, const char* szIcon, int iButtonId, WidgetTypes eWidgetType, int iData1,
		int iData2, bool bOption, PopupControlLayout, unsigned int uiFlags)
	{
		if (!pPopup)
			return;
		Popup::Item b{ .kind = Popup::Item::Kind::Button, .text = szText, .icon = szIcon ? szIcon : "", .id = iButtonId, .flags = uiFlags };
		b.widget.m_iData1 = iData1;
		b.widget.m_iData2 = iData2;
		b.widget.m_bOption = bOption;
		b.widget.m_eWidgetType = eWidgetType;
		popupOf(pPopup)->items.push_back(std::move(b));
	}

	void Interface::popupCreateRadioButtons(CvPopup* pPopup, int iNumButtons, int iGroup, WidgetTypes, PopupControlLayout)
	{
		for (int i = 0; pPopup && i < iNumButtons; ++i)
			popupOf(pPopup)->items.push_back({ .kind = Popup::Item::Kind::Radio, .id = i, .group = iGroup, .checked = i == 0 });
	}

	void Interface::popupSetRadioButtonText(CvPopup* pPopup, int iRadioButtonID, CvWString szText, int iGroup, CvWString szHelpText)
	{
		if (pPopup)
			for (Popup::Item& item : popupOf(pPopup)->items)
				if (item.kind == Popup::Item::Kind::Radio && item.group == iGroup && item.id == iRadioButtonID)
				{
					item.text = szText;
					item.help = szHelpText;
				}
	}

	void Interface::popupCreateCheckBoxes(CvPopup* pPopup, int iNumBoxes, int iGroup, WidgetTypes, PopupControlLayout)
	{
		for (int i = 0; pPopup && i < iNumBoxes; ++i)
			popupOf(pPopup)->items.push_back({ .kind = Popup::Item::Kind::Check, .id = i, .group = iGroup });
	}

	void Interface::popupSetCheckBoxText(CvPopup* pPopup, int iCheckBoxID, CvWString szText, int iGroup, CvWString szHelpText)
	{
		if (pPopup)
			for (Popup::Item& item : popupOf(pPopup)->items)
				if (item.kind == Popup::Item::Kind::Check && item.group == iGroup && item.id == iCheckBoxID)
				{
					item.text = szText;
					item.help = szHelpText;
				}
	}

	void Interface::popupSetCheckBoxState(CvPopup* pPopup, int iCheckBoxID, bool bChecked, int iGroup)
	{
		if (pPopup)
			for (Popup::Item& item : popupOf(pPopup)->items)
				if (item.kind == Popup::Item::Kind::Check && item.group == iGroup && item.id == iCheckBoxID)
					item.checked = bChecked;
	}

	void Interface::popupSetAsCancelled(CvPopup* pPopup)
	{
		if (pPopup)
			popupOf(pPopup)->cancelled = true;
	}

	bool Interface::popupIsDying(CvPopup* pPopup) { return pPopup && popupOf(pPopup)->cancelled; }

	void Interface::closePopup()
	{
		if (m_popup)
			delete m_popup->info;
		m_popup.reset();
	}

	namespace
	{
		// Popups of the multiplayer game and its administration: not here (the game menu, its
		// confirmations, the game's details and the scripts' screens are).
		bool launchable(ButtonPopupTypes type)
		{
			switch (type)
			{
			case BUTTONPOPUP_DIPLOMACY:
			case BUTTONPOPUP_ADDBUDDY:
			case BUTTONPOPUP_FORCED_DISCONNECT:
			case BUTTONPOPUP_PITBOSS_DISCONNECT:
			case BUTTONPOPUP_KICKED:
				return false;
			default:
				return type >= 0; // (mods add their own; the DLL refuses what it does not know)
			}
		}
	}

	void Interface::updatePopups(PlayerTypes active)
	{
		if (active == NO_PLAYER || Told::looking())
			return;
		CvDLLButtonPopup& popups = CvDLLButtonPopup::getInstance();
		if (m_popup && !m_popup->info)
			return; // (a script's: nothing to check)
		if (m_popup)
		{
			// Still wanted (OnFocus cancels a choice made meanwhile), without moving the camera again.
			m_quietFocus = true;
			if (sounds)
				sounds->setQuiet(true);
			popups.OnFocus(reinterpret_cast<CvPopup*>(m_popup.get()), *m_popup->info);
			if (sounds)
				sounds->setQuiet(false);
			m_quietFocus = false;
			if (m_popup->cancelled)
				closePopup();
			return;
		}
		auto next = std::ranges::find_if(m_queued, [&](const Queued& q) { return q.player == active; });
		if (next == m_queued.end())
		{
			// (the city screen holds the next city's question until it is left, as the original's)
			if (isCityScreenUp())
				return;
			CvPopupInfo* info = CvPlayerAI::getPlayerNonInl(active).popFrontPopup();
			// (a save made from the game's menu before the fix above has it among the player's)
			while (info && (info->getButtonPopupType() == BUTTONPOPUP_MAIN_MENU || info->getButtonPopupType() == BUTTONPOPUP_CONFIRM_MENU))
			{
				delete info;
				info = CvPlayerAI::getPlayerNonInl(active).popFrontPopup();
			}
			if (!info)
				return;
			m_queued.push_front({ info, active });
			next = m_queued.begin();
		}
		// (the game's queued popups wait while a screen of its own is up, or a talk is up or waiting, as the original's: a tech's splash first, a talk before the turn's popups)
		if (next->info && (next->info->getButtonPopupType() == BUTTONPOPUP_PYTHON_SCREEN || !next->added) &&
			((screenUp && screenUp()) || (diplomacyWaiting && diplomacyWaiting())))
			return;
		if (next->ready)
		{
			// A script's popup, as it was filled.
			m_popup = std::move(next->ready);
			m_popup->serial = ++m_popupSerial;
			m_queued.erase(next);
			if (std::getenv("OC4_PLAY_LOG"))
				std::printf("  script popup %d: shown, %zu items\n", m_popup->python, m_popup->items.size());
			return;
		}
		m_popup = std::make_unique<Popup>();
		m_popup->info = next->info;
		m_popup->player = next->player;
		m_popup->serial = ++m_popupSerial;
		const bool added = next->added;
		m_queued.erase(next);
		CvPopup* const popup = reinterpret_cast<CvPopup*>(m_popup.get());
		const ButtonPopupTypes type = m_popup->info->getButtonPopupType();
		// (the espionage popups carry the turn slice they were made in and launch only in it, as
		// the original's do; the game has run on since)
		if (added && (type == BUTTONPOPUP_DOESPIONAGE || type == BUTTONPOPUP_DOESPIONAGE_TARGET))
			m_popup->info->setFlags(GC.getGame().getTurnSlice());
		const bool launched = launchable(type) && popups.launchButtonPopup(popup, *m_popup->info) && m_popup->launched;
		if (std::getenv("OC4_PLAY_LOG"))
			std::printf("  popup %d: %s, %zu items\n", int(type), launched ? "launched" : "not shown", m_popup->items.size());
		if (!launched)
		{
			closePopup(); // (the DLL found nothing to ask)
			return;
		}
		const auto extra = [&](const std::function<std::wstring()>& says, int id) {
			if (type != BUTTONPOPUP_MAIN_MENU || !says)
				return;
			if (const std::wstring text = says(); !text.empty())
			{
				auto last = m_popup->items.end();
				while (last != m_popup->items.begin() && std::prev(last)->kind != Popup::Item::Kind::Button)
					--last;
				m_popup->items.insert(last == m_popup->items.begin() ? last : std::prev(last),
					Popup::Item{ .kind = Popup::Item::Kind::Button, .text = text, .id = id, .flags = DLL_FONT_CENTER_JUSTIFY });
			}
		};
		extra(menuExtra2, kMenuExtra + 1);
		extra(menuExtra, kMenuExtra);
		popups.OnFocus(popup, *m_popup->info);
		if (m_popup->cancelled)
			closePopup();
	}

	void Interface::answerPopup(int item, const std::vector<int>& radioItems, const std::vector<int>& checkedItems,
		const std::vector<std::pair<int, std::wstring>>& edits)
	{
		if (!m_popup)
			return;
		using Kind = Popup::Item::Kind;
		Popup& p = *m_popup;
		const auto at = [&](int i, Kind kind) { return i >= 0 && size_t(i) < p.items.size() && p.items[size_t(i)].kind == kind ? &p.items[size_t(i)] : nullptr; };
		PopupAnswer a; // (OK: button 0)
		if (const Popup::Item* clicked = at(item, Kind::Button))
		{
			if ((clicked->id == kMenuExtra || clicked->id == kMenuExtra + 1) && p.info && p.info->getButtonPopupType() == BUTTONPOPUP_MAIN_MENU)
			{
				const auto does = clicked->id == kMenuExtra ? onMenuExtra : onMenuExtra2; // (a copy: the popup, and with it the item, is gone)
				closePopup();
				if (does)
					does();
				return;
			}
			a.button = clicked->id;
			// (the game menu's "are you sure": CvDLLButtonPopup::OnOkClicked's 2 retires, 4 is the WorldBuilder)
			if (p.info && p.info->getButtonPopupType() == BUTTONPOPUP_CONFIRM_MENU && a.button == 0 && (p.info->getData1() == 2 || p.info->getData1() == 4) &&
				beforeRetire)
				beforeRetire();
			// The button's own action first (train this, research that), as a widget does.
			if (clicked->widget.m_eWidgetType != WIDGET_GENERAL)
			{
				CvWidgetDataStruct widget = clicked->widget;
				CvDLLWidgetData::getInstance().executeAction(widget);
			}
		}
		// Every group answers: the radio button or entry chosen (the first unless another is), the
		// checkboxes as a bitfield, the edit box's text.
		for (const Popup::Item& it : p.items)
		{
			if (it.kind == Kind::Radio && (it.checked || !a.chosen.contains({ it.control, it.group })))
				a.chosen[{ it.control, it.group }] = it.id; // (the one marked chosen, else the first)
			else if (it.kind == Kind::Check && !a.checked.contains(it.group))
				a.checked[it.group] = 0;
			else if (it.kind == Kind::Edit && !a.edits.contains(it.group))
				a.edits[it.group] = it.text;
		}
		for (const int i : radioItems)
			if (const Popup::Item* it = at(i, Kind::Radio))
				a.chosen[{ it->control, it->group }] = it->id;
		for (const int i : checkedItems)
			if (const Popup::Item* it = at(i, Kind::Check))
				a.checked[it->group] |= 1 << it->id;
		for (const auto& [i, text] : edits)
			if (const Popup::Item* it = at(i, Kind::Edit))
				a.edits[it->group] = text;
		if (!p.info)
		{
			if (onPythonAnswer)
				onPythonAnswer(p, a);
			closePopup();
			return;
		}
		PopupReturn answer;
		answer.setButtonClicked(a.button);
		for (const auto& [key, id] : a.chosen)
			switch (key.first)
			{
			case Popup::Item::Control::RadioButtons: answer.setSelectedRadioButton(id, key.second); break;
			case Popup::Item::Control::PullDown: answer.setSelectedPulldownValue(id, key.second); break;
			case Popup::Item::Control::ListBox: answer.setSelectedListBoxValue(id, key.second); break;
			}
		for (const auto& [group, bits] : a.checked)
			answer.setCheckboxBitfield(bits, group);
		for (const auto& [group, text] : a.edits)
			answer.setEditBoxString(CvWString(text), group);
		CvDLLButtonPopup::getInstance().OnOkClicked(reinterpret_cast<CvPopup*>(&p), &answer, *p.info);
		closePopup();
	}

	void Interface::dismissPopup() { closePopup(); }

	CvUnit* Interface::getInterfacePlotUnit(const CvPlot* pPlot, int iIndex)
	{
		const TeamTypes team = GC.getGame().getActiveTeam();
		for (int i = 0; pPlot && i < pPlot->getNumUnits(); ++i)
			if (CvUnit* u = pPlot->getUnitByIndex(i); u && !u->isInvisible(team, false) && iIndex-- == 0)
				return u;
		return nullptr;
	}

	int Interface::getPlotListOffset()
	{
		const int perRow = std::max(1, plotListButtonsPerRow ? plotListButtonsPerRow() : 1), rows = std::max(1, GC.getMAX_PLOT_LIST_ROWS());
		if (isCityScreenUp())
			return (rows - 1) * perRow;
		int visible = 0;
		while (getInterfacePlotUnit(getSelectionPlot(), visible))
			++visible;
		const int used = std::min(rows, (visible + perRow - 1) / perRow);
		return (rows - used) * perRow;
	}

	void Interface::setCombatFocus(bool bNewValue)
	{
		m_combatFocus = bNewValue;
		// (CvUnit::setCombatUnit gives the focus to the active player's attacker, whether the battle
		// is shown or not: the selected unit then attacks)
		if (const CvUnit* head = getHeadSelectedUnit(); bNewValue && head && head->getOwner() == GC.getGame().getActivePlayer() && head->isAttacking())
			m_focusAttacker = head->getIDInfo();
		if (bNewValue)
			noteQuickFight();
		else
			m_heldFight = false, g_heldFightUi = nullptr;
	}

	void Interface::fightShownAsBattle()
	{
		if (std::exchange(m_heldFight, false) && quickFightWasBattle)
			quickFightWasBattle();
		g_heldFightUi = nullptr;
	}

	void Interface::noteQuickFight()
	{
		// OpenCiv4's options (the OpenCiv4 tab: the camera to your quick fights / to quick fights
		// against you). With Quick Combat on the game core shows a fight nowhere: CvUnit::updateCombat
		// looks at it only when isCombatVisible, and resolves a quick one in the same call (bFinish):
		// the focus is given (here) and taken back (setCombatFocus(false)) at once, with no battle
		// looked at (lookAt CAMERALOOKAT_BATTLE) nor shown (AddMission) between. So every fight is told
		// here, as it begins and before its result (quickFightBegins), and one shown as a battle is
		// told again once it is (quickFightWasBattle): it gets the game core's own camera, as before.
		// (Told apart so, not by isCombatVisible's rule: the unit types' quick combat flag is inline in
		// some mods' game cores, with no symbol to link.)
		// The fights this sees: CvUnit::setCombatUnit gives the focus only to an attack by the active
		// player, or on the active player's units outside simultaneous turns.
		m_heldFight = false;
		const bool attack = Entities::fightCameraAttack(), defence = Entities::fightCameraDefence();
		if (!attack && !defence)
			return;
		const PlayerTypes me = GC.getGame().getActivePlayer();
		const CvUnit* attacker = nullptr;
		// (the unit given the focus: an attacker whose defender is set, the defender not yet linked
		// back to it, as CvUnit::updateCombat links the two one after the other; only calls the game
		// core exports, so that it links with every mod's: CvUnit::isCombatFocus is not)
		for (int i = 0; i < MAX_PLAYERS && !attacker; ++i)
		{
			CvPlayerAI& player = CvPlayerAI::getPlayerNonInl(PlayerTypes(i));
			if (!player.isAlive())
				continue;
			int loop = 0;
			for (CvUnit* u = player.firstUnit(&loop); u; u = player.nextUnit(&loop))
				if (const CvUnit* d = u->isAttacking() ? u->getCombatUnit() : nullptr; d && !d->getCombatUnit() && (u->getOwner() == me || d->getOwner() == me))
				{
					attacker = u;
					break;
				}
		}
		if (!attacker)
			return;
		const CvUnit* defender = attacker->getCombatUnit();
		const bool mine = attacker->getOwner() == me;
		if (!(mine ? attack : defence && defender->getOwner() == me))
			return;
		const CvPlot* from = attacker->plot();
		const CvPlot* to = defender->plot();
		if (!from || !to)
			return;
		// (CvUnit::updateCombat's point: from the attacker's plot half a plot towards the attack, in
		// plots: x 10.5 the middle of the plot 10; the way round a wrapping map that is shorter)
		CvMap& map = GC.getMap();
		const int gw = map.getGridWidth(), gh = map.getGridHeight();
		int dx = to->getX() - from->getX(), dy = to->getY() - from->getY();
		if (map.isWrapX() && gw > 0 && std::abs(dx) > gw / 2)
			dx -= dx > 0 ? gw : -gw;
		if (map.isWrapY() && gh > 0 && std::abs(dy) > gh / 2)
			dy -= dy > 0 ? gh : -gh;
		dx = std::clamp(dx, -1, 1), dy = std::clamp(dy, -1, 1);
		if (!dx && !dy)
			return;
		float x = float(from->getX()) + 0.5f + 0.5f * float(dx), y = float(from->getY()) + 0.5f + 0.5f * float(dy);
		const float w = float(gw), h = float(gh);
		if (map.isWrapX())
			x = std::fmod(x + w, w);
		if (map.isWrapY())
			y = std::fmod(y + h, h);
		if (x < 0 || y < 0 || x >= w || y >= h)
			return;
		if (!quickFightBegins)
			return;
		m_heldFight = true, g_heldFightUi = this;
		quickFightBegins(x, y);
	}

	void Interface::lookAt(NiPoint3 pt3Target, CameraLookAtTypes eType, NiPoint3 attackDirection)
	{
		// (a point of the map, as CvPlot::getPoint gives it: the map's centre at 0)
		CvMap& map = GC.getMap();
		const float size = float(GC.getPLOT_SIZE());
		if (size <= 0)
			return;
		const float x = pt3Target.x / size + float(map.getGridWidth()) / 2, y = pt3Target.y / size + float(map.getGridHeight()) / 2;
		if (x < 0 || y < 0 || x >= float(map.getGridWidth()) || y >= float(map.getGridHeight()))
			return;
		// A battle (CvUnit::updateCombat, the camera's focus on it): the camera glides over the point
		// half way from the attacker to the defender, as the original's: at the distance it has
		// (CAMERALOOKAT_BATTLE: the AI's attacks, or No Combat Zoom on), or close in and turned towards
		// the attack (CAMERALOOKAT_BATTLE_ZOOM_IN: MapWindow::enterBattleView).
		if (eType == CAMERALOOKAT_BATTLE || eType == CAMERALOOKAT_BATTLE_ZOOM_IN)
		{
			lookAtPointX = x, lookAtPointY = y;
			lookAtBattleZoom = eType == CAMERALOOKAT_BATTLE_ZOOM_IN;
			lookAtBattleDirX = attackDirection.x;
			return;
		}
		lookAtX = int(x), lookAtY = int(y);
	}

	void Interface::lookAtSelectionPlot(bool /*bRelease*/)
	{
		if (CvPlot* p = getSelectionPlot())
		{
			lookAtX = p->getX();
			lookAtY = p->getY();
		}
	}
	void Entities::endGame()
	{
		s_missions.clear();
		{
			std::lock_guard lock(g_movementMutex);
			g_movements.clear();
			g_movementsShown.clear();
		}
		{
			std::lock_guard lock(g_foundingMutex);
			g_foundings.clear();
			g_foundingsShown.clear();
		}
		{
			std::lock_guard lock(g_damageMutex);
			g_damaged.clear();
		}
		{
			std::lock_guard lock(g_siegeMutex);
			g_siegeTowers.clear();
		}
		{
			std::lock_guard lock(g_battleMutex);
			g_battles.clear();
			g_battlesShown.clear();
			g_lastSlice = {};
		}
		{
			std::lock_guard lock(g_actionMutex);
			g_actions.clear();
			g_actionsShown.clear();
		}
	}
}
