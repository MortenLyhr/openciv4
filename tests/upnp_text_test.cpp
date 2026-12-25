// Checks the reading of UPnP's texts (apps/oc4core/UpnpText.h): a router's description and its
// WAN connection services, an element of a SOAP answer, an HTTP answer, the private addresses.

#include "UpnpText.h"

#include <cstdio>

using namespace oc4::host::upnp;

namespace
{
	int failures = 0;

	void check(bool ok, const char* what)
	{
		if (!ok)
		{
			std::printf("FAILED: %s\n", what);
			++failures;
		}
	}
}

int main()
{
	{
		const Url u = parseUrl("http://192.168.1.1:5000/rootDesc.xml");
		check(u.ok && u.host == "192.168.1.1" && u.port == "5000" && u.path == "/rootDesc.xml", "a URL with a port and a path");
		const Url plain = parseUrl("HTTP://box.home");
		check(plain.ok && plain.host == "box.home" && plain.port == "80" && plain.path == "/", "a URL with neither");
		check(!parseUrl("https://192.168.1.1/").ok && !parseUrl("").ok && !parseUrl("http://").ok, "what is not an http URL");
	}
	{
		const char* description =
			"<?xml version=\"1.0\"?><root xmlns=\"urn:schemas-upnp-org:device-1-0\"><device><deviceType>urn:schemas-upnp-org:device:InternetGatewayDevice:1</deviceType>"
			"<serviceList><service><serviceType>urn:schemas-upnp-org:service:Layer3Forwarding:1</serviceType><controlURL>/ctl/L3F</controlURL></service></serviceList>"
			"<deviceList><device><deviceList><device><serviceList><service>\n  <serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType>\n"
			"  <controlURL>/ctl/IPConn</controlURL>\n</service><service><serviceType>urn:schemas-upnp-org:service:WANPPPConnection:1</serviceType>"
			"<controlURL>ctl/PPPConn</controlURL></service></serviceList></device></deviceList></device></deviceList></device></root>";
		const auto found = services(description, "http://192.168.1.1:5000/rootDesc.xml");
		check(found.size() == 2, "the two WAN connection services, not the forwarding one");
		check(found.size() == 2 && found[0].type == "urn:schemas-upnp-org:service:WANIPConnection:1" && found[0].controlUrl == "http://192.168.1.1:5000/ctl/IPConn",
			"a control URL from the root, made whole with the description's place");
		check(found.size() == 2 && found[1].controlUrl == "http://192.168.1.1:5000/ctl/PPPConn", "a control URL without a slash");
		const auto based = services("<root><URLBase>http://10.0.0.138:49152/</URLBase><service><serviceType>urn:schemas-upnp-org:service:WANIPConnection:2</serviceType>"
			"<controlURL>/upnp/control/WANIPConn1</controlURL></service></root>", "http://192.168.1.1:5000/desc.xml");
		check(based.size() == 1 && based[0].controlUrl == "http://10.0.0.138:49152/upnp/control/WANIPConn1", "the description's URLBase first");
		check(services("<root></root>", "http://192.168.1.1/").empty(), "a description without services");
	}
	{
		const char* answer = "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body>"
			"<u:GetExternalIPAddressResponse xmlns:u=\"urn:schemas-upnp-org:service:WANIPConnection:1\"><NewExternalIPAddress>203.0.113.7</NewExternalIPAddress>"
			"</u:GetExternalIPAddressResponse></s:Body></s:Envelope>";
		check(element(answer, "NewExternalIPAddress") == "203.0.113.7", "an element of a SOAP answer");
		const char* error = "<s:Envelope><s:Body><s:Fault><detail><UPnPError xmlns=\"urn:schemas-upnp-org:control-1-0\"><errorCode>725</errorCode>"
			"<errorDescription>OnlyPermanentLeasesSupported</errorDescription></UPnPError></detail></s:Fault></s:Body></s:Envelope>";
		check(element(error, "errorCode") == "725" && element(error, "errorDescription") == "OnlyPermanentLeasesSupported", "a SOAP error's code and text");
		check(element(answer, "errorCode").empty(), "no such element");
		check(element("<a:name attr=\"1\"> text </a:name>", "name") == "text", "a prefix, an attribute, spaces round the text");
	}
	{
		int status = 0;
		std::string body;
		check(httpAnswer("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello", status, body) && status == 200 && body == "hello", "a plain HTTP answer");
		check(httpAnswer("HTTP/1.1 500 Internal Server Error\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n4\r\ndefg\r\n0\r\n\r\n", status, body) && status == 500 &&
			body == "abcdefg", "a chunked one");
		check(!httpAnswer("", status, body) && !httpAnswer("HTTP/1.1 200 OK\r\n", status, body), "what is not a whole answer's head");
		check(header("HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=120\r\nLocation: http://192.168.1.1:5000/rootDesc.xml\r\nST: upnp:rootdevice\r\n\r\n", "LOCATION") ==
			"http://192.168.1.1:5000/rootDesc.xml", "a header in any case");
		check(header("HTTP/1.1 200 OK\r\nST: x\r\n\r\n", "LOCATION").empty(), "no such header");
	}
	check(privateAddress("192.168.1.20") && privateAddress("10.1.2.3") && privateAddress("172.16.0.1") && privateAddress("172.31.255.1") &&
		privateAddress("100.64.0.1") && privateAddress("127.0.0.1") && privateAddress("0.0.0.0") && privateAddress("") && privateAddress("box"),
		"private, shared and no addresses");
	check(!privateAddress("203.0.113.7") && !privateAddress("172.32.0.1") && !privateAddress("100.128.0.1") && !privateAddress("193.168.1.1"), "the Internet's addresses");

	if (failures == 0)
		std::printf("upnp text: ok\n");
	return failures == 0 ? 0 : 1;
}
