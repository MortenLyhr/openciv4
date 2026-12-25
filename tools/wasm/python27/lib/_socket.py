# WebAssembly: there is no network for scripts. Modules that import socket load (urllib2, httplib); using it fails as a
# lost connection does.
class error(IOError):
	pass
class herror(error):
	pass
class gaierror(error):
	pass
class timeout(error):
	pass

AF_UNSPEC, AF_INET = 0, 2
SOCK_STREAM, SOCK_DGRAM = 1, 2
SOL_SOCKET, SO_REUSEADDR, IPPROTO_TCP, TCP_NODELAY = 1, 2, 6, 1
has_ipv6 = False

class socket(object):
	def __init__(self, *args, **kw):
		raise error(101, "no network for scripts in the WebAssembly version")
	def _closed(self, *args):
		raise error(9, "Bad file descriptor")
	# (socket.py takes these by name when it is imported)
	bind = connect = connect_ex = fileno = listen = getpeername = getsockname = getsockopt = setsockopt = _closed
	sendall = setblocking = settimeout = gettimeout = shutdown = accept = close = _closed
	recv = recvfrom = recv_into = recvfrom_into = send = sendto = _closed
SocketType = socket

def _none(*args, **kw):
	raise gaierror(-2, "no network for scripts in the WebAssembly version")
getaddrinfo = gethostbyname = gethostbyaddr = getnameinfo = _none

def gethostname():
	return "localhost"
def getdefaulttimeout():
	return None
def setdefaulttimeout(value):
	pass
