#include "PackRead.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <stdexcept>

#ifdef __EMSCRIPTEN__
#include <atomic>
#include <emscripten/em_js.h>
#include <emscripten/threading.h>
#include <mutex>
#endif

namespace oc4::host
{
#ifdef __EMSCRIPTEN__
	namespace
	{
		// The other way to the files worker (civ4-files-worker.js, serve): a thread rings `bell`, the worker
		// reads `length` bytes from `at` in the pack to `dest` in this program's memory, puts the count read in
		// `length` and `state` to 2. The page's own reads ring the same bell.
		struct alignas(8) Channel
		{
			int32_t bell = 0;
			int32_t state = 0; // (1 asked, 2 answered)
			int32_t length = 0;
			uint32_t dest = 0;
			double at = 0;
		};
		Channel g_channel;
		std::mutex g_channelMutex;
		constexpr uint32_t kPiece = 1u << 20; // (between two pieces the worker answers the main thread)
	}

	// clang-format off
	EM_JS(int, oc4_pack_channel, (void* channel), {
		try { return civ4Files.offMain(channel); } catch (e) { return 0; }
	})
	EM_JS(double, oc4_pack_at, (const char* path), {
		try {
			const node = FS.lookupPath(UTF8ToString(path)).node;
			return node.stream_ops === civ4Files.stream_ops && typeof node.at === 'number' ? node.at : -1;
		} catch (e) {
			return -1;
		}
	})
	// clang-format on

	std::optional<PackRange> packRange(const AssetResolver&, const AssetLocation& loc)
	{
		if (!emscripten_is_main_browser_thread())
			return std::nullopt;
		static const bool open = oc4_pack_channel(&g_channel) != 0;
		if (!open)
			return std::nullopt;
		if (loc.archive && loc.entry)
		{
			const double at = oc4_pack_at(loc.archive->path().string().c_str());
			if (at < 0)
				return std::nullopt;
			return PackRange{ at + loc.entry->offset, loc.entry->size };
		}
		const double at = oc4_pack_at(loc.file.string().c_str());
		if (at < 0)
			return std::nullopt;
		std::error_code error;
		const auto size = std::filesystem::file_size(loc.file, error);
		if (error || size > UINT32_MAX)
			return std::nullopt;
		return PackRange{ at, uint32_t(size) };
	}

	std::vector<std::byte> readPack(const PackRange& range)
	{
		std::vector<std::byte> data(range.size);
		const std::lock_guard lock(g_channelMutex);
		std::atomic_ref state(g_channel.state), bell(g_channel.bell);
		for (uint32_t done = 0; done < range.size;)
		{
			const uint32_t length = std::min(kPiece, range.size - done);
			g_channel.length = int32_t(length);
			g_channel.dest = uint32_t(reinterpret_cast<uintptr_t>(data.data() + done));
			g_channel.at = range.at + done;
			state.store(1);
			bell.fetch_add(1);
			emscripten_futex_wake(&g_channel.bell, 1);
			while (state.load() == 1)
				emscripten_futex_wait(&g_channel.state, 1, INFINITY);
			if (g_channel.length <= 0)
				throw std::runtime_error("short read from the game's files");
			done += uint32_t(g_channel.length);
		}
		return data;
	}
#else
	std::optional<PackRange> packRange(const AssetResolver&, const AssetLocation&) { return std::nullopt; }
	std::vector<std::byte> readPack(const PackRange&) { throw std::logic_error("readPack is for the browser"); }
#endif
}
