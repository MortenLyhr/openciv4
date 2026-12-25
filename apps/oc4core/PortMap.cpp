#include "PortMap.h"

#include "UpnpText.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>

#ifndef _WIN32
#include <fcntl.h>
#endif

namespace oc4::host
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		void startSockets()
		{
			static const bool started = [] {
				WSADATA data;
				return WSAStartup(MAKEWORD(2, 2), &data) == 0;
			}();
			(void)started;
		}

		void setBlocking(SOCKET s, bool blocking)
		{
#ifdef _WIN32
			u_long mode = blocking ? 0 : 1;
			ioctlsocket(s, FIONBIO, &mode);
#else
			const int flags = fcntl(s, F_GETFL, 0);
			fcntl(s, F_SETFL, blocking ? flags & ~O_NONBLOCK : flags | O_NONBLOCK);
#endif
		}

		// Whether the socket can be read (or written) before the deadline.
		bool ready(SOCKET s, bool write, Clock::time_point deadline)
		{
			const auto left = std::chrono::duration_cast<std::chrono::microseconds>(deadline - Clock::now()).count();
			if (left <= 0)
				return false;
			fd_set set;
			FD_ZERO(&set);
			FD_SET(s, &set);
			timeval wait{ long(left / 1000000), long(left % 1000000) };
			return ::select(int(s) + 1, write ? nullptr : &set, write ? &set : nullptr, nullptr, &wait) > 0;
		}

		// An HTTP request to a router and its whole answer ("" when it fails or takes too long).
		std::string http(const upnp::Url& url, const std::string& request, std::chrono::milliseconds limit, std::string* local = nullptr)
		{
			const auto deadline = Clock::now() + limit;
			addrinfo hints{}, *found = nullptr;
			hints.ai_family = AF_INET;
			hints.ai_socktype = SOCK_STREAM;
			hints.ai_protocol = IPPROTO_TCP;
			if (getaddrinfo(url.host.c_str(), url.port.c_str(), &hints, &found) != 0 || !found)
				return {};
			const SOCKET s = ::socket(found->ai_family, found->ai_socktype, found->ai_protocol);
			std::string answer;
			if (s != INVALID_SOCKET)
			{
				setBlocking(s, false);
				::connect(s, found->ai_addr, int(found->ai_addrlen));
				int failed = 0;
				socklen_t size = sizeof(failed);
				if (ready(s, true, deadline) && getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&failed), &size) == 0 && failed == 0)
				{
					if (local)
					{
						// (this computer's address on the router's network: where this link leaves from)
						sockaddr_in mine{};
						socklen_t length = sizeof(mine);
						char text[64] = "";
						if (getsockname(s, reinterpret_cast<sockaddr*>(&mine), &length) == 0 && inet_ntop(AF_INET, &mine.sin_addr, text, sizeof(text)))
							*local = text;
					}
					size_t sent = 0;
					while (sent < request.size() && ready(s, true, deadline))
					{
						const int n = int(::send(s, request.data() + sent, int(request.size() - sent), 0));
						if (n <= 0)
							break;
						sent += size_t(n);
					}
					char buffer[4096];
					while (sent == request.size() && answer.size() < (1u << 20) && ready(s, false, deadline))
					{
						const int n = int(::recv(s, buffer, sizeof(buffer), 0));
						if (n <= 0)
							break;
						answer.append(buffer, size_t(n));
					}
				}
				closesocket(s);
			}
			freeaddrinfo(found);
			return answer;
		}

		// The description's URL of a router that answers the search on this network ("" none).
		std::string search(std::chrono::milliseconds limit)
		{
			const SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
			if (s == INVALID_SOCKET)
				return {};
			sockaddr_in all{};
			all.sin_family = AF_INET;
			all.sin_port = htons(1900);
			inet_pton(AF_INET, "239.255.255.250", &all.sin_addr);
			for (const char* what : { "urn:schemas-upnp-org:device:InternetGatewayDevice:1", "urn:schemas-upnp-org:service:WANIPConnection:1",
					 "urn:schemas-upnp-org:service:WANPPPConnection:1", "urn:schemas-upnp-org:device:InternetGatewayDevice:2" })
			{
				const std::string ask = std::format("M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: {}\r\n\r\n", what);
				::sendto(s, ask.data(), int(ask.size()), 0, reinterpret_cast<const sockaddr*>(&all), sizeof(all));
			}
			const auto deadline = Clock::now() + limit;
			std::string location;
			char buffer[2048];
			while (location.empty() && ready(s, false, deadline))
			{
				const int n = int(::recv(s, buffer, sizeof(buffer), 0));
				if (n <= 0)
					break;
				const std::string_view answer(buffer, size_t(n));
				const std::string what = upnp::header(answer, "ST");
				if (what.find("InternetGatewayDevice") != std::string::npos || what.find("WANIPConnection") != std::string::npos ||
					what.find("WANPPPConnection") != std::string::npos)
					location = upnp::header(answer, "LOCATION");
			}
			closesocket(s);
			return location;
		}

		// This computer's address on its own network: the one a packet for the Internet would
		// leave from (none is sent). "" without a network.
		std::string ownAddress()
		{
			std::string out;
			const SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
			if (s == INVALID_SOCKET)
				return out;
			sockaddr_in outside{}, mine{};
			outside.sin_family = AF_INET;
			outside.sin_port = htons(9);
			inet_pton(AF_INET, "192.0.2.1", &outside.sin_addr);
			socklen_t length = sizeof(mine);
			char text[64] = "";
			if (::connect(s, reinterpret_cast<const sockaddr*>(&outside), sizeof(outside)) == 0 && getsockname(s, reinterpret_cast<sockaddr*>(&mine), &length) == 0 &&
				inet_ntop(AF_INET, &mine.sin_addr, text, sizeof(text)))
				out = text;
			closesocket(s);
			return out;
		}

		// A SOAP action asked of a router's service: the HTTP status (0 no answer) and the body.
		int soap(const std::string& control, const std::string& service, const std::string& action, const std::string& arguments, std::string& body)
		{
			const upnp::Url url = upnp::parseUrl(control);
			if (!url.ok)
				return 0;
			const std::string envelope = std::format("<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
				"s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:{0} xmlns:u=\"{1}\">{2}</u:{0}></s:Body></s:Envelope>\r\n",
				action, service, arguments);
			const std::string request = std::format("POST {} HTTP/1.1\r\nHost: {}:{}\r\nContent-Type: text/xml; charset=\"utf-8\"\r\n"
				"SOAPAction: \"{}#{}\"\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", url.path, url.host, url.port, service, action, envelope.size(), envelope);
			int status = 0;
			if (!upnp::httpAnswer(http(url, request, std::chrono::milliseconds(3000)), status, body))
				return 0;
			return status;
		}
	}

	bool PortMap::asked(bool option)
	{
		const char* v = std::getenv("OC4_UPNP");
		return option || std::getenv("OC4_UPNP_LOCATION") || (v && std::string_view(v) == "1");
	}

	PortMap::Result PortMap::leftAlone()
	{
		startSockets();
		Result r;
		r.why = Why::NotAsked;
		r.localAddress = ownAddress();
		return r;
	}

	PortMap::Result PortMap::open(uint16_t port)
	{
		close();
		startSockets();
		Result r;
		r.localAddress = ownAddress();
		std::string location;
		if (const char* given = std::getenv("OC4_UPNP_LOCATION"))
			location = given;
		else
			location = search(std::chrono::milliseconds(2500));
		const upnp::Url where = upnp::parseUrl(location);
		if (!where.ok)
		{
			r.why = Why::NoRouter;
			return r;
		}
		int status = 0;
		std::string description;
		const std::string get = std::format("GET {} HTTP/1.1\r\nHost: {}:{}\r\nConnection: close\r\n\r\n", where.path, where.host, where.port);
		if (!upnp::httpAnswer(http(where, get, std::chrono::milliseconds(3000), &r.localAddress), status, description) || status != 200)
		{
			r.why = Why::NoService;
			r.detail = "its description could not be read";
			return r;
		}
		const std::vector<upnp::Service> services = upnp::services(description, location);
		r.why = Why::NoService;
		r.detail = "it maps no ports";
		for (const upnp::Service& service : services)
		{
			// (for half a day, so that a game that ends badly leaves nothing open for long; a
			// router that only keeps them for ever says so, error 725)
			std::string body;
			for (const int lease : { 43200, 0 })
			{
				const std::string arguments = std::format("<NewRemoteHost></NewRemoteHost><NewExternalPort>{0}</NewExternalPort><NewProtocol>TCP</NewProtocol>"
					"<NewInternalPort>{0}</NewInternalPort><NewInternalClient>{1}</NewInternalClient><NewEnabled>1</NewEnabled>"
					"<NewPortMappingDescription>OpenCiv4</NewPortMappingDescription><NewLeaseDuration>{2}</NewLeaseDuration>", port, r.localAddress, lease);
				status = soap(service.controlUrl, service.type, "AddPortMapping", arguments, body);
				if (status == 200 || upnp::element(body, "errorCode") != "725")
					break;
			}
			if (status != 200)
			{
				r.why = Why::Refused;
				const std::string code = upnp::element(body, "errorCode"), text = upnp::element(body, "errorDescription");
				r.detail = status == 0 ? "no answer" : code.empty() ? std::format("HTTP {}", status) : std::format("error {} {}", code, text);
				continue;
			}
			m_control = service.controlUrl;
			m_service = service.type;
			m_port = port;
			r.why = Why::Mapped;
			r.detail.clear();
			if (soap(m_control, m_service, "GetExternalIPAddress", "", body) == 200)
				r.publicAddress = upnp::element(body, "NewExternalIPAddress");
			r.behindAnother = r.publicAddress.empty() || upnp::privateAddress(r.publicAddress);
			break;
		}
		return r;
	}

	WayInText wayInText(const PortMap::Result& way, int port, bool french)
	{
		WayInText t;
		const std::string local = way.localAddress.empty() ? std::string() : std::format("{}:{}", way.localAddress, port);
		if (way.mapped() && !way.behindAnother)
		{
			t.address = std::format("{}:{}", way.publicAddress, port);
			t.headline = french ? "Donne cette adresse aux autres joueurs" : "Give this address to the other players";
			t.lines.push_back(french ? "Elle est déjà copiée : colle-la dans un message pour eux." : "It is copied already: paste it in a message to them.");
			t.lines.push_back(french ? "Eux cliquent sur Multijoueur, la collent avec Ctrl+V, puis cliquent sur Rejoindre."
									 : "They click Multiplayer, paste it with Ctrl+V, then click Join.");
			return t;
		}
		if (way.mapped())
		{
			t.headline = french ? "Ta box est elle-même derrière un autre réseau" : "Your router is itself behind another network";
			t.lines.push_back(french ? "Depuis Internet, les autres ne pourront sans doute pas te rejoindre." : "From the Internet, the others will probably not reach you.");
		}
		else if (way.why == PortMap::Why::NotAsked)
		{
			t.address = local;
			t.headline = local.empty() ? (french ? "En attente des autres joueurs" : "Waiting for the other players")
									   : (french ? "Donne cette adresse aux joueurs de ton réseau" : "Give this address to the players on your network");
			if (!local.empty())
				t.lines.push_back(french ? "Elle est déjà copiée : colle-la dans un message pour eux." : "It is copied already: paste it in a message to them.");
			t.lines.push_back(french ? "Par Internet, passez par un réseau privé comme Tailscale." : "Over the Internet, use a private network such as Tailscale.");
			return t;
		}
		else if (way.why == PortMap::Why::NoRouter)
			t.headline = french ? "Ta box n'ouvre pas le passage toute seule" : "Your router does not open the way in by itself";
		else
		{
			t.headline = french ? "Ta box a refusé d'ouvrir le passage" : "Your router would not open the way in";
			t.lines.push_back(std::format("({})", way.detail));
		}
		if (!local.empty())
		{
			t.address = local;
			t.lines.push_back(french ? "Dans ta maison, les autres joueurs peuvent rejoindre à cette adresse (elle est copiée)."
									 : "In your home, the other players can join at this address (it is copied).");
		}
		t.lines.push_back(french ? std::format("Depuis Internet : ouvre le port TCP {} dans les réglages de ta box,", port)
								 : std::format("From the Internet: open TCP port {} in your router's settings,", port));
		t.lines.push_back(french ? "ou passez par un réseau privé comme Tailscale." : "or use a private network such as Tailscale.");
		return t;
	}

	void PortMap::close()
	{
		if (m_control.empty())
			return;
		std::string body;
		soap(m_control, m_service, "DeletePortMapping",
			std::format("<NewRemoteHost></NewRemoteHost><NewExternalPort>{}</NewExternalPort><NewProtocol>TCP</NewProtocol>", m_port), body);
		m_control.clear();
		m_service.clear();
		m_port = 0;
	}
}
