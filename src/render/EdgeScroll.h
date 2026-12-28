#pragma once

// Scrolling the map with the mouse at the window's edge, as the original does; an option, on by
// default (the options' Game tab, profile.ini edgeScroll; --no-edge-scroll turns it off for a run).
// In the browser the band is wider, and the map goes on scrolling once the mouse has left the
// game's window across an edge (shell.html says which way, MapWindow.cpp asks it).

namespace oc4::render
{
	// The way the mouse at (px, py) in a w x h window pans the map: x -1 left / 1 right, y 1 up
	// (forward) / -1 down; 0 0 away from the edges, outside the window or with the option off.
	struct EdgeScrollMove
	{
		int x = 0, y = 0;
	};

	constexpr int kEdgeScrollBand = 3; // pixels from the edge
	// In a browser's window the mouse stops at the screen's edge only in full screen, and a
	// browser's frame and a page's edge are easy to cross: 10 of the page's pixels (CSS pixels,
	// times the screen's density). Our choice, not the original's (which has only its window).
	constexpr int kEdgeScrollBandWeb = 10;

	inline EdgeScrollMove edgeScrollMove(bool on, int px, int py, int w, int h, int band = kEdgeScrollBand)
	{
		EdgeScrollMove m;
		if (!on || px < 0 || py < 0 || px >= w || py >= h)
			return m;
		if (py < band)
			m.y = 1;
		else if (py >= h - band)
			m.y = -1;
		if (px < band)
			m.x = -1;
		else if (px >= w - band)
			m.x = 1;
		return m;
	}

	// The way the page says the mouse left the game's window (shell.html, Module.oc4EdgeOut):
	// (x + 1) * 3 + (y + 1), with x and y as above; 4 (or anything else) is still.
	inline EdgeScrollMove edgeScrollOut(int code)
	{
		if (code < 0 || code > 8)
			return {};
		return { code / 3 - 1, code % 3 - 1 };
	}

	// The option: the profile's (on unless the player turned it off), or off for the session when
	// forced (--no-edge-scroll, scripted runs) until the player chooses in the options.
	class EdgeScrollOption
	{
	public:
		bool on() const { return !m_forcedOff && m_on; }
		void set(bool on) { m_on = on; }
		void forceOff() { m_forcedOff = true; }
		void choose(bool on) { m_forcedOff = false; m_on = on; }

	private:
		bool m_on = true, m_forcedOff = false;
	};
}
