#pragma once

// A browser has no sockets, only WebSockets: a link to a server (apps/oc4server), one stream of bytes each way as a socket's.
// A thread of its own has them all, for the page's thread may be waiting in Net and would never hear of what comes.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace oc4::host::weblink
{
	// 0: none (no answer in time, refused, or `cancel` set).
	uint32_t connect(const std::string& address, int milliseconds, const std::atomic<bool>& cancel);
	bool send(uint32_t link, const char* data, size_t size);
	// All of it; false once the link has ended, or nothing has come for so long.
	bool receive(uint32_t link, char* data, size_t size, int milliseconds);
	bool readable(uint32_t link); // (something has come, or it has ended)
	void shut(uint32_t link);
	bool offline(); // (the browser says that this computer has no network at all)

	// A direct way to another player's page (WebRTC), which the two pages find with what they tell each other through the server. The
	// numbers are the caller's own, each used once. `Ended` comes at most once, also when no way was found.
	enum class DirectEvent { Open = 1, Ended, Data, Signal }; // (Signal: words for the other page)
	void directHandler(void (*handler)(uint32_t id, DirectEvent what, const char* data, size_t size));
	void direct(uint32_t id, bool offers, const std::string& stun); // (stun: who tells a page its address as others see it)
	void directSignal(uint32_t id, const std::string& words);
	void directSend(uint32_t id, const char* data, size_t size);
	void directShut(uint32_t id);
}
