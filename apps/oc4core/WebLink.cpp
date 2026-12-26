#ifdef __EMSCRIPTEN__
#include "WebLink.h"

#include <emscripten.h>
#include <emscripten/em_js.h>
#include <pthread.h>

#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <vector>

namespace
{
	struct Stream
	{
		std::string address;            // (to be opened; empty once it is)
		std::vector<char> out, in;
		size_t read = 0;                // (of `in`)
		bool open = false, ended = false, shut = false;
	};
	std::mutex g_mutex;
	std::condition_variable g_changed;
	std::map<uint32_t, Stream> g_streams;
	uint32_t g_next = 1;
}

// Under Node (Starter.h, HandedFile). What may block is asked again a little later: whether a file number waits is its other side's business.
EM_JS(int, oc4_node_read, (int file, char* data, int size), {
	const fs = process.getBuiltinModule('fs'), wait = new Int32Array(new SharedArrayBuffer(4));
	for (;;) {
		try {
			return fs.readSync(file, HEAPU8, data, size, null);
		} catch (e) {
			if (e.code !== 'EAGAIN')
				return 0;
			Atomics.wait(wait, 0, 0, 3);
		}
	}
});
EM_JS(int, oc4_node_write, (int file, const char* data, int size), {
	const fs = process.getBuiltinModule('fs'), wait = new Int32Array(new SharedArrayBuffer(4));
	for (;;) {
		try {
			return fs.writeSync(file, HEAPU8, data, size);
		} catch (e) {
			if (e.code !== 'EAGAIN')
				return 0;
			Atomics.wait(wait, 0, 0, 3);
		}
	}
});

extern "C" int oc4_handed_read(int file, char* data, int size) { return oc4_node_read(file, data, size); }
extern "C" int oc4_handed_write(int file, const char* data, int size) { return oc4_node_write(file, data, size); }

// (all of these on the links' own thread)
EM_JS_DEPS(oc4_weblink, "malloc,free,$UTF8ToString");
EM_JS(void, oc4_weblink_open, (uint32_t id, const char* address), {
	const all = (globalThis.oc4Links ??= new Map());
	let socket;
	try {
		socket = new WebSocket(UTF8ToString(address));
	} catch {
		_oc4_weblink_event(id, 2, 0, 0);
		return;
	}
	socket.binaryType = 'arraybuffer';
	all.set(id, socket);
	socket.onopen = () => _oc4_weblink_event(id, 1, 0, 0);
	socket.onclose = () => { all.delete(id); _oc4_weblink_event(id, 2, 0, 0); };
	socket.onmessage = e => {
		const bytes = new Uint8Array(e.data), at = _malloc(bytes.length);
		HEAPU8.set(bytes, at);
		_oc4_weblink_event(id, 3, at, bytes.length);
		_free(at);
	};
});
EM_JS(void, oc4_weblink_send, (uint32_t id, const char* data, size_t size), {
	const socket = globalThis.oc4Links?.get(id), most = 256 << 10; // (a server takes messages up to a size)
	for (let at = 0; at < size; at += most)
		socket?.send(HEAPU8.slice(data + at, data + Math.min(size, at + most)));
});
EM_JS(void, oc4_weblink_close, (uint32_t id), { globalThis.oc4Links?.get(id)?.close(); });
EM_JS(void, oc4_weblink_run, (), { setInterval(() => _oc4_weblink_pump(), 4); });

extern "C"
{
	EMSCRIPTEN_KEEPALIVE void oc4_weblink_event(uint32_t id, int what, const char* data, size_t size)
	{
		std::lock_guard lock(g_mutex);
		const auto at = g_streams.find(id);
		if (at == g_streams.end())
			return;
		Stream& s = at->second;
		if (what == 1)
			s.open = true;
		else if (what == 2)
			s.ended = true;
		else
		{
			if (s.read > (1u << 20) || s.read == s.in.size())
			{
				s.in.erase(s.in.begin(), s.in.begin() + ptrdiff_t(s.read));
				s.read = 0;
			}
			s.in.insert(s.in.end(), data, data + size);
		}
		g_changed.notify_all();
	}

	// What the other threads want done.
	EMSCRIPTEN_KEEPALIVE void oc4_weblink_pump()
	{
		struct Job
		{
			uint32_t id;
			std::string address;
			std::vector<char> out;
			bool shut;
		};
		std::vector<Job> jobs;
		{
			std::lock_guard lock(g_mutex);
			for (auto& [id, s] : g_streams)
				if (!s.address.empty() || (s.open && !s.ended && !s.out.empty()) || s.shut)
				{
					jobs.push_back({ id, std::exchange(s.address, {}), s.open ? std::exchange(s.out, {}) : std::vector<char>(), s.shut });
				}
			std::erase_if(g_streams, [](const auto& s) { return s.second.shut; });
		}
		for (const Job& job : jobs)
		{
			if (!job.address.empty() && !job.shut)
				oc4_weblink_open(job.id, job.address.c_str());
			if (!job.out.empty())
				oc4_weblink_send(job.id, job.out.data(), job.out.size());
			if (job.shut)
				oc4_weblink_close(job.id);
		}
	}
}

namespace oc4::host::weblink
{
	uint32_t connect(const std::string& address, int milliseconds, const std::atomic<bool>& cancel)
	{
		static const bool running = [] {
			pthread_t thread;
			const auto run = [](void*) -> void* {
				// (a page one has gone back from is kept as it is, with its links: they end, and it is loaded anew when it is shown again)
				MAIN_THREAD_ASYNC_EM_ASM({
					addEventListener('pagehide', () => PThread.terminateAllThreads());
					addEventListener('pageshow', e => { if (e.persisted) location.reload(); });
				});
				oc4_weblink_run();
				emscripten_exit_with_live_runtime();
			};
			return pthread_create(&thread, nullptr, run, nullptr) == 0 && pthread_detach(thread) == 0;
		}();
		if (!running)
			return 0;
		std::unique_lock lock(g_mutex);
		const uint32_t id = g_next++;
		g_streams[id].address = address;
		for (int waited = 0; waited < milliseconds && !cancel; waited += 50)
		{
			g_changed.wait_for(lock, std::chrono::milliseconds(50));
			if (g_streams[id].open)
				return id;
			if (g_streams[id].ended)
				break;
		}
		g_streams[id].shut = true;
		return 0;
	}

	bool send(uint32_t link, const char* data, size_t size)
	{
		std::lock_guard lock(g_mutex);
		const auto at = g_streams.find(link);
		if (at == g_streams.end() || at->second.ended || at->second.shut)
			return false;
		at->second.out.insert(at->second.out.end(), data, data + size);
		return true;
	}

	bool receive(uint32_t link, char* data, size_t size, int milliseconds)
	{
		std::unique_lock lock(g_mutex);
		while (size > 0)
		{
			const auto there = [&] {
				const auto at = g_streams.find(link);
				return at == g_streams.end() || at->second.shut || at->second.ended || at->second.in.size() > at->second.read;
			};
			if (!g_changed.wait_for(lock, std::chrono::milliseconds(milliseconds), there))
				return false;
			const auto at = g_streams.find(link);
			if (at == g_streams.end() || at->second.shut || at->second.in.size() == at->second.read)
				return false;
			Stream& s = at->second;
			const size_t n = std::min(size, s.in.size() - s.read);
			std::copy_n(s.in.begin() + ptrdiff_t(s.read), n, data);
			s.read += n;
			data += n;
			size -= n;
		}
		return true;
	}

	bool readable(uint32_t link)
	{
		std::lock_guard lock(g_mutex);
		const auto at = g_streams.find(link);
		return at == g_streams.end() || at->second.ended || at->second.in.size() > at->second.read;
	}

	void shut(uint32_t link)
	{
		std::lock_guard lock(g_mutex);
		if (const auto at = g_streams.find(link); at != g_streams.end())
			at->second.shut = true;
		g_changed.notify_all();
	}
}
#endif
#ifndef __EMSCRIPTEN__
#include "WebLink.h"

// (a program that is no browser's has sockets: a server's lobby is for those in WebAssembly)
namespace oc4::host::weblink
{
	uint32_t connect(const std::string&, int, const std::atomic<bool>&) { return 0; }
	bool send(uint32_t, const char*, size_t) { return false; }
	bool receive(uint32_t, char*, size_t, int) { return false; }
	bool readable(uint32_t) { return true; }
	void shut(uint32_t) {}
}
#endif
