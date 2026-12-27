# Game core survey for hex (2026-12-25, read-only; line numbers of gamecore `ba7c37f`)

Paths under `gamecore/CvGameCoreDLL/`. Nothing was run. Use it as a map, check before trusting.

## Traps
1. **Deltas alone are not enough in odd-r** (row parity matters). Wrong as they stand: `directionXY(int,int)`, `plotCityXY(int,int)`, `estimateDirection(int,int)`, `CvCity::cultureDistance(dx,dy)`, and every `plotDistance(0,0,dx,dy)` / `stepDistance(0,0,dx,dy)`: CvCity.cpp:4736; CvPlayerAI.cpp:14407 (written `(iDX,iDY,0,0)`), 15396, 16099; CvUnitAI.cpp:15698.
2. The A* is in the host (`apps/oc4core/FAStar.cpp`, table W,S,E,N,NW,SW,SE,NE; `bCardinalOnly` = first 4). `bCardinalOnly=true` is used once: CvMap.cpp:1372 calculateAreas for water.
3. Two river bits a plot; a hex has three own edges.
4. 84 `plotXY` range loops, 69 with no distance bound. The square -r..r holds the whole hex disk of radius r.
5. Table getters (`getPlotDirectionX` ...) cannot express parity or "no neighbour".
6. `CvPlot::setPlotType` 4895-4925 walks the directions in circular order counting area changes: NULL for N/S would add false changes. Water merge there uses 4 cardinals (4847-4852).
7. Unit facing: default `DIRECTION_SOUTH` (CvUnit.cpp:98, 332); rotation `(±1)%8` at 10364/10371 lands on N/S; old values may be N/S.
8. CvUnitAI 10824, 10902, 16578 with `bFollow` use r=1 and only `canMoveInto` (no adjacency test).

## Primitives
- CvDefines.h:51-56: `DIRECTION_RADIUS 1`, `NUM_CITY_PLOTS 21`, `CITY_PLOTS_RADIUS 2`, `CITY_PLOTS_DIAMETER 5`.
- CvGameCoreUtils.h (inline, so the host has its own copies): 144 plotDistance, 170 stepDistance, 175 plotDirection, 187 plotCardinalDirection, 192 plotXY, 197/209 directionXY.
- CvGameCoreUtils.cpp: 31 plotCity, 36/48 plotCityXY, 53 getOppositeCardinalDirection, 58 cardinalDirectionToDirection, 74 isCardinalDirection, 87 estimateDirection, 114 directionAngle.
- CvGlobals.cpp: 233-271 direction tables, 273-285 city plot X/Y (0 centre, 1-8 inner, 9-20 outer), 287 priority, 294 XY to city index, 307/319 turn right/left, 331 XY to direction.

## Unfiltered square loops (function names)
CvCityAI:4503 AI_neededAirDefenders; CvDLLWidgetData:2124 (must match CvPlayer:5012 canFound MIN_CITY_RANGE); CvGame:1157; CvGameInterface:258, 309; CvMap:602 syncRandPlot, 868 findWater; CvMapGenerator:227, 802, 857; CvPlayer:1543, 4708, 5012; CvPlayerAI:1699, 2911, 15344, 15647, 15721, 16942, and distance computed but not bounding: 2717, 2819, 14469, 14533, 16696, 14409, 16096; CvPlot:840 nukeExplosion, 1281 isFreshWater, 1676 changeAdjacentSight, 1967 updateSeeFromSight, 4261 setIrrigated; CvUnit:3714, 4665 updatePlunder, 8229, 10527; CvUnitAI:7542, 9640, 11242, 11299, 15433, 15891, 16095, 16389, 16863, 16936, 15697. CvPlot:1530 uses a Manhattan ring.

## Direct coordinate use
CvPlot:1737, 1782 (line of sight); CvGameCoreUtils.cpp:1506 `plot(parentX,nodeY)` ship corner rule; ~1470 straight penalty in pathCost; CvMap.cpp:739 findCity; CvGameTextMgr:1324, 1336; CvUnitAI:10293, 10425-10445; host main.cpp:1330 numpad.

## Rivers (CvPlot)
- `m_bNOfRiver` = river on the south edge, flow in `m_eRiverWEDirection`; `m_bWOfRiver` = river on the east edge, flow in `m_eRiverNSDirection`. Setters 4073/4120.
- `m_abRiverCrossing` bool[8], lazily allocated (7044), saved (read 8571-8576, write 8806-8813: count byte 0 or 8, then the array).
- 1375 isRiverMask, 1405 isRiverCrossingFlowClockwise (cardinals only, asserts), 1439 isRiverSide, 1461 isRiver, 1467 isRiverConnection, 6896/6914 updateRiverCrossing, 4177 getInlandCorner, 4211 hasCoastAtSECorner, 3499 isRiverNetwork, 3593 isTradeNetworkConnected, 2160 river-side improvements, 2719 bridge rule; CvUnit:7803 combat; CvGameTextMgr:1901, 2254-2270.
- Generation CvMapGenerator: 299 addRivers, 372 doRiver (walks plot corners in 4 directions), 535 addRiver, 1113 getRiverValueAtPlot, 938 eraseRivers.
- Fresh water 1257, irrigation 1344, 4248, 4274 (uses the host's A*).

## Line of sight (CvPlot.cpp)
changeAdjacentSight 1627 (range+1 "outer ring" for non-air; full square loop; facing units blink the 3x3), canSeePlot 1701 (never checks range itself), canSeeDisplacementPlot 1735 (recursive from target to source through the previous plots nearest the straight line; outer ring needs from >= through(previous) and (from > through(previous) or target seeFrom > from)), shouldProcessDisplacementPlot 1812 (cone by atan2, 8-entry table), updateSeeFromSight 1950.

## Pathfinding callbacks (CvGameCoreUtils.cpp)
1335 pathHeuristic `stepDistance*1000`; 1341 pathCost (+1 if both x and y change: remove on hex); pathValid 1502-1511 ships may not cut between two land plots (remove on hex); 1684 stepHeuristic.

## Saved sizes (keep)
CvCity.cpp:11856/12094 `m_pabWorkingPlot[21]`; CvCityAI.cpp:9421/9455 best builds [21]; CvPlot river crossing [8]; CvUnit.cpp:11324/11428 facing.

## Areas, culture, cities
8-direction loops: isAdjacentToArea 1082, shareAdjacentArea, isAdjacentToLand 1146, isCoastalLand 1170, waterArea 3780, updatePlotGroup 6476, canHaveFeature 3453. 4-cardinal rules: calculateCulturalOwner 2948, doFeature growth 8143, isRiverSide, CvPlayerAI:15853. Culture: CvCity 7385, 11210, cultureDistance 4734, cultureStrength 4740. City-plot count used as a number: CvPlayer 1008, 1117; CvPlayerAI 1749, 1794, 2126, 2254-2260, 2471, 2487, 14778, 16183; CvCityAI 3577, 6643, 6867, 8254; CvGame 1742, 3839. AI_foundValue CvPlayerAI ~1640-2490. Normalize CvGame 960-1922.

## Units
Adjacency by `stepDistance==1`: CvSelectionGroup:2978, 3382. 8-neighbour loops CvUnit: 3519, 4320, 4722/4915/5079, 9199/9350. Ranges by plotDistance: 3756, 3993, 4080, 4173, 8198, 11774, 11881. Facing set at 9269, 1258-1268, 2618-2628.

## AI
No `(d+4)%8`, no arrays indexed by direction found in the AI files; they loop directions and test NULL. Tuning points: AI_adjacentPotentialAttackers CvPlayerAI:8495, AI_searchRange 16430, DANGER_RANGE, AI_getPlotDefendersNeeded 7537-7558.

## Python and exports
- Parity problem in the int forms exposed to Python: `directionXY`, `plotCityXY`, `estimateDirection`, CyCity `cultureDistance`.
- Exported to the host: the table getters, `estimateDirection`, `isCardinalDirection`, river flags and flows, `isRiverCrossing`, `CvMap::plot`, `pointToPlot`, `getFacingDirection`. Not exported: turn-direction getters. `plotDirection`, `plotXY`, `plotDistance`, `stepDistance` are inline.
- `plotXToPointX`, `pointXToPlotX` (CvMap.cpp ~915-950): square cells.
