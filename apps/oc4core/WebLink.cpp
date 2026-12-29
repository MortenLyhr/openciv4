#ifdef __EMSCRIPTEN__
#include "WebLink.h"

#include <emscripten.h>
#include <emscripten/em_js.h>
#include <emscripten/proxying.h>
#include <pthread.h>

#include <chrono>
#include <condition_variable>
#include <cstring>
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
	pthread_t g_thread{};

	std::mutex g_directMutex;
	std::map<uint32_t, std::vector<char>> g_directOut;
	std::map<uint32_t, size_t> g_directBuffered; // (what the browser still holds of each, as last seen: directWaiting)
	void (*g_directHandler)(uint32_t, oc4::host::weblink::DirectEvent, const char*, size_t) = nullptr;
	void (*g_ableAnswer)(int) = nullptr;
	std::atomic<bool> g_runs = false, g_woken = false;
}

extern "C" void oc4_weblink_pump();

namespace
{
	// What was just given to be sent goes out now, not at the links' thread's next look (every 4 ms): told once, however much is given meanwhile.
	void wake()
	{
		if (g_runs && !g_woken.exchange(true))
			if (!emscripten_proxy_async(emscripten_proxy_get_system_queue(), g_thread, [](void*) { g_woken = false; oc4_weblink_pump(); }, nullptr))
				g_woken = false;
	}
}

extern "C" EMSCRIPTEN_KEEPALIVE void oc4_direct_able(int able)
{
	if (g_ableAnswer)
		g_ableAnswer(able);
}

extern "C" EMSCRIPTEN_KEEPALIVE void oc4_direct_event(uint32_t id, int what, const char* data, size_t size)
{
	if (g_directHandler)
		g_directHandler(id, static_cast<oc4::host::weblink::DirectEvent>(what), data, size);
}

// The page's own thread makes the ways, and the links' thread gets each one's channel: a page busy with a turn still hears of what comes.
EM_JS_DEPS(oc4_direct, "free,$stringToNewUTF8,$lengthBytesUTF8,$UTF8ToString,$PThread");
EM_JS(void, oc4_direct_make, (uint32_t id, int offers, char* stun, pthread_t thread), {
	const helper = UTF8ToString(stun), all = (globalThis.oc4Direct ??= new Map());
	_free(stun);
	const ended = () => { if (all.delete(id)) { peer?.close(); _oc4_direct_event(id, 2, 0, 0); } };
	let peer;
	all.set(id, null);
	try {
		peer = new RTCPeerConnection({ iceServers: helper ? [{ urls: helper }] : [] });
	} catch {
		ended();
		return;
	}
	const tell = what => { const words = JSON.stringify(what), text = stringToNewUTF8(words); _oc4_direct_event(id, 4, text, lengthBytesUTF8(words)); _free(text); };
	const give = channel => PThread.pthreads[thread]?.postMessage({ oc4Direct: id, channel }, [channel]);
	const early = [];
	let work = Promise.resolve();
	const next = todo => { work = work.then(todo).catch(e => { console.log('direct link: ' + e.message); ended(); }); };
	all.set(id, { peer, hear: what => next(async () => {
		if (what.d) {
			await peer.setRemoteDescription(what.d);
			for (const c of early.splice(0))
				await peer.addIceCandidate(c);
			if (what.d.type === 'offer') {
				await peer.setLocalDescription();
				tell({ d: peer.localDescription });
			}
		} else if (!peer.remoteDescription)
			early.push(what.c);
		else
			await peer.addIceCandidate(what.c);
	}) });
	peer.onicecandidate = e => { if (e.candidate) tell({ c: e.candidate }); };
	peer.onconnectionstatechange = () => { if (peer.connectionState === 'failed' || peer.connectionState === 'closed') { console.log('direct link: ' + peer.connectionState); ended(); } };
	peer.ondatachannel = e => { try { give(e.channel); } catch { ended(); } };
	if (offers)
		next(async () => {
			give(peer.createDataChannel('game'));
			await peer.setLocalDescription();
			tell({ d: peer.localDescription });
		});
	setTimeout(() => { if (all.has(id) && peer.connectionState !== 'connected') ended(); }, 30000);
});
// (what the page could offer another one, were it asked: the kinds of its ways, never the ways themselves)
EM_JS(void, oc4_direct_try, (char* stun), {
	const helper = UTF8ToString(stun);
	_free(stun);
	let peer, best = 0, said = false;
	const say = () => { if (!said) { said = true; try { peer?.close(); } catch {} _oc4_direct_able(best); } };
	try {
		peer = new RTCPeerConnection({ iceServers: helper ? [{ urls: helper }] : [] });
		peer.createDataChannel('try');
		peer.onicecandidate = e => {
			if (!e.candidate)
				return say();
			const kind = e.candidate.type || /typ (\w+)/.exec(e.candidate.candidate)?.[1];
			best = Math.max(best, kind === 'srflx' || kind === 'prflx' ? 2 : kind === 'host' ? 1 : 0);
			if (best === 2)
				say();
		};
		peer.setLocalDescription().catch(say);
		setTimeout(say, 20000); // (the browser says when it has looked everywhere; this is for one that never does, and long, as a page that is loading the game is slow to hear)
	} catch {
		say();
	}
});
EM_JS(void, oc4_direct_hear, (uint32_t id, char* words), {
	const text = UTF8ToString(words);
	_free(words);
	try {
		globalThis.oc4Direct?.get(id)?.hear(JSON.parse(text));
	} catch {}
});
EM_JS(void, oc4_direct_end, (uint32_t id), {
	const one = globalThis.oc4Direct?.get(id);
	globalThis.oc4Direct?.delete(id);
	one?.peer.close();
});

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
		const [url, key] = UTF8ToString(address).split(' '); // (a referee's, or a player's whose page is not the server's own)
		socket = key ? new WebSocket(url, ['oc4-key', key]) : new WebSocket(url);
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
EM_JS(void, oc4_weblink_run, (), {
	const channels = (globalThis.oc4Channels = new Map());
	globalThis.addEventListener?.('message', e => { // (a direct link's channel, from the page's thread: oc4_direct_make)
		const id = e.data?.oc4Direct, channel = e.data?.channel;
		if (!channel)
			return;
		channel.binaryType = 'arraybuffer';
		channels.set(id, channel);
		const open = () => _oc4_direct_event(id, 1, 0, 0);
		channel.onerror = e => console.log('direct link: ' + (e.error?.message || 'an error'));
		channel.onclose = () => { if (channels.delete(id)) { console.log('direct link: closed'); _oc4_direct_event(id, 2, 0, 0); } };
		channel.onmessage = m => {
			const bytes = new Uint8Array(m.data), at = _malloc(bytes.length);
			HEAPU8.set(bytes, at);
			_oc4_direct_event(id, 3, at, bytes.length);
			_free(at);
		};
		if (channel.readyState === 'open')
			open();
		else
			channel.onopen = open;
	});
	setInterval(() => _oc4_weblink_pump(), 4);
});
EM_JS(double, oc4_channel_buffered, (uint32_t id), {
	const channel = globalThis.oc4Channels.get(id);
	return channel ? channel.bufferedAmount : -1;
});
EM_JS(void, oc4_channel_send, (uint32_t id, const char* data, size_t size), {
	const channel = globalThis.oc4Channels.get(id);
	try {
		for (let at = 0; at < size; at += 65536)
			channel?.send(HEAPU8.slice(data + at, data + Math.min(size, at + 65536)));
	} catch (e) { // (closed, or more waits than it can take)
		if (globalThis.oc4Channels.delete(id)) {
			console.log('direct link: not sent: ' + e.message);
			channel.close();
			_oc4_direct_event(id, 2, 0, 0);
		}
	}
});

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
		std::map<uint32_t, std::vector<char>> direct;
		{
			std::lock_guard lock(g_directMutex);
			direct.swap(g_directOut);
		}
		for (const auto& [id, bytes] : direct)
			oc4_channel_send(id, bytes.data(), bytes.size());
		std::lock_guard lock(g_directMutex);
		for (auto at = g_directBuffered.begin(); at != g_directBuffered.end();)
			if (const double held = oc4_channel_buffered(at->first); held < 0)
				at = g_directBuffered.erase(at);
			else
				(at++)->second = size_t(held);
	}
}

namespace oc4::host::weblink
{
	uint32_t connect(const std::string& address, int milliseconds, const std::atomic<bool>& cancel)
	{
		static const bool running = [] {
			pthread_t& thread = g_thread;
			const auto run = [](void*) -> void* {
				// (a page one has gone back from is kept as it is, with its links: they end, and it is loaded anew when it is shown again)
				MAIN_THREAD_ASYNC_EM_ASM({
					if (typeof document === 'undefined')
						return;
					addEventListener('pagehide', () => PThread.terminateAllThreads());
					addEventListener('pageshow', e => { if (e.persisted) location.reload(); });
				});
				oc4_weblink_run();
				g_runs = true;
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
		wake();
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

	bool offline()
	{
		return EM_ASM_INT({ return typeof navigator !== 'undefined' && navigator.onLine === false ? 1 : 0; }) != 0;
	}

	void directHandler(void (*handler)(uint32_t, DirectEvent, const char*, size_t)) { g_directHandler = handler; }

	void direct(uint32_t id, bool offers, const std::string& stun)
	{
		MAIN_THREAD_ASYNC_EM_ASM({
			if (typeof RTCPeerConnection !== 'undefined')
				oc4_direct_make($0, $1, $2, $3);
			else
				_free($2);
		}, id, int(offers), strdup(stun.c_str()), g_thread);
	}

	void directSignal(uint32_t id, const std::string& words)
	{
		MAIN_THREAD_ASYNC_EM_ASM({ oc4_direct_hear($0, $1); }, id, strdup(words.c_str()));
	}

	void directSend(uint32_t id, const char* data, size_t size)
	{
		std::lock_guard lock(g_directMutex);
		auto& out = g_directOut[id];
		out.insert(out.end(), data, data + size);
		g_directBuffered.try_emplace(id, 0);
		wake();
	}

	size_t directWaiting(uint32_t id)
	{
		std::lock_guard lock(g_directMutex);
		const auto out = g_directOut.find(id);
		const auto held = g_directBuffered.find(id);
		return (out == g_directOut.end() ? 0 : out->second.size()) + (held == g_directBuffered.end() ? 0 : held->second);
	}

	void directShut(uint32_t id)
	{
		MAIN_THREAD_ASYNC_EM_ASM({ oc4_direct_end($0); }, id);
	}

	void directAble(const std::string& stun, void (*answer)(int able))
	{
		g_ableAnswer = answer;
		MAIN_THREAD_ASYNC_EM_ASM({
			if (typeof RTCPeerConnection !== 'undefined')
				oc4_direct_try($0);
			else
				_free($0);
		}, strdup(stun.c_str()));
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
	bool offline() { return false; }
	void directHandler(void (*)(uint32_t, DirectEvent, const char*, size_t)) {}
	void direct(uint32_t, bool, const std::string&) {}
	void directSignal(uint32_t, const std::string&) {}
	void directSend(uint32_t, const char*, size_t) {}
	size_t directWaiting(uint32_t) { return 0; }
	void directShut(uint32_t) {}
	void directAble(const std::string&, void (*)(int)) {}
}
#endif
