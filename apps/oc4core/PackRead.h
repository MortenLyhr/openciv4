#pragma once

#include "core/AssetResolver.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace oc4::host
{
	// In the browser the game's files are one pack in the browser's storage, read by a worker of the page
	// (tools/wasm/civ4-files.js). A read on the main thread waits there for that worker; a read on another
	// thread is passed to the main thread and waits there all the same. These two let another thread ask the
	// worker itself, so the main thread waits for nothing.
	struct PackRange
	{
		double at = 0; // (the pack is larger than 4 GB)
		uint32_t size = 0;
	};

	// Where a file's bytes are in the pack: on the main thread, and only in the browser. None for a file not in
	// the pack (a mod's, the player's own) and on other systems: read those as before.
	std::optional<PackRange> packRange(const AssetResolver& assets, const AssetLocation& loc);

	// The bytes, from the worker. Not on the main thread. Throws on a short read.
	std::vector<std::byte> readPack(const PackRange& range);
}
