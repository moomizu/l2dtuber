// A tiny WebSocket client, just enough to talk to VTube Studio on this PC (ws://127.0.0.1:port).
#pragma once

#include <cstdint>
#include <string>

class MiniWs {
public:
	MiniWs();
	~MiniWs();
	MiniWs(const MiniWs &) = delete;
	MiniWs &operator=(const MiniWs &) = delete;

	bool Connect(const std::string &host, int port, int timeoutMs, std::string &error);
	bool SendText(const std::string &text);
	// Waits up to timeoutMs for one complete text message.
	bool ReceiveText(std::string &out, int timeoutMs);
	void Close();

private:
	bool SendAll(const void *data, size_t len);
	bool RecvAll(void *data, size_t len, int timeoutMs);
	bool SendFrame(int opcode, const std::string &payload);

	intptr_t sock_;
};
