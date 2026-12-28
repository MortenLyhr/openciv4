// Safari ends a page's threads only while they run JavaScript: one that waits in WebAssembly stays for good once its program is gone, and with
// it all of that program's memory (0.6 GB for each game played). So the page says when a program is left (tools/wasm/civ4-files.js), and its
// threads then wait in JavaScript, to be ended there. Every wait of a thread goes through emscripten_futex_wait (linked with --wrap,
// CMakeLists.txt); a long one is cut into short ones, to hear of it.
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <emscripten/em_js.h>
#include <emscripten/emscripten.h>
#include <emscripten/threading.h>

// clang-format off
EM_JS(void, oc4_wait_to_be_ended, (), {
	for (const never = new Int32Array(new SharedArrayBuffer(4)); ;)
		Atomics.wait(never, 0, 0, 50);
})
// clang-format on

extern "C"
{
	std::atomic<int32_t> g_oc4Left{ 0 };
	EMSCRIPTEN_KEEPALIVE void* oc4_left() { return &g_oc4Left; }

	int __real_emscripten_futex_wait(volatile void* address, uint32_t value, double milliseconds);

	int __wrap_emscripten_futex_wait(volatile void* address, uint32_t value, double milliseconds)
	{
		constexpr double kSlice = 250;
		if (emscripten_is_main_browser_thread())
			return __real_emscripten_futex_wait(address, value, milliseconds);
		const double end = milliseconds > kSlice ? emscripten_get_now() + milliseconds : 0; // (infinity stays infinity)
		for (double left = milliseconds;;)
		{
			// (a value changed between two slices is seen as the next one begins)
			const int result = __real_emscripten_futex_wait(address, value, std::min(left, kSlice));
			if (g_oc4Left)
				oc4_wait_to_be_ended();
			if (result != -ETIMEDOUT || milliseconds <= kSlice || (left = end - emscripten_get_now()) <= 0)
				return result;
		}
	}
}
