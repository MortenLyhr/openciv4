#include "TailLink.h"

#include "Starter.h"

#include <cctype>
#include <vector>

namespace oc4::host
{
	namespace
	{
		std::vector<std::string> ask(std::initializer_list<std::string_view> parts)
		{
			Starter* const starter = Starter::get();
			const std::string answer = starter ? starter->ask(parts) : "no";
			std::vector<std::string> out{ {} };
			for (const char c : answer)
				if (c == '\t')
					out.emplace_back();
				else
					out.back() += c;
			return out;
		}
	}

	bool TailLink::present()
	{
		static const bool there = ask({ "tailscale" })[0] == "yes";
		return there;
	}

	bool TailLink::isName(const std::string& address)
	{
		std::string name = address.substr(0, address.find(':'));
		for (char& c : name)
			c = char(std::tolower(static_cast<unsigned char>(c)));
		return name.ends_with(".ts.net");
	}

	TailLink::Status TailLink::status()
	{
		const std::vector<std::string> said = ask({ "tailscale", "status" });
		if (said.size() != 4)
			return { "refused", {}, {}, {} };
		return { said[0], said[1], said[2], said[3] };
	}

	void TailLink::signIn() { ask({ "tailscale", "signin" }); }

	std::string TailLink::host(int port, std::string& why)
	{
		const std::vector<std::string> said = ask({ "tailscale", "host", std::to_string(port) });
		if (said.size() == 2 && said[0] == "yes")
			return said[1];
		why = said.size() == 2 && !said[1].empty() ? said[1] : "Tailscale does not answer";
		return {};
	}

	void TailLink::unhost() { ask({ "tailscale", "unhost" }); }
}
