# The mark of the rules this build plays by, for multiplayer: two games stay alike only with the same
# game core and the same running of orders and turns. A hash of those sources (line ends apart: a
# checkout on Windows may have others), so that two builds of the same source on two systems agree.
#   cmake -DROOT=<source folder> -DOUT=<header> -P tools/rules-mark.cmake
file(GLOB core RELATIVE "${ROOT}" "${ROOT}/gamecore/CvGameCoreDLL/*.cpp" "${ROOT}/gamecore/CvGameCoreDLL/*.h")
list(SORT core)
set(all "")
foreach(file IN LISTS core ITEMS
		apps/oc4core/FAStar.cpp apps/oc4core/GameSession.cpp apps/oc4core/Net.cpp apps/oc4core/OrderCheck.h apps/oc4core/OrderRules.h
		apps/oc4core/SaveFile.cpp apps/oc4core/StatePiece.cpp apps/oc4core/TurnWorker.cpp apps/oc4core/Utility.cpp)
	file(READ "${ROOT}/${file}" text)
	string(REPLACE "\r" "" text "${text}")
	string(SHA256 one "${text}")
	string(APPEND all "${file} ${one}\n")
endforeach()
string(SHA256 mark "${all}")
string(SUBSTRING "${mark}" 0 16 mark)
file(WRITE "${OUT}" "#pragma once\n#define OC4_RULES_MARK \"${mark}\"\n")
