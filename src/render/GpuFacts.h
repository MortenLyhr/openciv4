#pragma once

#include <string>

namespace oc4::render
{
	// What the graphics card says of itself, for the options' recommendation (oc4options.computerSeen):
	// natively SDL's device name; in the browser WebGPU's adapter (tools/wasm/shell.html's
	// Module.oc4Gpu), whose name the browser mostly hides. The screen's width in its own pixels.
	struct GpuFacts
	{
		std::string name, vendor, architecture;
		bool fallback = false; // (a software adapter, as the browser says)
		int screenWidth = 0, threads = 0;
	};
}
