#pragma once

#ifndef CIV4_HEX_MAP_H
#define CIV4_HEX_MAP_H

// A hex grid for the main map, off unless a mod's GlobalDefinesAlt sets HEX_MAP = 1. Our own
// design, nothing of the original game.
//
// The plots stay a W x H array. A plot is a pointy-top hexagon; odd rows stand half a plot further
// east ("odd-r"), y grows north. A plot has six neighbours: E, W, NE, NW, SE, SW. DIRECTION_NORTH
// and DIRECTION_SOUTH stay in the enum (the save's arrays keep eight slots) but lead nowhere.
// The geometry in world units is in core/HexGrid.h; the two must agree (tests/hex_path_test.cpp).
//
// This header stands alone (no game types). It is written in the game core's style because a mod's
// game core carries the same header: the rules of the grid have to be the same on both sides. The
// flag is one copy in each binary: the host sets its own after the XML defines are loaded, a mod's
// game core sets its own. A game without such a mod reads HEX_MAP as 0 (a missing define is 0).

namespace hexmap
{
	inline bool g_bHexMap = false;

	// DirectionTypes' values.
	enum { N = 0, NE = 1, E = 2, SE = 3, S = 4, SW = 5, W = 6, NW = 7, NUM_DIRECTIONS = 8 };

	inline const int NUM_SIDES = 6;
	// The six neighbours, clockwise from the north-east (HexGrid.h's kDirections).
	inline const int SIDES[NUM_SIDES] = { NE, E, SE, SW, W, NW };

	inline bool isSide(int iDirection) { return iDirection > N && iDirection < NUM_DIRECTIONS && iDirection != S; }

	// The step to the neighbour in a direction from a plot in row iY. False for north, south and
	// anything else that is no neighbour.
	inline bool step(int iDirection, int iY, int& iDX, int& iDY)
	{
		const int iOdd = iY & 1;
		switch (iDirection)
		{
		case E: iDX = 1; iDY = 0; return true;
		case W: iDX = -1; iDY = 0; return true;
		case NE: iDX = iOdd; iDY = 1; return true;
		case NW: iDX = iOdd - 1; iDY = 1; return true;
		case SE: iDX = iOdd; iDY = -1; return true;
		case SW: iDX = iOdd - 1; iDY = -1; return true;
		default: iDX = 0; iDY = 0; return false;
		}
	}

	inline int floorHalf(int i) { return (i - (i & 1)) / 2; }

	// Axial coordinates: q = x - floor(y / 2), r = y. A difference in axial coordinates from a
	// difference of columns and rows and the first plot's row, and back.
	inline int axialDQ(int iDX, int iDY, int iY) { return iDX - (floorHalf(iY + iDY) - floorHalf(iY)); }
	inline int offsetDX(int iDQ, int iDR, int iY) { return iDQ + (floorHalf(iY + iDR) - floorHalf(iY)); }

	inline int axialDistance(int iDQ, int iDR)
	{
		const int a = iDQ < 0 ? -iDQ : iDQ, b = iDR < 0 ? -iDR : iDR, c = iDQ + iDR < 0 ? -(iDQ + iDR) : iDQ + iDR;
		return a > b ? (a > c ? a : c) : (b > c ? b : c);
	}

	// Steps between two plots given the difference of their columns and rows (not wrapped: the
	// caller picks the way round) and the first plot's row.
	inline int distance(int iDX, int iDY, int iY) { return axialDistance(axialDQ(iDX, iDY, iY), iDY); }

	// plotXY's rule on the hex map. The game's range loops run (iDX, iDY) over the square -r..r and
	// expect the plots within r steps. The square's ring k (max(|iDX|, |iDY|) = k) has 8k cells, the
	// hex ring k has 6k plots, so each cell of the square ring stands for one plot of the hex ring
	// or for none:
	//  - a cell of the ring's top or bottom row (|iDY| = k) is the plot that many columns and rows
	//    away when that plot is k steps away, else none;
	//  - a cell of its left or right column (|iDX| = k > |iDY|) is the west or east end of the hex
	//    ring in that row.
	// So a loop over the square -r..r visits the hex disk of radius r, each plot once, and the plot
	// for (iDX, iDY) is max(|iDX|, |iDY|) steps away. Along the row itself (iDY = 0) and for the
	// neighbours the cell is the plot that many columns and rows away; elsewhere the column can
	// differ by up to |iDY| / 2. Gives the plot's difference of columns and rows from row iY.
	inline bool xyStep(int iDX, int iDY, int iY, int& iStepX, int& iStepY)
	{
		const int iAbsX = iDX < 0 ? -iDX : iDX, iAbsY = iDY < 0 ? -iDY : iDY;
		iStepX = iDX;
		iStepY = iDY;
		if (iAbsY >= iAbsX)
		{
			return distance(iDX, iDY, iY) == iAbsY;
		}
		const int iDQ = (iDX > 0) ? (iAbsX - (iDY > 0 ? iDY : 0)) : (-iAbsX - (iDY < 0 ? iDY : 0));
		iStepX = offsetDX(iDQ, iDY, iY);
		return true;
	}

	// The direction of the step (iDX, iDY) from row iY, or -1 when the two are not neighbours.
	inline int direction(int iDX, int iDY, int iY)
	{
		for (int i = 0; i < NUM_SIDES; i++)
		{
			int iSX, iSY;
			step(SIDES[i], iY, iSX, iSY);
			if (iSX == iDX && iSY == iDY)
				return SIDES[i];
		}
		return -1;
	}

	inline int opposite(int iDirection) { return iDirection < 0 ? iDirection : (iDirection + 4) % NUM_DIRECTIONS; }

	// One side clockwise / counter-clockwise. North and south (not sides) turn onto the nearest side.
	inline int turnRight(int iDirection)
	{
		switch (iDirection)
		{
		case N: return NE;
		case NE: return E;
		case E: return SE;
		case SE: return SW;
		case S: return SW;
		case SW: return W;
		case W: return NW;
		case NW: return NE;
		default: return iDirection;
		}
	}
	inline int turnLeft(int iDirection)
	{
		switch (iDirection)
		{
		case N: return NW;
		case NE: return NW;
		case E: return NE;
		case SE: return E;
		case S: return SE;
		case SW: return SE;
		case W: return SW;
		case NW: return W;
		default: return iDirection;
		}
	}

	// The side nearest to a direction a square map may have left behind (a unit's facing): north
	// becomes north-east, south becomes south-east.
	inline int nearestSide(int iDirection) { return iDirection == N ? NE : (iDirection == S ? SE : iDirection); }

	// A side's angle, clockwise from north in degrees (NE 30, E 90, SE 150, SW 210, W 270, NW 330).
	inline int sideDegrees(int iDirection)
	{
		switch (iDirection)
		{
		case NE: return 30;
		case E: return 90;
		case SE: return 150;
		case S: return 180;
		case SW: return 210;
		case W: return 270;
		case NW: return 330;
		default: return 0;
		}
	}

	// The side that points best along the way from one plot to another, given the difference of
	// columns and rows and the first plot's row; -1 for no difference.
	inline int estimate(int iDX, int iDY, int iY)
	{
		if (iDX == 0 && iDY == 0)
			return -1;
		// twice the real displacement east, and the rows north (a row is sqrt(3)/2 high)
		const int iX2 = 2 * iDX + (((iY + iDY) & 1) - (iY & 1));
		const double fX = iX2 * 0.5, fY = iDY * 0.8660254038;
		static const double afSide[NUM_SIDES][2] = { { 0.5, 0.8660254038 }, { 1, 0 }, { 0.5, -0.8660254038 }, { -0.5, -0.8660254038 }, { -1, 0 }, { -0.5, 0.8660254038 } };
		double fBest = 0;
		int iBest = -1;
		for (int i = 0; i < NUM_SIDES; i++)
		{
			const double f = fX * afSide[i][0] + fY * afSide[i][1];
			if (f > fBest + 1e-9)
			{
				fBest = f;
				iBest = SIDES[i];
			}
		}
		return iBest;
	}

	// A city's plots: itself and two rings, 19 plots in the 21 slots of the square map's fat cross
	// (the save's arrays keep 21). 0 is the city, 1-6 the first ring clockwise from the north-east,
	// 7-18 the second ring clockwise from two steps north-east, 19 and 20 are never plots.
	inline const int NUM_CITY_PLOTS_USED = 19;
	inline const int NUM_CITY_PLOT_SLOTS = 21;
	inline const int CITY_PLOT_DQ[NUM_CITY_PLOT_SLOTS] = { 0, 0, 1, 1, 0, -1, -1, 0, 1, 2, 2, 2, 1, 0, -1, -2, -2, -2, -1, 0, 0 };
	inline const int CITY_PLOT_DR[NUM_CITY_PLOT_SLOTS] = { 0, 1, 0, -1, -1, 0, 1, 2, 1, 0, -1, -2, -2, -2, -1, 0, 1, 2, 2, 0, 0 };
	// Which plots a city fills first when all else is equal: the first ring, then the second ring's
	// plots that lie between two of the first (nearer), then its six points.
	inline const int CITY_PLOT_PRIORITY[NUM_CITY_PLOT_SLOTS] = { 0, 1, 1, 1, 1, 1, 1, 3, 2, 3, 2, 3, 2, 3, 2, 3, 2, 3, 2, 4, 4 };

	// The step from a city in row iY to its plot iIndex; false for the two empty slots.
	inline bool cityPlot(int iIndex, int iY, int& iDX, int& iDY)
	{
		if (iIndex < 0 || iIndex >= NUM_CITY_PLOTS_USED)
		{
			iDX = 0;
			iDY = 0;
			return false;
		}
		iDY = CITY_PLOT_DR[iIndex];
		iDX = offsetDX(CITY_PLOT_DQ[iIndex], iDY, iY);
		return true;
	}

	// The city plot index of the plot (iDX, iDY) away from a city in row iY, or -1.
	inline int cityPlotIndex(int iDX, int iDY, int iY)
	{
		const int iDQ = axialDQ(iDX, iDY, iY);
		if (axialDistance(iDQ, iDY) > 2)
			return -1;
		for (int i = 0; i < NUM_CITY_PLOTS_USED; i++)
		{
			if (CITY_PLOT_DQ[i] == iDQ && CITY_PLOT_DR[i] == iDY)
				return i;
		}
		return -1;
	}
}

inline bool isHexMap() { return hexmap::g_bHexMap; }
inline void setHexMap(bool bHex) { hexmap::g_bHexMap = bHex; }

// How many plots a city has: NUM_CITY_PLOTS (21) on the square map, 19 on the hex map, there in
// the first 19 of the same 21 slots. Loops over a city's plots go to this; arrays and the save keep
// NUM_CITY_PLOTS.
inline int numCityPlots() { return hexmap::g_bHexMap ? hexmap::NUM_CITY_PLOTS_USED : hexmap::NUM_CITY_PLOT_SLOTS; }

#endif
