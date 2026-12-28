#pragma once

#include <cstdlib>

namespace oc4::host
{
	// What the tests of a hidden game switch on by an environment variable, on one's own computer. The page has no such switches.
	inline const char* forTests([[maybe_unused]] const char* name)
	{
#ifdef __EMSCRIPTEN__
		return nullptr;
#else
		return std::getenv(name);
#endif
	}
}
