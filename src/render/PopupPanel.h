#pragma once

// The game's popups over the map: a window in the theme's look (its frame and glass, its
// standard buttons) with the popup's header, texts, pictures and buttons (their art cut from
// the interface's button atlases), radio buttons and checkboxes, a scrolling list when it is
// long, and an OK button when the popup has one.
// The help for the item under the mouse comes from the host, next to the panel.

#include "render/ButtonArt.h"
#include "render/Controls.h"
#include "render/MapWindow.h"
#include "render/Overlay.h"
#include "render/Theme.h"

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace oc4::render
{
	class PopupPanel
	{
	public:
		PopupPanel(ButtonArt& art, Theme& theme) : m_art(art), m_theme(theme) {}
		// The theme was loaded again: its looks are read anew at the next draw.
		void themeChanged()
		{
			m_skinsRead = false;
			m_button = m_label = m_spinUp = m_spinDown = nullptr;
		}

		void set(const MapWindow::PopupView* view);
		bool active() const { return m_view.has_value(); }
		bool contains(int x, int y) const { return active() && (m_panel.contains(float(x), float(y)) || (m_open >= 0 && m_openBox.contains(float(x), float(y)))); }

		// Input in window pixels. While it is up the panel takes every click and key; the
		// wheel only over it. The arrows go through what can be chosen, and Return does it.
		void hover(int x, int y);
		// The left button pressed on it (a choice shows pressed while it is held), and let go.
		void press(int x, int y);
		void release();
		bool click(int x, int y);
		bool wheel(int x, int y, int delta, bool anywhere = false); // (anywhere: not only over it)
		// Its list's grip pressed (whether it was): the list follows the mouse until let go.
		bool pressGrip(int x, int y);
		void dragGrip(int y);
		void releaseGrip() { m_gripHeld = kNone; }
		bool gripHeld() const { return m_gripHeld != kNone; }
		bool key(unsigned virtualKey);
		// A character typed (WM_CHAR): into the edit box that has the focus.
		bool character(wchar_t c);
		std::optional<MapWindow::PopupAnswer> takeAnswer() { return std::exchange(m_answer, std::nullopt); }

		void draw(Overlay& overlay, const std::function<std::string(int item)>& help);
		// The keys have chosen something (Tab started it), or the focus is on a choice with a picture
		// (the original's arrows move it at once): the arrows are the popup's, not the map's.
		bool keyboardChoice() const { return m_keyboard || m_selected >= 0; }
		// An edit box has the focus: typing goes into it.
		bool editing() const { return active() && m_focus >= 0; }

	private:
		struct Rect
		{
			float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
			bool contains(float x, float y) const { return x >= x0 && x < x1 && y >= y0 && y < y1; }
		};
		void answer(int item);
		void choose(int item); // as a click on it
		void moveChoice(int delta, bool round = true);
		// A choice with a picture: the theme's label button (its picture and text, no stone).
		bool label(int item) const;
		void spin(size_t item, int sign); // a spin box's arrow: its number a step up or down, kept in its bounds

		ButtonArt& m_art;
		Theme& m_theme;
		ComboLook m_combo;
		EditLook m_editLook;
		void editBox(Overlay& o, float x0, float y0, float x1, float y1, const std::wstring& text, bool focus);

		// Its scroll bars: its own list's (kMain), the open pull down's list's (kOpen), a list box's
		// (its first entry).
		static constexpr int kMain = -1, kOpen = -2, kNone = -3;
		struct BarLook
		{
			Theme::Skin shaft, grip, up, down;
			float arrow = 19; // how long its arrows are
		};
		struct Bar
		{
			int of = kNone;
			Rect grip{}, track{}, up{}, down{};
			float max = 0, step = 0, shown = 0;
		};
		std::array<BarLook, 3> m_barLook; // the window's, a table's, the pull down's list's
		std::vector<Bar> m_bars;          // as drawn
		float& scrollOf(int bar) { return bar == kMain ? m_scroll : bar == kOpen ? m_openScroll : m_listScroll[size_t(bar)]; }
		void listBox(Overlay& o, int head, const std::vector<std::wstring>& texts, float lineHeight, const Rect& place);
		void openList(Overlay& o, const std::vector<std::wstring>& texts, float screenHeight);
		void drawBar(Overlay& o, const BarLook& look, int of, const Rect& bar, float shown, float whole, float step);

		// A pull down's or list box's first entry, where it is drawn; whether an item is a later one.
		using Control = MapWindow::PopupView::Item::Control;
		int headOf(int item) const;
		bool entry(int item, Control control) const;
		bool stop(int item) const; // what the keys go to and a click chooses
		void choseEntry(int item);
		int m_open = -1;     // the pull down whose list is open (its first entry)
		float m_openScroll = 0;
		Rect m_openBox{}, m_openRowsBox{};
		std::vector<float> m_listScroll; // per item: a list box's, at its first entry
		std::vector<std::pair<int, Rect>> m_listBoxes; // where they are drawn
		bool m_skinsRead = false;
		Theme::Skin m_rule; // the theme's line over the OK button
		Theme::Skin m_glass, m_frame, m_tooltip; // the theme's window and tooltip (empty: our own look)
		const Theme::Button* m_button = nullptr; // its standard button
		const Theme::Button* m_label = nullptr;  // its label button (a choice with a picture)
		const Theme::Button *m_spinUp = nullptr, *m_spinDown = nullptr; // a spin box's arrows
		std::vector<std::pair<Rect, Rect>> m_spins; // per item: a spin box's up and down arrows where drawn (empty: none)
		float m_headerSize = 22, m_textSize = 16, m_helpSize = 14; // its fonts
		std::optional<MapWindow::PopupView> m_view;
		std::vector<bool> m_checked; // per item: the radio button chosen, the checkbox ticked
		std::vector<std::wstring> m_edits; // per item: an edit box's text
		int m_focus = -1;                  // the edit box typed into
		std::optional<MapWindow::PopupAnswer> m_answer;
		bool m_answered = false;
		float m_scroll = 0, m_scrollMax = 0;
		int m_gripHeld = kNone;    // the bar whose grip is held
		float m_gripGrab = 0;      // (where on it it was taken)
		Rect m_panel, m_list, m_ok;
		std::vector<Rect> m_items; // where each item was drawn (empty: not shown)
		int m_hover = -1, m_helpItem = -2;
		int m_selected = -1; // the choice with the focus (gold): the first, then the last under the mouse or the keys
		int m_pressed = -1;  // the choice the left button went down on
		bool m_hoverOk = false;
		bool m_keyboard = false; // what m_hover says was chosen with the keys, not the mouse
		int m_scrollTo = -1;     // the item to bring into the list at the next draw
		std::wstring m_help;
		int m_mouseX = -1, m_mouseY = -1;
	};
}
