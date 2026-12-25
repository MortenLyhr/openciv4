#pragma once

// A browser has no sockets, only WebSockets: a link to a server (apps/oc4server), one stream of bytes each way as a socket's.
// A thread of its own has them all, for the page's thread may be waiting in Net and would never hear of what comes.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

namespace oc4::host::weblink
{
	// 0: none (no answer in time, refused, or `cancel` set).
	uint32_t connect(const std::string& address, int milliseconds, const std::atomic<bool>& cancel);
	bool send(uint32_t link, const char* data, size_t size);
	// All of it; false once the link has ended, or nothing has come for so long.
	bool receive(uint32_t link, char* data, size_t size, int milliseconds);
	bool readable(uint32_t link); // (something has come, or it has ended)
	void shut(uint32_t link);
}
