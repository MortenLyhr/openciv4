#pragma once

// A way in from the Internet for a multiplayer game's host. A home router lets nobody in by
// itself: this asks it to send a TCP port to this computer (UPnP's Internet Gateway Device: the
// router found by SSDP, its description read, AddPortMapping and GetExternalIPAddress asked of
// its WAN connection service), and says the address the others then join at. Where no router
// does it, it says why, and this computer's address on its own network.

#include <cstdint>
#include <string>
#include <vector>

namespace oc4::host
{
	class PortMap
	{
	public:
		enum class Why : uint8_t
		{
			Mapped,    // the port is open
			NotAsked,  // the router was left alone (the player did not ask for it)
			NoRouter,  // no router answered the search (none, or UPnP turned off in it)
			NoService, // the router's description has no WAN connection service, or could not be read
			Refused,   // the router said no (detail: its error)
		};
		struct Result
		{
			Why why = Why::NoRouter;
			std::string detail;
			std::string publicAddress;  // the router's address on the Internet ("" not known)
			std::string localAddress;   // this computer's on its own network ("" not known)
			bool behindAnother = false; // the router's own address is not the Internet's: another one is before it
			bool mapped() const { return why == Why::Mapped; }
		};

		PortMap() = default;
		PortMap(const PortMap&) = delete;
		PortMap& operator=(const PortMap&) = delete;
		~PortMap() { close(); }

		// Only when the player asked for it (--open-router, or OC4_UPNP=1): a port opened lets in
		// anyone on the Internet, not only friends, and nothing the game sends is encrypted.
		static bool asked(bool option);
		// The answer without asking the router: this computer's address on its own network.
		static Result leftAlone();
		// Takes up to about six seconds. (OC4_UPNP_LOCATION: a description's URL to use without
		// the search, for tests.)
		Result open(uint16_t port);
		// Takes the mapping away (the router keeps it half a day otherwise).
		void close();

	private:
		std::string m_control, m_service;
		uint16_t m_port = 0;
	};

	// What the host is told of its way in (UTF-8, in French or in English): a headline, the
	// address to give the others ("" none worth giving), and lines saying more.
	struct WayInText
	{
		std::string headline;
		std::vector<std::string> lines;
		std::string address;
	};
	WayInText wayInText(const PortMap::Result& way, int port, bool french);
}
