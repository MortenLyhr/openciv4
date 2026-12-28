#pragma once

// Development: OC4_TIMES=1 says when each part of a round happened, on a clock that all programs of one computer share
// (tools/spike/rounds.sh puts the referee's and the players' together).

#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace oc4::host
{
	inline bool timesWanted()
	{
		static const bool on = std::getenv("OC4_TIMES") != nullptr;
		return on;
	}
	inline double timesNow() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
	template <typename... A> void stamp(const char* what, A... a)
	{
		if (!timesWanted())
			return;
		char line[200];
		std::snprintf(line, sizeof(line), what, a...);
		std::printf("T %.1f %s\n", timesNow(), line);
	}
	inline bool timesShown = false; // (a state was taken: the next picture has it)
}
