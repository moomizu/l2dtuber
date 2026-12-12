#include "mini-ws.hpp"

#include <chrono>
#include <cstring>
#include <random>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define BAD_SOCK INVALID_SOCKET
#define close_sock closesocket
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
#define BAD_SOCK (-1)
#define close_sock ::close
#endif

static bool wait_readable(sock_t s, int timeoutMs)
{
#ifdef _WIN32
	WSAPOLLFD p = {s, POLLRDNORM, 0};
	return WSAPoll(&p, 1, timeoutMs) > 0;
#else
	pollfd p = {s, POLLIN, 0};
	return poll(&p, 1, timeoutMs) > 0;
#endif
}

static std::string base64(const unsigned char *d, size_t n)
{
	static const char *t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string o;
	for (size_t i = 0; i < n; i += 3) {
		unsigned v = d[i] << 16 | (i + 1 < n ? d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
		o += t[(v >> 18) & 63];
		o += t[(v >> 12) & 63];
		o += i + 1 < n ? t[(v >> 6) & 63] : '=';
		o += i + 2 < n ? t[v & 63] : '=';
	}
	return o;
}

MiniWs::MiniWs() : sock_((intptr_t)BAD_SOCK)
{
#ifdef _WIN32
	WSADATA wsa;
	WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
}

MiniWs::~MiniWs()
{
	Close();
#ifdef _WIN32
	WSACleanup();
#endif
}

void MiniWs::Close()
{
	if ((sock_t)sock_ != BAD_SOCK) {
		close_sock((sock_t)sock_);
		sock_ = (intptr_t)BAD_SOCK;
	}
}

bool MiniWs::SendAll(const void *data, size_t len)
{
	const char *p = (const char *)data;
	while (len > 0) {
		int n = (int)send((sock_t)sock_, p, (int)len, 0);
		if (n <= 0)
			return false;
		p += n;
		len -= (size_t)n;
	}
	return true;
}

bool MiniWs::RecvAll(void *data, size_t len, int timeoutMs)
{
	char *p = (char *)data;
	auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
	while (len > 0) {
		int left = (int)std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now())
				   .count();
		if (left <= 0 || !wait_readable((sock_t)sock_, left))
			return false;
		int n = (int)recv((sock_t)sock_, p, (int)len, 0);
		if (n <= 0)
			return false;
		p += n;
		len -= (size_t)n;
	}
	return true;
}

bool MiniWs::Connect(const std::string &host, int port, int timeoutMs, std::string &error)
{
	Close();
	addrinfo hints = {};
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	addrinfo *res = nullptr;
	if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) {
		error = "Couldn't look up " + host;
		return false;
	}
	sock_t s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
	if (s == BAD_SOCK) {
		freeaddrinfo(res);
		error = "Couldn't open a network socket.";
		return false;
	}
	int rc = connect(s, res->ai_addr, (int)res->ai_addrlen);
	freeaddrinfo(res);
	if (rc != 0) {
		close_sock(s);
		error = "VTube Studio isn't answering on port " + std::to_string(port) +
			". Is VTS open, and is \"Start API\" turned on in its settings?";
		return false;
	}
	sock_ = (intptr_t)s;
	int one = 1;
	setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof(one));

	unsigned char key[16];
	std::random_device rd;
	for (auto &k : key)
		k = (unsigned char)rd();
	std::string req = "GET / HTTP/1.1\r\nHost: " + host + ":" + std::to_string(port) +
			  "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + base64(key, 16) +
			  "\r\nSec-WebSocket-Version: 13\r\n\r\n";
	if (!SendAll(req.data(), req.size())) {
		error = "Couldn't talk to VTube Studio.";
		Close();
		return false;
	}
	std::string resp;
	char c;
	while (resp.size() < 8192 && resp.find("\r\n\r\n") == std::string::npos) {
		if (!RecvAll(&c, 1, timeoutMs)) {
			error = "VTube Studio didn't answer.";
			Close();
			return false;
		}
		resp += c;
	}
	if (resp.find(" 101") == std::string::npos) {
		error = "VTube Studio refused the connection.";
		Close();
		return false;
	}
	return true;
}

bool MiniWs::SendFrame(int opcode, const std::string &payload)
{
	std::vector<unsigned char> f;
	f.push_back((unsigned char)(0x80 | opcode));
	size_t n = payload.size();
	if (n < 126) {
		f.push_back((unsigned char)(0x80 | n));
	} else if (n < 65536) {
		f.push_back(0x80 | 126);
		f.push_back((unsigned char)(n >> 8));
		f.push_back((unsigned char)n);
	} else {
		f.push_back(0x80 | 127);
		for (int i = 7; i >= 0; i--)
			f.push_back((unsigned char)((uint64_t)n >> (8 * i)));
	}
	unsigned char mask[4];
	std::random_device rd;
	for (auto &m : mask)
		m = (unsigned char)rd();
	f.insert(f.end(), mask, mask + 4);
	for (size_t i = 0; i < n; i++)
		f.push_back((unsigned char)payload[i] ^ mask[i % 4]);
	return SendAll(f.data(), f.size());
}

bool MiniWs::SendText(const std::string &text)
{
	return (sock_t)sock_ != BAD_SOCK && SendFrame(0x1, text);
}

bool MiniWs::ReceiveText(std::string &out, int timeoutMs)
{
	out.clear();
	if ((sock_t)sock_ == BAD_SOCK)
		return false;
	auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
	for (;;) {
		int left = (int)std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now())
				   .count();
		if (left <= 0)
			return false;
		unsigned char h[2];
		if (!RecvAll(h, 2, left))
			return false;
		bool fin = (h[0] & 0x80) != 0;
		int op = h[0] & 0x0F;
		bool masked = (h[1] & 0x80) != 0;
		uint64_t len = h[1] & 0x7F;
		if (len == 126) {
			unsigned char e[2];
			if (!RecvAll(e, 2, left))
				return false;
			len = (uint64_t)e[0] << 8 | e[1];
		} else if (len == 127) {
			unsigned char e[8];
			if (!RecvAll(e, 8, left))
				return false;
			len = 0;
			for (int i = 0; i < 8; i++)
				len = len << 8 | e[i];
		}
		if (len > 64ull * 1024 * 1024)
			return false;
		unsigned char mask[4] = {0, 0, 0, 0};
		if (masked && !RecvAll(mask, 4, left))
			return false;
		std::string payload((size_t)len, '\0');
		if (len && !RecvAll(&payload[0], (size_t)len, std::max(left, 2000)))
			return false;
		if (masked)
			for (size_t i = 0; i < payload.size(); i++)
				payload[i] ^= (char)mask[i % 4];

		if (op == 0x8) { // close
			Close();
			return false;
		}
		if (op == 0x9) { // ping -> pong
			SendFrame(0xA, payload);
			continue;
		}
		if (op == 0xA)
			continue;
		if (op == 0x1 || op == 0x0) {
			out += payload;
			if (fin)
				return true;
		}
	}
}
