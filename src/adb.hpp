// M1RR0R - talks to the adb server directly over its local socket (127.0.0.1:5037).
// No adb client process per command: a second adb of another version on the PC is never killed or restarted.
#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace adb {

void init(); // once, before the first socket

// A TCP socket that another thread may abort at any time.
class Socket {
public:
	Socket() = default;
	~Socket() { close(); }
	Socket(const Socket &) = delete;
	Socket &operator=(const Socket &) = delete;

	bool connectLocal(uint16_t port);
	bool sendAll(const void *data, size_t n);
	bool recvAll(void *data, size_t n, int timeoutMs = -1); // -1: wait until data, error or abort()
	int recvSome(void *data, size_t n);                      // <= 0: end
	void abort(); // wakes a blocked send/recv, safe from any thread
	void close();
	bool open() const { return fd_ != -1; }

private:
	bool waitReadable(int timeoutMs);
	std::atomic<intptr_t> fd_{-1};
	std::mutex mutex_;
	std::atomic<bool> aborted_{false};
};

struct Device {
	std::string serial, state, model;
	bool emulator() const;
	bool wireless() const;
	std::string label() const;
};

std::vector<Device> parseDevices(const std::string &list);

class Client {
public:
	// adbPath: started with "start-server" when no server runs yet
	Client(std::string adbPath, uint16_t port) : adbPath_(std::move(adbPath)), port_(port) {}

	bool ensureServer();                        // false: no adb available
	bool devices(std::vector<Device> &out);     // false: server gone
	bool openService(Socket &s, const std::string &serial, const std::string &service, std::string *err = nullptr);
	bool push(Socket &s, const std::string &serial, const std::string &localFile, const std::string &remote, std::string *err);

private:
	bool request(Socket &s, const std::string &payload, std::string *err);
	std::string adbPath_;
	uint16_t port_;
};

// which phone to take: the chosen serial, or (empty) the first real phone, cable before Wi-Fi, never an emulator
const Device *pick(const std::vector<Device> &list, const std::string &serial);

} // namespace adb
