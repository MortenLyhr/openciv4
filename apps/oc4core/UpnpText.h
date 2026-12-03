#pragma once

// The text of UPnP's Internet Gateway Device protocol, read without a parser (PortMap.cpp): a
// device description's WAN connection services, an element of a SOAP answer, an HTTP answer's
// status and body, and whether an address is a private network's.

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace oc4::host::upnp
{
	struct Url
	{
		std::string host, port = "80", path = "/";
		bool ok = false;
		std::string origin() const { return "http://" + host + ":" + port; }
	};

	// "http://host[:port][/path]" (nothing else is spoken to).
	inline Url parseUrl(std::string_view url)
	{
		Url u;
		constexpr std::string_view scheme = "http://";
		if (url.size() <= scheme.size() || !std::equal(scheme.begin(), scheme.end(), url.begin(), [](char a, char b) { return a == char(std::tolower(static_cast<unsigned char>(b))); }))
			return u;
		url.remove_prefix(scheme.size());
		const size_t slash = url.find('/');
		std::string_view authority = url.substr(0, slash);
		if (slash != std::string_view::npos)
			u.path = std::string(url.substr(slash));
		if (const size_t colon = authority.rfind(':'); colon != std::string_view::npos && authority.find(']') == std::string_view::npos)
		{
			u.port = std::string(authority.substr(colon + 1));
			authority = authority.substr(0, colon);
		}
		u.host = std::string(authority);
		u.ok = !u.host.empty() && !u.port.empty() && std::all_of(u.port.begin(), u.port.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
		return u;
	}

	// The text of the first element so named in xml from `from` on, whatever its namespace prefix
	// (and where it ends, in `end`); "" without one.
	inline std::string element(std::string_view xml, std::string_view name, size_t from = 0, size_t* end = nullptr)
	{
		for (size_t at = from; (at = xml.find(name, at)) != std::string_view::npos; at += name.size())
		{
			if (at == 0 || (xml[at - 1] != '<' && xml[at - 1] != ':'))
				continue;
			// (an opening tag: back to its '<' there is only a prefix)
			const size_t open = xml.rfind('<', at);
			if (open == std::string_view::npos || xml.find_first_of("/ >", open) < at)
				continue;
			const size_t close = xml.find('>', at + name.size());
			if (close == std::string_view::npos || (at + name.size() < xml.size() && xml[at + name.size()] != '>' && xml[at + name.size()] != ' '))
				continue;
			const size_t stop = xml.find('<', close + 1);
			if (stop == std::string_view::npos)
				return {};
			std::string_view text = xml.substr(close + 1, stop - close - 1);
			while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())))
				text.remove_prefix(1);
			while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())))
				text.remove_suffix(1);
			if (end)
				*end = stop;
			return std::string(text);
		}
		return {};
	}

	struct Service
	{
		std::string type, controlUrl; // (the URL whole)
	};

	// A device description's WAN connection services (WANIPConnection, WANPPPConnection: the
	// ones that map ports), their control URLs made whole with the description's URLBase or,
	// without one, the place the description came from.
	inline std::vector<Service> services(std::string_view description, std::string_view location)
	{
		std::vector<Service> out;
		std::string base = element(description, "URLBase");
		if (const Url b = parseUrl(base); b.ok)
			base = b.origin();
		else
			base = parseUrl(location).origin();
		for (size_t at = 0; (at = description.find("<service>", at)) != std::string_view::npos; ++at)
		{
			const size_t stop = description.find("</service>", at);
			if (stop == std::string_view::npos)
				break;
			const std::string_view one = description.substr(at, stop - at);
			const std::string type = element(one, "serviceType");
			if (type.find("WANIPConnection") == std::string::npos && type.find("WANPPPConnection") == std::string::npos)
				continue;
			std::string control = element(one, "controlURL");
			if (control.empty())
				continue;
			if (!parseUrl(control).ok)
				control = base + (control.front() == '/' ? "" : "/") + control;
			out.push_back({ type, control });
		}
		return out;
	}

	// An HTTP answer: its status, and its body with the chunks of a chunked one joined.
	inline bool httpAnswer(std::string_view raw, int& status, std::string& body)
	{
		const size_t headEnd = raw.find("\r\n\r\n");
		if (raw.size() < 12 || raw.substr(0, 5) != "HTTP/" || headEnd == std::string_view::npos)
			return false;
		const size_t space = raw.find(' ');
		status = std::atoi(std::string(raw.substr(space + 1, 3)).c_str());
		std::string head(raw.substr(0, headEnd));
		std::transform(head.begin(), head.end(), head.begin(), [](unsigned char c) { return char(std::tolower(c)); });
		std::string_view rest = raw.substr(headEnd + 4);
		body.clear();
		if (head.find("transfer-encoding: chunked") == std::string::npos && head.find("transfer-encoding:chunked") == std::string::npos)
		{
			body = std::string(rest);
			return true;
		}
		for (;;)
		{
			const size_t line = rest.find("\r\n");
			if (line == std::string_view::npos)
				return true; // (cut short: what came)
			const size_t size = std::strtoul(std::string(rest.substr(0, line)).c_str(), nullptr, 16);
			rest.remove_prefix(line + 2);
			if (size == 0 || size > rest.size())
			{
				body += std::string(rest.substr(0, std::min(size, rest.size())));
				return true;
			}
			body += std::string(rest.substr(0, size));
			rest.remove_prefix(std::min(size + 2, rest.size()));
		}
	}

	// A header's value in an SSDP answer or an HTTP one (its name in any case), "" without it.
	inline std::string header(std::string_view message, std::string_view name)
	{
		for (size_t at = 0; at < message.size();)
		{
			size_t stop = message.find("\r\n", at);
			if (stop == std::string_view::npos)
				stop = message.size();
			const std::string_view line = message.substr(at, stop - at);
			if (line.size() > name.size() && line[name.size()] == ':' &&
				std::equal(name.begin(), name.end(), line.begin(), [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); }))
			{
				std::string_view value = line.substr(name.size() + 1);
				while (!value.empty() && value.front() == ' ')
					value.remove_prefix(1);
				return std::string(value);
			}
			at = stop + 2;
		}
		return {};
	}

	// An IPv4 address nobody on the Internet reaches: a private network's, a provider's shared
	// one (100.64/10), this computer's own, or none.
	inline bool privateAddress(std::string_view ip)
	{
		int part[4] = { 0, 0, 0, 0 }, n = 0;
		for (size_t at = 0; n < 4 && at <= ip.size(); ++n)
		{
			size_t dot = ip.find('.', at);
			if (dot == std::string_view::npos)
				dot = ip.size();
			if (dot == at)
				return true;
			part[n] = std::atoi(std::string(ip.substr(at, dot - at)).c_str());
			at = dot + 1;
		}
		if (n != 4)
			return true;
		return part[0] == 10 || part[0] == 127 || part[0] == 0 || (part[0] == 172 && part[1] >= 16 && part[1] <= 31) || (part[0] == 192 && part[1] == 168) ||
			(part[0] == 169 && part[1] == 254) || (part[0] == 100 && part[1] >= 64 && part[1] <= 127);
	}
}
