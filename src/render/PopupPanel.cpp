#include "render/PopupPanel.h"
#include "render/Input.h"
#include "render/KeyNav.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <tuple>
#include <utility>

namespace oc4::render
{
	namespace
	{
		using Kind = MapWindow::PopupView::Item::Kind;

		std::wstring widen(std::string_view s)
		{
			if (s.empty())
				return {};
			const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
			std::wstring w(size_t(n), L'\0');
			MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
			return w;
		}

		// (as the game's popups: their width, margins, the choices' pictures, the OK button's height)
		constexpr float kWidth = 400, kPadX = 21, kPadTop = 18, kPadBottom = 20, kIcon = 28;
		// Laid out as the original's GFC does it, measured in Wine (one of each sort of popup from a script,
		// and the game core's own, 2026-12-17): what it holds from 21 under its edge and 19 in, every control
		// the theme's default 31 high with nothing between them (a stone button shows 25 of it); a text's
		// lines 22 each and 8; its title's 28 each and 8; a separator a space of 8. Then 8, the
		// theme's line (2) and 8, the OK button, and 20 to its rim (3 within our frame's edge).
		constexpr float kTop = 21, kSide = 19, kBottom = 23, kControl = 31, kSpace = 8, kRule = 2, kStoneLine = 25, kStoneGap = 6, kStoneInset = 10;
		constexpr float kListBox = 77, kBar = 16; // (a list box: three rows of 24 in the theme's border)
		constexpr float kCheckBox = 20, kCheckText = 30; // (a check box 6 in its control, its text 30)
		// A choice with a picture is the theme's label button instead (GFC_Control_LabelButton_Style:
		// no stone; Wine at 1600 x 900 and 1280 x 1000 alike): its picture 30 square 2 in, the text 4
		// after it, one every 36 (the picture, the button's margin 2 round it, the item space 2), the
		// content 1 lower while pressed. And a popup is never higher than the original's: what is
		// longer scrolls, its title too (Wine's rim 77-553 at both sizes, its light line at 550: our
		// frame's is 7 over its bottom, so 480), wrapped short of the scroll bar.
		constexpr float kLabelIcon = 30, kLabelRow = 36, kLabelInset = 2, kLabelGap = 4, kMaxHeight = 480, kScrollRoom = 20;
		// The game menu (Window_NoTitleBar_Style): 248 wide, where the other popups are (Wine at
		// 1600 x 900 and 1280 x 1000 alike: its rim 1334-1582 and 1014-1262, from 77); its separator
		// only a space (no line: the first button 10 under the title).
		constexpr float kMenuWidth = 248, kMenuSeparator = 7;
		constexpr Color kFocus{ 0.45f, 0.62f, 0.95f };                  // (the focus rim on the first)
		constexpr Color kPanel{ 0.05f, 0.06f, 0.09f }, kEdge{ 0.78f, 0.64f, 0.36f }, kText{ 0.97f, 0.97f, 0.97f }, kHot{ 1, 0.83f, 0.49f };
		constexpr Color kButton{ 0.13f, 0.16f, 0.22f }, kButtonHover{ 0.24f, 0.31f, 0.44f }, kEditFill{ 0.09f, 0.11f, 0.2f }, kEditRim{ 0.62f, 0.72f, 0.9f };

		constexpr Color kKeyChoice{ 1, 0.9f, 0.6f };

		bool chooses(Kind k) { return k == Kind::Button || k == Kind::Radio || k == Kind::Check || k == Kind::Edit; }

		// How high a text's label is, as it wraps.
		float labelHeight(float textHeight, float lineHeight, float line, float more, float one)
		{
			const float n = std::max(1.0f, std::round(textHeight / std::max(lineHeight, 1.0f)));
			return n > 1 ? n * line + more : one;
		}

		std::string narrow(const std::wstring& w)
		{
			if (w.empty())
				return {};
			const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
			std::string s(size_t(n), '\0');
			WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
			return s;
		}
	}

	void PopupPanel::set(const MapWindow::PopupView* view)
	{
		if (!view)
		{
			m_view.reset();
			m_items.clear();
			m_hover = -1;
			return;
		}
		if (m_view && m_view->serial == view->serial)
			return;
		m_view = *view;
		m_checked.assign(view->items.size(), false);
		m_edits.assign(view->items.size(), std::wstring());
		m_focus = -1;
		for (size_t i = 0; i < view->items.size(); ++i)
		{
			m_checked[i] = view->items[i].checked;
			if (view->items[i].kind == Kind::Edit)
			{
				m_edits[i] = widen(view->items[i].text);
				if (m_focus < 0)
					m_focus = int(i); // (the first one has the focus)
			}
		}
		m_items.clear();
		m_answered = false;
		m_scroll = 0;
		m_gripHeld = kNone;
		m_open = -1;
		m_listScroll.assign(view->items.size(), 0.0f);
		m_hover = -1;
		m_helpItem = -2;
		m_hoverOk = false;
		m_keyboard = false;
		m_scrollTo = -1;
		m_pressed = -1;
		// (the focus starts on the first choice, as the original's: the gold one, also when it cannot be chosen)
		m_selected = -1;
		for (size_t i = 0; i < view->items.size() && m_selected < 0; ++i)
			if (view->items[i].kind == Kind::Button)
				m_selected = int(i);
	}

	bool PopupPanel::label(int item) const
	{
		return m_view && item >= 0 && size_t(item) < m_view->items.size() && m_view->items[size_t(item)].kind == Kind::Button &&
			!m_view->items[size_t(item)].icon.empty() && m_label != nullptr && m_label->coloured;
	}

	void PopupPanel::hover(int x, int y)
	{
		m_mouseX = x;
		m_mouseY = y;
		m_hover = -1;
		m_hoverOk = false;
		m_keyboard = false;
		if (!m_view)
			return;
		const float fx = float(x), fy = float(y);
		m_hoverOk = m_view->okButton && m_ok.contains(fx, fy);
		if (m_open >= 0)
		{
			// (an open pull down's list takes the mouse)
			m_hoverOk = false;
			if (m_openRowsBox.contains(fx, fy))
				for (size_t i = size_t(m_open); i < m_view->items.size() && headOf(int(i)) == m_open; ++i)
					if (const float y0 = m_openRowsBox.y0 + float(int(i) - m_open) * ComboLook::kRow - m_openScroll; fy >= y0 && fy < y0 + ComboLook::kRow)
						m_hover = int(i);
			return;
		}
		if (!m_list.contains(fx, fy))
			return;
		for (size_t i = 0; i < m_items.size(); ++i)
			if (m_items[i].contains(fx, fy) && chooses(m_view->items[i].kind))
				m_hover = int(i);
		// (a choice under the mouse takes the focus, and keeps it when the mouse leaves)
		if (m_hover >= 0 && m_view->items[size_t(m_hover)].kind == Kind::Button)
			m_selected = m_hover;
	}

	void PopupPanel::press(int x, int y)
	{
		hover(x, y);
		m_pressed = m_hover;
	}

	void PopupPanel::release()
	{
		m_pressed = -1;
	}

	bool PopupPanel::click(int x, int y)
	{
		if (!m_view)
			return false;
		hover(x, y);
		const int pressed = std::exchange(m_pressed, -1);
		if (m_answered)
			return true;
		if (m_open >= 0)
		{
			// (a click on a row of the open list chooses it, anywhere else only closes the list)
			if (m_hover >= 0 && pressed == m_hover)
				choseEntry(m_hover);
			m_open = -1;
			m_hover = -1;
			return true;
		}
		if (pressed >= 0 && pressed != m_hover) // (let go off the choice pressed: nothing, as the original's)
			return true;
		for (size_t i = 0; i < m_spins.size(); ++i)
			if (m_spins[i].first.contains(float(x), float(y)) || m_spins[i].second.contains(float(x), float(y)))
			{
				spin(i, m_spins[i].first.contains(float(x), float(y)) ? 1 : -1);
				return true;
			}
		if (m_hoverOk)
			answer(-1);
		else if (m_hover >= 0)
			choose(m_hover);
		return true;
	}

	void PopupPanel::spin(size_t index, int sign)
	{
		const auto& item = m_view->items[index];
		int value = item.spinMin;
		try
		{
			value = std::stoi(m_edits[index]);
		}
		catch (...)
		{
		}
		value = std::clamp(value + sign * item.spinStep, item.spinMin, item.spinMax);
		m_edits[index] = std::to_wstring(value);
		m_focus = int(index);
	}

	void PopupPanel::choose(int index)
	{
		const auto& item = m_view->items[size_t(index)];
		if (!item.enabled)
			return; // (as the original's: the mouse and the arrows go to it and it shows its help, but a click, Return and Space do nothing)
		if (item.kind == Kind::Button)
			answer(index);
		else if (item.kind == Kind::Check)
			m_checked[size_t(index)] = !m_checked[size_t(index)];
		else if (item.kind == Kind::Edit)
			m_focus = index;
		else if (entry(index, Control::PullDown))
		{
			m_open = m_open == headOf(index) ? -1 : headOf(index);
			m_openScroll = 0;
		}
		else if (item.kind == Kind::Radio)
			choseEntry(index);
	}

	void PopupPanel::choseEntry(int index)
	{
		const int group = m_view->items[size_t(index)].group;
		for (size_t i = 0; i < m_view->items.size(); ++i)
			if (m_view->items[i].kind == Kind::Radio && m_view->items[i].group == group)
				m_checked[i] = int(i) == index;
	}

	bool PopupPanel::entry(int item, Control control) const
	{
		return item >= 0 && size_t(item) < m_view->items.size() && m_view->items[size_t(item)].kind == Kind::Radio && m_view->items[size_t(item)].control == control;
	}

	int PopupPanel::headOf(int item) const
	{
		const auto& items = m_view->items;
		if (items[size_t(item)].kind != Kind::Radio)
			return item;
		while (item > 0 && items[size_t(item) - 1].kind == Kind::Radio && items[size_t(item) - 1].group == items[size_t(item)].group &&
			items[size_t(item) - 1].control == items[size_t(item)].control)
			--item;
		return item;
	}

	bool PopupPanel::stop(int item) const { return chooses(m_view->items[size_t(item)].kind) && (!entry(item, Control::PullDown) || headOf(item) == item); }

	void PopupPanel::moveChoice(int delta, bool round)
	{
		// The stops: what can be chosen, then the OK button.
		constexpr int kOkStop = -2;
		std::vector<int> stops;
		for (size_t i = 0; i < m_view->items.size(); ++i)
			if (stop(int(i)))
				stops.push_back(int(i));
		if (m_view->okButton)
			stops.push_back(kOkStop);
		// (the keys go on from the focus: the gold choice, or the stone button with the rim)
		const int current = m_keyboard ? (m_hoverOk ? kOkStop : m_hover) : m_selected;
		const auto at = std::ranges::find(stops, current);
		const int next = navStep(int(stops.size()), at != stops.end() ? int(at - stops.begin()) : -1, delta);
		if (next < 0)
			return;
		// (the arrows stay on the last stone button, as in the original's game menu)
		if (!round && at != stops.end() && current >= 0 && m_view->items[size_t(current)].kind == Kind::Button && !label(current) &&
			(delta > 0 ? next <= int(at - stops.begin()) : next >= int(at - stops.begin())))
			return;
		const int stop = stops[size_t(next)];
		m_keyboard = true;
		m_hoverOk = stop == kOkStop;
		m_hover = m_hoverOk ? -1 : stop;
		if (m_hover >= 0 && m_view->items[size_t(m_hover)].kind == Kind::Button)
			m_selected = m_hover;
		m_scrollTo = m_hover;
		if (m_hover >= 0 && m_view->items[size_t(m_hover)].kind == Kind::Edit)
			m_focus = m_hover;
	}

	bool PopupPanel::wheel(int x, int y, int delta, bool anywhere)
	{
		if (!active() || (!anywhere && !contains(x, y)))
			return false;
		// (over an open pull down's list or a list box, that one; else its own list)
		int of = m_open >= 0 ? kOpen : kMain;
		if (m_open < 0)
			for (const auto& [head, box] : m_listBoxes)
				if (box.contains(float(x), float(y)))
					of = head;
		for (const Bar& b : m_bars)
			if (b.of == of)
				scrollOf(of) = std::clamp(scrollOf(of) - float(delta) / 120 * 3 * b.step, 0.0f, b.max);
		hover(x, y);
		return true;
	}

	bool PopupPanel::pressGrip(int x, int y)
	{
		m_gripHeld = kNone;
		if (!active())
			return false;
		const float fx = float(x), fy = float(y);
		for (const Bar& b : m_bars)
		{
			if (b.max <= 0 || (m_open >= 0) != (b.of == kOpen))
				continue;
			float& at = scrollOf(b.of);
			// (an arrow button: the list a row up or down, its shaft a page, as the original's)
			if (b.up.contains(fx, fy) || b.down.contains(fx, fy))
			{
				at = std::clamp(at + (b.up.contains(fx, fy) ? -b.step : b.step), 0.0f, b.max);
				return true;
			}
			if (b.grip.contains(fx, fy))
			{
				m_gripHeld = b.of;
				m_gripGrab = fy - b.grip.y0;
				return true;
			}
			if (b.of != kMain && b.track.contains(fx, fy))
			{
				at = std::clamp(at + (fy < b.grip.y0 ? -b.shown : b.shown), 0.0f, b.max);
				return true;
			}
		}
		return false;
	}

	void PopupPanel::dragGrip(int y)
	{
		for (const Bar& b : m_bars)
			if (const float room = (b.track.y1 - b.track.y0) - (b.grip.y1 - b.grip.y0); m_gripHeld == b.of && b.of != kNone && room > 0)
				scrollOf(b.of) = std::clamp((float(y) - m_gripGrab - b.track.y0) / room, 0.0f, 1.0f) * b.max;
	}

	void PopupPanel::drawBar(Overlay& o, const BarLook& look, int of, const Rect& bar, float shown, float whole, float step)
	{
		// (its up and down arrow buttons at its ends, its grip between them)
		Bar b{ .of = of, .track = bar, .max = std::max(0.0f, whole - shown), .step = step, .shown = shown };
		if (bar.y1 - bar.y0 > 2 * look.arrow + 16)
		{
			b.up = { bar.x0, bar.y0, bar.x1, bar.y0 + look.arrow };
			b.down = { bar.x0, bar.y1 - look.arrow, bar.x1, bar.y1 };
			b.track = { bar.x0, bar.y0 + look.arrow, bar.x1, bar.y1 - look.arrow };
		}
		const float thumb = std::max(of == kMain ? 24.0f : 16.0f, (b.track.y1 - b.track.y0) * shown / whole);
		const float ty = b.track.y0 + (b.track.y1 - b.track.y0 - thumb) * (b.max > 0 ? scrollOf(of) / b.max : 0);
		Theme::draw(o, look.shaft, b.track.x0, b.track.y0, b.track.x1, b.track.y1);
		if (b.up.x1 > b.up.x0)
		{
			Theme::draw(o, look.up, b.up.x0, b.up.y0, b.up.x1, b.up.y1);
			Theme::draw(o, look.down, b.down.x0, b.down.y0, b.down.x1, b.down.y1);
		}
		Theme::draw(o, look.grip, b.track.x0, ty, b.track.x1, ty + thumb);
		b.grip = { b.track.x0 - 3, ty, b.track.x1 + 3, ty + thumb }; // (it can be taken a few pixels either side)
		m_bars.push_back(b);
	}

	bool PopupPanel::key(unsigned virtualKey)
	{
		if (!m_view)
			return false;
		if (m_answered)
			return true;
		if (m_open >= 0)
		{
			// (an open pull down's list: the arrows choose in it, Return and Esc close it)
			int at = m_open, last = m_open;
			for (size_t i = size_t(m_open); i < m_view->items.size() && headOf(int(i)) == m_open; ++i)
			{
				last = int(i);
				if (m_checked[i])
					at = int(i);
			}
			if (virtualKey == key::Up || virtualKey == key::Down)
			{
				choseEntry(std::clamp(at + (virtualKey == key::Down ? 1 : -1), m_open, last));
				m_hover = -1; // (its light is the chosen one's again, not that of the one under a mouse that lies still)
			}
			else if (virtualKey == key::Return || virtualKey == key::Escape || virtualKey == key::Space)
				m_open = -1;
			return true;
		}
		const bool chosenWithKeys = m_keyboard && m_hover >= 0 && m_view->items[size_t(m_hover)].kind != Kind::Edit;
		if (virtualKey == key::Escape && !m_view->escape)
			return true; // (the original's popups stay; only its menu goes)
		if (virtualKey == key::Escape)
		{
			m_answer = MapWindow::PopupAnswer{ .dismissed = true };
			m_answered = true;
		}
		else if (virtualKey == key::Up || virtualKey == key::Left)
			moveChoice(-1, false);
		else if (virtualKey == key::Down || virtualKey == key::Right || virtualKey == key::Tab)
			moveChoice(1, virtualKey == key::Tab);
		else if (virtualKey == key::Return)
		{
			if (chosenWithKeys)
				choose(m_hover);
			else if (label(m_selected)) // (the gold choice, as the original's)
				choose(m_selected);
			else if (m_view->okButton)
				answer(-1);
		}
		else if (virtualKey == key::Space && chosenWithKeys && m_focus < 0) // (a space is text in an edit box)
			choose(m_hover);
		else if (virtualKey == key::Space && label(m_selected) && m_focus < 0) // (the gold choice, as Return)
			choose(m_selected);
		return true;
	}

	bool PopupPanel::character(wchar_t c)
	{
		if (!m_view || m_answered || m_focus < 0 || size_t(m_focus) >= m_edits.size())
			return false;
		std::wstring& text = m_edits[size_t(m_focus)];
		if (c == L'\b')
		{
			if (!text.empty())
				text.pop_back();
		}
		else if (m_view->items[size_t(m_focus)].spinStep > 0) // (a spin box takes figures only)
		{
			if ((c >= L'0' && c <= L'9') || (c == L'-' && text.empty() && m_view->items[size_t(m_focus)].spinMin < 0))
				text += c;
		}
		else if (c >= L' ' && c != 0x7F && text.size() < 256)
			text += c;
		return true;
	}

	void PopupPanel::answer(int item)
	{
		MapWindow::PopupAnswer a;
		a.item = item;
		for (size_t i = 0; i < m_view->items.size(); ++i)
		{
			if (m_view->items[i].kind == Kind::Edit)
				a.edits.push_back({ int(i), narrow(m_edits[i]) });
			else if (m_checked[i])
				(m_view->items[i].kind == Kind::Radio ? a.radio : a.checked).push_back(int(i));
		}
		m_answer = std::move(a);
		m_answered = true;
	}

	void PopupPanel::editBox(Overlay& o, float x0, float y0, float x1, float y1, const std::wstring& text, bool focus)
	{
		if (!m_editLook.empty())
			m_editLook.box(o, x0, y0, x1, y1, true, focus);
		else
		{
			o.rect(x0, y0, x1, y1, kEditFill, 0.95f, 3);
			o.frame(x0, y0, x1, y1, kEditRim, focus ? 0.95f : 0.6f, 3, 1);
		}
		o.setShadow({ 0, 0, 0 }, 0);
		o.text(text, x0 + 7, std::round(y0 + (y1 - y0 - m_textSize * 1.3f) / 2) - 1, m_textSize, kText);
		// (the caret: a line right after the text, as high as the box but a little; half a second there,
		// half a second gone)
		if (focus && std::chrono::steady_clock::now().time_since_epoch() / std::chrono::milliseconds(500) % 2 == 0)
			o.rect(x0 + 7 + o.width(text, m_textSize), y0 + 2, x0 + 8 + o.width(text, m_textSize), y1 - 1, kText, 1, 0);
		o.resetShadow();
	}

	void PopupPanel::listBox(Overlay& o, int head, const std::vector<std::wstring>& texts, float lineHeight, const Rect& place)
	{
		// The standard table's look, its rows 24 high, the chosen one's band (seen in Wine: three of
		// them, the scroll bar 16 wide at the right).
		constexpr float row = 24;
		const Theme::Table* t = m_theme.loaded() ? m_theme.table("GFC_Control_StandardTable_Style") : nullptr;
		const Rect in{ place.x0 + 1, place.y0 + 1, place.x1 - 1, place.y1 - 1 };
		int n = 0;
		while (size_t(head + n) < texts.size() && headOf(head + n) == head)
			++n;
		const float shown = in.y1 - in.y0, whole = float(n) * row;
		const bool scrolls = whole > shown;
		float& at = m_listScroll[size_t(head)];
		at = std::clamp(at, 0.0f, std::max(0.0f, whole - shown));
		const float right = in.x1 - (scrolls ? kBar : 0);
		m_listBoxes.push_back({ head, place });
		if (t)
			Theme::draw(o, t->inner, in.x0, in.y0, right, in.y1);
		o.unclip();
		o.clip(in.x0, std::max(in.y0, m_list.y0), right, std::min(in.y1, m_list.y1));
		for (int k = 0; k < n; ++k)
		{
			const float ry = in.y0 + float(k) * row - at;
			const size_t i = size_t(head + k);
			m_items[i] = { in.x0, std::max(ry, in.y0), right, std::min(ry + row, in.y1) };
			if (ry + row <= in.y0 || ry >= in.y1)
			{
				m_items[i] = {};
				continue;
			}
			const bool hot = int(i) == m_hover;
			using R = Theme::Table::Row;
			if (t)
				Theme::draw(o, t->row[k & 1][m_checked[i] ? (hot ? R::SelectRollover : R::Select) : hot ? R::Rollover : R::Default], in.x0, ry, right, ry + row);
			else if (m_checked[i])
				o.rect(in.x0, ry, right, ry + row, { 0.25f, 0.3f, 0.42f }, 0.7f, 0);
			o.richText(texts[i], in.x0 + 8, ry + std::round((row - lineHeight) / 2), m_textSize, false, kText);
		}
		o.unclip();
		o.clip(m_list.x0, m_list.y0, m_list.x1, m_list.y1);
		if (t)
			Theme::draw(o, t->outerBorder, place.x0, place.y0, place.x1, place.y1);
		if (scrolls)
			drawBar(o, m_barLook[1], head, { right, in.y0, in.x1, in.y1 }, shown, whole, row);
	}

	void PopupPanel::openList(Overlay& o, const std::vector<std::wstring>& texts, float screenHeight)
	{
		// Under the pull down (over it where there is no room), as wide.
		constexpr float row = ComboLook::kRow, edge = ComboLook::kBorder;
		const Rect& box = m_items[size_t(m_open)];
		int n = 0;
		while (size_t(m_open + n) < texts.size() && headOf(m_open + n) == m_open)
			++n;
		const float below = screenHeight - box.y1 - 2 * edge - 1, above = box.y0 - 2 * edge - 1;
		const int rows = std::min(n, std::max(1, int(std::max(below, above) / row)));
		const float shown = float(rows) * row, whole = float(n) * row, height = shown + 2 * edge;
		const float top = below >= shown || below >= above ? box.y1 + 1 : box.y0 - 1 - height;
		m_openBox = { box.x0, top, box.x1, top + height };
		m_openScroll = std::clamp(m_openScroll, 0.0f, whole - shown);
		const bool scrolls = whole > shown;
		m_openRowsBox = { box.x0 + edge, top + edge, box.x1 - edge - (scrolls ? kBar : 0), top + edge + shown };
		m_combo.list(o, m_openBox.x0, m_openBox.y0, m_openBox.x1, m_openBox.y1);
		const bool other = m_hover >= 0;
		o.clip(m_openRowsBox.x0, m_openRowsBox.y0, m_openRowsBox.x1, m_openRowsBox.y1);
		for (int k = 0; k < n; ++k)
		{
			const float ry = m_openRowsBox.y0 + float(k) * row - m_openScroll;
			const size_t i = size_t(m_open + k);
			const bool lit = int(i) == m_hover || (m_checked[i] && !other);
			if (lit)
				Theme::draw(o, m_combo.select, m_openRowsBox.x0, ry, m_openRowsBox.x1, ry + row);
			o.richText(texts[i], m_openRowsBox.x0 + ComboLook::kText, ry + std::round((row - o.richHeight(texts[i], 4096, m_textSize, false)) / 2), m_textSize, false, lit ? m_combo.chosen : kText);
		}
		o.unclip();
		if (scrolls)
			drawBar(o, m_barLook[2], kOpen, { m_openRowsBox.x1, m_openRowsBox.y0, m_openBox.x1 - edge, m_openRowsBox.y1 }, shown, whole, row);
	}

	void PopupPanel::draw(Overlay& o, const std::function<std::string(int)>& help)
	{
		if (!m_view)
			return;
		if (!m_skinsRead && m_theme.loaded())
		{
			// The theme's window without a title bar, as the game's popups are; its standard button
			// (the OK); its tooltip; its fonts (the header's size 4, the rest 3, the help 2).
			m_skinsRead = true;
			m_glass = m_theme.skin("GFC_Control_DefaultWindow_Style", "GFC_CtrlTheme_Bitmap_Control_Window_Skin_Inner_Default");
			m_frame = m_theme.skin("SF_CtrlTheme_Civ4_Control_Window_NoTitleBar_InFrameBorder_Normal_Style", "GFC_CtrlTheme_Bitmap_Control_Border_Skin_Full_Default");
			m_tooltip = m_theme.skin("GFC_Control_StandardToolTip_Style", "GFC_CtrlTheme_Bitmap_Control_ToolTip_Skin_Inner_Default");
			m_button = m_theme.button("BUTTON_STYLE_STANDARD");
			m_label = m_theme.button("BUTTON_STYLE_LABEL");
			// (its scroll bar; a list box's, a table's; the pull down's list's: as UiLayer's)
			constexpr std::string_view vshaft = "GFC_CtrlTheme_Bitmap_Control_Scroll_Skin_VShaft_Default", plain = "GFC_CtrlTheme_Bitmap_Control_Button_Skin_Default";
			const std::string main = "SF_CtrlTheme_Civ4_Control_Scroll_", table = "SF_CtrlTheme_Civ4_Control_Table_Standard_Scroll_",
				combo = "SF_CtrlTheme_Civ4_Control_ComboBox_Standard_Scroll_";
			m_barLook[0] = { m_theme.skin("GFC_Control_StandardScroll_Style", vshaft), m_theme.skin(main + "VGripButton_Style", plain),
				m_theme.skin(main + "UpButton_Style", plain), m_theme.skin(main + "DownButton_Style", plain) };
			m_barLook[1] = { m_theme.skin(table + "Style", vshaft), m_theme.skin("SF_CtrlTheme_Civ4_Control_Table_Standard_scroll_table_vGrip_Style", plain),
				m_theme.skin(table + "UpButton_Style", plain), m_theme.skin(table + "DownButton_Style", plain), 16 };
			m_barLook[2] = { m_theme.skin(combo + "Style", vshaft), m_theme.skin(combo + "VGrip_Style", plain),
				m_theme.skin(combo + "UpButton_Style", plain), m_theme.skin(combo + "DownButton_Style", plain), 22 };
			m_combo.read(m_theme);
			m_editLook.read(m_theme);
			m_rule = m_theme.skin("GFC_Control_StandardSeparator_Style", "GFC_CtrlTheme_Bitmap_Control_Separator_Skin_HBar_Default");
			m_spinUp = m_theme.button("SF_CtrlTheme_Civ4_Control_SpinBox_UpButton_Style");
			m_spinDown = m_theme.button("SF_CtrlTheme_Civ4_Control_SpinBox_DownButton_Style");
			m_headerSize = m_theme.font(4).size;
			m_textSize = m_theme.font(3).size;
			m_helpSize = m_theme.font(2).size;
		}
		const auto& items = m_view->items;
		const float sw = o.screenWidth(), sh = o.screenHeight();
		// As the game's: its width, at the right under the top bar (in the middle when narrow). The
		// game menu too, narrower.
		const bool menu = m_view->menu;
		const float w = std::min(menu ? kMenuWidth : kWidth, sw - 40), inner = w - 2 * kPadX;
		const float padTop = menu ? kPadTop : kTop, side = menu ? kPadX : kSide, padBottom = menu ? kPadBottom : kBottom; // (the controls' own edge; a text 1 in from it)
		const bool right = sw >= 2.5f * w;
		const float x0 = right ? sw - 18 - w : (sw - w) / 2; // (Wine at 1600 x 900: its rim 1182-1582 from 77; 1280 wide, the game menu's at 1262)
		const std::wstring header = widen(m_view->header);
		std::vector<std::wstring> texts(items.size());
		std::vector<float> heights(items.size());
		const bool stone = m_button && !m_button->skin[0].empty();
		const float lineHeight = o.richHeight(L"Ag", 4096, m_textSize, false), titleLine = o.richHeight(L"Ag", 4096, m_headerSize, false);
		float content = 0, checkWidth = 0;
		for (size_t i = 0; i < items.size(); ++i)
		{
			texts[i] = widen(items[i].text);
			const bool icon = items[i].kind == Kind::Button && m_art.icon(items[i].icon);
			switch (items[i].kind)
			{
			case Kind::Text:
			{
				// (a text straight over the OK's line is a little higher for two and three lines: 54, 75, then 96)
				const bool last = i + 1 == items.size() && m_view->okButton;
				heights[i] = labelHeight(o.richHeight(texts[i], inner - 6, m_textSize, false), lineHeight, last ? 21.0f : 22.0f, last ? 12.0f : 8.0f, 30);
				break;
			}
			case Kind::Button:
				if (label(int(i)))
				{
					heights[i] = std::max(kLabelRow, o.richHeight(texts[i], inner - kLabelInset - kLabelIcon - kLabelGap, m_textSize, false) + 2 * kLabelInset + 2);
					break;
				}
				// (on the theme's stone button, as the original's: 25 high for a line, the text's
				// height and 3 for more (two lines of the game font: 47), 6 apart, the text 9 in;
				// measured in Wine at 1600 x 900)
				heights[i] = stone ? std::max(kIcon * (icon ? 1.0f : 0.0f), std::max(kStoneLine, o.richHeight(texts[i], inner - 2 * kStoneInset - (icon ? kIcon + 5 : 0), m_textSize, false) + 3)) + kStoneGap
					: std::max(kIcon, o.richHeight(texts[i], inner - (icon ? kIcon + 5 : 0), m_textSize, false)) + 8;
				break;
			case Kind::Radio:
			case Kind::Check:
				if (items[i].kind == Kind::Radio && items[i].control != Control::Radio)
				{
					// (a pull down or list box, all in its first entry's place)
					heights[i] = headOf(int(i)) != int(i) ? 0 : items[i].control == Control::PullDown ? kControl : kListBox;
					break;
				}
				heights[i] = std::max(kControl, o.richHeight(texts[i], inner - kCheckText - 4, m_textSize, false) + 9);
				checkWidth = std::max(checkWidth, std::min(o.richWidth(texts[i], m_helpSize, false), inner - kCheckText - 4));
				break;
			case Kind::Separator: heights[i] = menu ? kMenuSeparator : kSpace; break;
			case Kind::Image: heights[i] = items[i].height > 0 ? items[i].height + 4 : 72; break; // (at the size asked, 4 down)
			case Kind::Edit: heights[i] = kControl; break;
			}
			content += heights[i];
		}
		float headerWidth = inner;
		float headerHeight = header.empty() ? 0.0f : menu ? o.richHeight(header, headerWidth, m_headerSize, false) + 10 : labelHeight(o.richHeight(header, headerWidth, m_headerSize, false), titleLine, 28, 8, 36);
		const float okHeight = m_view->okButton ? 2 * kSpace + kRule + kControl : 0.0f;
		float y0 = right ? 77.0f : 30.0f;
		// (the original leaves 19 under a last stone button to the rim: 3 more than the margin)
		const float tail = menu && stone && !items.empty() && items.back().kind == Kind::Button && !m_view->okButton ? 3.0f : 0.0f;
		// (no higher than the original's 477, nor than the screen: what does not fit scrolls, the
		// title with the rest)
		const float room = std::min(kMaxHeight, sh - y0 - 20) - okHeight - padTop - padBottom - tail;
		const bool titleScrolls = headerHeight + content > room;
		if (titleScrolls && !header.empty())
		{
			headerWidth = inner - kScrollRoom;
			headerHeight = labelHeight(o.richHeight(header, headerWidth, m_headerSize, false), titleLine, 28, 8, 36);
		}
		const float scrolled = content + (titleScrolls ? headerHeight : 0.0f);
		const float listHeight = std::max(0.0f, std::min(scrolled, room - (titleScrolls ? 0.0f : headerHeight)));
		const float h = padTop + (titleScrolls ? 0.0f : headerHeight) + listHeight + okHeight + padBottom + tail;
		if (!right)
			y0 = std::max(30.0f, (sh - h) / 2);
		m_panel = { x0, y0, x0 + w, y0 + h };
		if (!m_glass.empty() || !m_frame.empty())
		{
			// (the glass inside the border's margin, GFC_Control_Border_Size_Margin of the window
			// without a title bar: the border's own sides, filled with the window's colour, round it;
			// the glass's light top then follows on from the border's, as the original's)
			Theme::draw(o, m_glass, x0 + 12, y0 + 13, x0 + w - 12, y0 + h - 15);
			Theme::draw(o, m_frame, x0, y0, x0 + w, y0 + h);
		}
		else
		{
			o.rect(x0, y0, x0 + w, y0 + h, kPanel, 0.95f, 8);
			o.frame(x0, y0, x0 + w, y0 + h, kEdge, 0.9f, 8, 1.5f);
		}

		float y = y0 + padTop;
		if (!header.empty() && !titleScrolls)
		{
			o.richBlock(header, x0 + side + 1, menu ? y : y - 1, inner, m_headerSize, false, kText);
			y += headerHeight;
		}
		m_list = { x0 + side - 4, y, x0 + w - side + 4, y + listHeight };
		m_scrollMax = std::max(0.0f, scrolled - listHeight);
		if (m_scrollTo >= 0 && size_t(m_scrollTo) < items.size())
		{
			float top = titleScrolls ? headerHeight : 0.0f;
			for (int i = 0; i < m_scrollTo; ++i)
				top += heights[size_t(i)];
			if (top < m_scroll)
				m_scroll = top;
			else if (top + heights[size_t(m_scrollTo)] > m_scroll + listHeight)
				m_scroll = top + heights[size_t(m_scrollTo)] - listHeight;
		}
		m_scrollTo = -1;
		m_scroll = std::clamp(m_scroll, 0.0f, m_scrollMax);
		o.clip(m_list.x0, m_list.y0, m_list.x1, m_list.y1);
		m_items.assign(items.size(), Rect{});
		m_spins.assign(items.size(), {});
		float iy = y - m_scroll;
		if (titleScrolls)
		{
			if (!header.empty())
				o.richBlock(header, x0 + side + 1, iy - 1, headerWidth, m_headerSize, false, kText);
			iy += headerHeight;
		}
		const float rightEdge = x0 + w - side - (m_scrollMax > 0 ? 12 : 0);
		const float checkLeft = std::round(x0 + (w - 38 - checkWidth) / 2) - 1; // (all check boxes in a block in the middle, as wide as their texts would be in size 2, and 38: Wine)
		m_bars.clear();
		m_listBoxes.clear();
		for (size_t i = 0; i < items.size(); ++i)
		{
			const auto& item = items[i];
			const float ih = heights[i];
			const Rect r{ x0 + side, iy, rightEdge, iy + ih };
			iy += ih;
			if (r.y1 <= m_list.y0 || r.y0 >= m_list.y1)
				continue;
			m_items[i] = { r.x0, std::max(r.y0, m_list.y0), r.x1, std::min(r.y1, m_list.y1) };
			const bool hot = int(i) == m_hover;
			switch (item.kind)
			{
			case Kind::Text: o.richBlock(texts[i], r.x0 + 1, r.y0 - 1, inner - 6, m_textSize, false, kText); break;
			case Kind::Button:
			{
				if (label(int(i)))
				{
					// A choice with a picture, as the original's: the theme's label button, no stone.
					// Its picture, and its text white; gold with the focus (the first, then the last
					// under the mouse or the keys), RollText while pressed, the content then 1 lower.
					const bool pressed = int(i) == m_pressed && hot;
					const size_t st = pressed ? size_t(Theme::State::Press) : int(i) == m_selected ? size_t(Theme::State::Rollover) : size_t(Theme::State::Default);
					const float down = pressed ? 1.0f : 0.0f;
					float tx = r.x0 + kLabelInset + 1;
					if (const ButtonArt::Icon* ic = m_art.icon(item.icon))
					{
						const float iy0 = std::round(r.y0 + (ih - kLabelIcon) / 2) - 2 + down; // (Wine: its top 9 over the text's capitals)
						o.image(ic->key, ic->bgra, ic->width, ic->height, 1, tx, iy0, tx + kLabelIcon, iy0 + kLabelIcon);
					}
					tx += kLabelIcon + kLabelGap;
					const float tw = r.x1 - tx, th = o.richHeight(texts[i], tw, m_textSize, false);
					o.setShadow(m_label->shadow[st], m_label->shadowAlpha[st]);
					o.richBlock(texts[i], tx, std::round(r.y0 + (ih - th) / 2) - 1 + down, tw, m_textSize, false, m_label->text[st], m_label->textAlpha[st]);
					o.resetShadow();
					break;
				}
				if (stone)
				{
					// A choice: the theme's stone button across the window (lit under the mouse), its
					// picture and its text dark on it; the focus rim is on one of them, the first, then the last
					// under the mouse or the keys.
					// (the skin is drawn over the whole place: its own indent leaves the gap, 3 above
					// and below; the stone then shows 1.5 inside the window's text margin)
					const float by0 = r.y0, by1 = r.y1;
					const size_t st = hot && !m_keyboard && !m_button->skin[1].empty() ? 1 : 0; // (the keys give the rim alone)
					Theme::draw(o, m_button->skin[st], r.x0 + 0.5f, by0, x0 + w - side - 0.5f, by1);
					if (int(i) == m_selected && !m_hoverOk && (!m_keyboard || int(i) == m_hover))
						o.frame(r.x0 + 2, by0 + 3, x0 + w - side - 2, by1 - 3, kFocus, 0.9f, 4, 1.5f);
					float tx = r.x0 + kStoneInset;
					if (const ButtonArt::Icon* ic = m_art.icon(item.icon))
					{
						const float iy0 = std::round(by0 + (by1 - by0 - kIcon) / 2);
						o.image(ic->key, ic->bgra, ic->width, ic->height, 1, tx, iy0, tx + kIcon, iy0 + kIcon);
						tx += kIcon + 5;
					}
					float tw = x0 + w - side - kStoneInset - tx;
					if (item.centred) // (DLL_FONT_CENTER_JUSTIFY: the game menu's)
					{
						const float natural = std::min(o.richWidth(texts[i], m_textSize, false), tw);
						tx += std::round((tw - natural) / 2);
						tw = natural + 1;
					}
					const float th = o.richHeight(texts[i], tw, m_textSize, false);
					const bool coloured = m_button->coloured;
					if (coloured)
						o.setShadow(m_button->shadow[st], m_button->shadowAlpha[st]);
					o.richBlock(texts[i], tx, std::round(by0 + (by1 - by0 - th) / 2), tw, m_textSize, false, coloured ? m_button->text[st] : kText,
						coloured ? m_button->textAlpha[st] : 1);
					o.resetShadow();
					break;
				}
				// Without the theme: its picture and its text, gold under the mouse (its own colours stay).
				float tx = r.x0;
				if (const ButtonArt::Icon* ic = m_art.icon(item.icon))
				{
					const float iy0 = std::round(r.y0 + (ih - kIcon) / 2);
					o.image(ic->key, ic->bgra, ic->width, ic->height, 1, r.x0, iy0, r.x0 + kIcon, iy0 + kIcon);
					tx = r.x0 + kIcon + 5;
				}
				const float th = o.richHeight(texts[i], r.x1 - tx, m_textSize, false);
				o.richBlock(texts[i], tx, std::round(r.y0 + (ih - th) / 2), r.x1 - tx, m_textSize, false, hot ? kHot : kText);
				break;
			}
			case Kind::Radio:
			case Kind::Check:
			{
				if (item.control == Control::PullDown)
				{
					// The theme's pull down, the chosen entry in it.
					const bool open = m_open == int(i), over = m_open < 0 && hot;
					for (size_t j = i; j < items.size() && headOf(int(j)) == int(i); ++j)
						if (m_checked[j])
						{
							m_combo.box(o, r.x0, r.y0, r.x1, r.y1, over, open);
							o.setShadow(m_combo.shadow, 0.5f);
							const float th = o.richHeight(texts[j], 4096, m_textSize, false);
							o.richText(texts[j], r.x0 + 11, r.y0 + std::round((r.y1 - r.y0 - th) / 2), m_textSize, false, m_combo.empty() ? kText : m_combo.text);
							o.resetShadow();
							break;
						}
					break;
				}
				if (item.control == Control::ListBox)
				{
					listBox(o, int(i), texts, lineHeight, { r.x0 + 1, r.y0, r.x1 - 1, r.y1 });
					break;
				}
				// The theme's check box or radio button, 6 in its control, and its text.
				const Rect box{ checkLeft + 6, r.y0 + 6, checkLeft + 6 + kCheckBox, r.y0 + 6 + kCheckBox };
				const Theme::Button* look = m_theme.loaded() ? m_theme.button(item.kind == Kind::Radio ? "GFC_Control_StandardRadioButton_Style" : "GFC_Control_StandardCheckBox_Style") : nullptr;
				using S = Theme::State;
				const size_t base = size_t(m_checked[i] ? S::Toggle : S::Default), st = hot ? size_t(m_checked[i] ? S::ToggleRollover : S::Rollover) : base;
				if (look && !look->empty())
				{
					const auto one = [&](const auto& skins) -> const Theme::Skin& { return !skins[st].empty() ? skins[st] : !skins[base].empty() ? skins[base] : skins[0]; };
					Theme::draw(o, one(look->skin), box.x0, box.y0, box.x1, box.y1);
					if (const Theme::Skin& mark = !look->mark[st].empty() ? look->mark[st] : look->mark[base]; !mark.empty())
						Theme::draw(o, mark, box.x0, box.y0, box.x1, box.y1);
				}
				else
				{
					o.frame(box.x0 + 3, box.y0 + 3, box.x1 - 3, box.y1 - 3, kEdge, 0.9f, item.kind == Kind::Radio ? 7.0f : 2.0f, 1.5f);
					if (m_checked[i])
						o.rect(box.x0 + 6, box.y0 + 6, box.x1 - 6, box.y1 - 6, kHot, 1, item.kind == Kind::Radio ? 4.0f : 1.0f);
				}
				const float th = o.richHeight(texts[i], inner - kCheckText - 4, m_textSize, false);
				o.richBlock(texts[i], checkLeft + kCheckText, r.y0 + std::round((ih - th) / 2), inner - kCheckText - 4, m_textSize, false, kText);
				break;
			}
			case Kind::Separator: break; // (only a space, as the original's)
			case Kind::Edit:
			{
				// A box to type into, as the game's: dark, a light rim; the one with the focus shows where the text goes.
				const bool focus = int(i) == m_focus;
				if (item.spinStep > 0)
				{
					// A spin box, as the original's (the diplomacy gold, seen in Wine at 1600 x 900): 24
					// high, as wide as its longest number needs (35 + 11 a figure, the World Builder's
					// rule), the theme's up and down arrows 21 x 12 at its right.
					const int figures = int(std::max(std::to_wstring(item.spinMin).size(), std::to_wstring(item.spinMax).size()));
					const float bx1 = std::min(r.x1 - 2, r.x0 + 42 + 11 * float(figures)), ax0 = bx1 - 21;
					const float by0 = r.y0 + 3, by1 = by0 + 25;
					editBox(o, r.x0 + 3, by0, ax0, by1, m_edits[i], focus);
					const Rect up{ ax0, by0, bx1, by0 + 13 }, down{ ax0, by0 + 13, bx1, by1 };
					m_spins[i] = { up, down };
					const float mx = float(m_mouseX), my = float(m_mouseY);
					for (const auto& [arrow, look, sign] : { std::tuple{ up, m_spinUp, 1.0f }, std::tuple{ down, m_spinDown, -1.0f } })
					{
						const size_t st = arrow.contains(mx, my) ? size_t(Theme::State::Rollover) : size_t(Theme::State::Default);
						if (look && !look->skin[st].empty())
							Theme::draw(o, look->skin[st], arrow.x0 - 2, arrow.y0 - (sign > 0 ? 2 : 0), arrow.x1 + 1, arrow.y1 + (sign < 0 ? 2 : 0));
						else if (look && !look->skin[0].empty())
							Theme::draw(o, look->skin[0], arrow.x0 - 2, arrow.y0 - (sign > 0 ? 2 : 0), arrow.x1 + 1, arrow.y1 + (sign < 0 ? 2 : 0));
						else
						{
							// (without the theme: a small triangle)
							const float cx = (arrow.x0 + arrow.x1) / 2, cy = (arrow.y0 + arrow.y1) / 2;
							o.rect(arrow.x0, arrow.y0, arrow.x1, arrow.y1, kButton, 0.95f, 1);
							o.line(cx - 3, cy + sign * 2, cx, cy - sign * 2, kText, 0.9f);
							o.line(cx, cy - sign * 2, cx + 3, cy + sign * 2, kText, 0.9f);
						}
					}
					break;
				}
				const float by0 = r.y0 + 3, by1 = by0 + 25;
				editBox(o, r.x0 + 3, by0, r.x1 - 3, by1, m_edits[i], focus);
				break;
			}
			case Kind::Image:
				if (const ButtonArt::Icon* ic = m_art.icon(item.icon))
				{
					// (at the size the game asks, as the original: the game menu's title 192 x 48; else 64
					// high, as wide as its proportions have it)
					const float cx = (r.x0 + r.x1) / 2;
					const float ih = item.height > 0 ? item.height : 64;
					const float hw = std::min(item.width > 0 ? item.width / 2 : ih / 2 * float(ic->width) / float(std::max(ic->height, 1u)), (r.x1 - r.x0) / 2);
					o.image(ic->key, ic->bgra, ic->width, ic->height, 1, std::round(cx - hw), r.y0 + 4, std::round(cx - hw) + 2 * hw, r.y0 + 4 + ih);
				}
				break;
			}
		}
		if (m_keyboard && m_hover >= 0 && size_t(m_hover) < m_items.size() && m_view->items[size_t(m_hover)].kind != Kind::Button) // (a label button shows it gold, a stone one by its rim)
		{
			const Rect& r = m_items[size_t(m_hover)];
			o.frame(r.x0 - 2, r.y0 + 1, r.x1 + 2, r.y1 - 1, kKeyChoice, 1, 3, 2);
		}
		o.unclip();
		// Where the list is: the theme's scroll bar, as the original's (16 wide, 20 from the window's
		// right edge, from 21 under its top to 21 over its bottom when the title scrolls too; its
		// arrow buttons 19 tall, Civ4Theme_Scroll.thm's SF_CtrlTheme_Civ4_Control_Scroll_UpButton_Style
		// GSize(16,19): seen in Wine, testgames/shots/msgtime/pics/m8-named.png, the bar at
		// x 1546..1561, y 98..553 in a window to 1581).
		if (m_scrollMax > 0)
			drawBar(o, m_barLook[0], kMain, { x0 + w - 36, titleScrolls ? y0 + 21 : m_list.y0, x0 + w - 20, titleScrolls ? y0 + h - 21 : m_list.y1 }, listHeight, scrolled, 36);
		m_ok = {};
		if (m_view->okButton)
		{
			// The OK: the theme's stone button across the window, dark text on it.
			const float bx = x0 + side, bx1 = x0 + w - side, by = y0 + h - padBottom - kControl;
			m_ok = { bx, by, bx1, by + kControl };
			if (!m_rule.empty())
				Theme::draw(o, m_rule, bx, by - kSpace - kRule, bx1, by - kSpace);
			const Theme::Skin* skin = m_button ? &m_button->skin[m_hoverOk && !m_button->skin[1].empty() ? 1 : 0] : nullptr;
			if (skin && !skin->empty())
				Theme::draw(o, *skin, bx + 0.5f, by, bx1 - 0.5f, by + kControl);
			else
			{
				o.rect(bx, by, bx1, by + kControl, m_hoverOk ? kButtonHover : kButton, 0.95f, 5);
				o.frame(bx, by, bx1, by + kControl, kEdge, 0.8f, 5, 1);
			}
			const size_t st = m_hoverOk ? 1 : 0;
			const bool coloured = m_button && m_button->coloured;
			if (coloured)
				o.setShadow(m_button->shadow[st], m_button->shadowAlpha[st]);
			o.richText(L"OK", (bx + bx1) / 2, by + (kControl - m_textSize * 1.3f) / 2, m_textSize, false, coloured ? m_button->text[st] : kText,
				coloured ? m_button->textAlpha[st] : 1, Overlay::Align::Center);
			o.resetShadow();
		}

		if (m_open >= 0)
			openList(o, texts, sh);

		// The help for what is under the mouse, in the theme's tooltip beside the window.
		if (m_hover != m_helpItem)
		{
			m_helpItem = m_hover;
			m_help = m_hover >= 0 && help ? helpText(widen(help(m_hover))) : std::wstring();
		}
		if (!m_help.empty() && m_hover >= 0 && size_t(m_hover) < m_items.size())
		{
			const float tw = 260, th = o.richHeight(m_help, tw - 20, m_helpSize, false) + 10;
			float tx = x0 - tw + 16;
			if (tx < 8)
				tx = std::min(x0 + w - 16, sw - tw - 8);
			const float ty = std::clamp(m_items[size_t(m_hover)].y0 - 10, 8.0f, std::max(8.0f, sh - th - 8));
			if (!m_tooltip.empty())
				Theme::draw(o, m_tooltip, tx, ty, tx + tw, ty + th);
			else
			{
				o.rect(tx, ty, tx + tw, ty + th, kPanel, 0.95f, 6);
				o.frame(tx, ty, tx + tw, ty + th, kEdge, 0.6f, 6, 1);
			}
			o.richBlock(m_help, tx + 10, ty + 5, tw - 20, m_helpSize, false, kText);
		}
	}
}
