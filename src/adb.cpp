#include "adb.hpp"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <thread>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef SOCKET sock_t;
#define POLL WSAPoll
#define CLOSESOCK closesocket
#define SHUT_RDWR SD_BOTH
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
typedef int sock_t;
#define POLL poll
#define CLOSESOCK ::close
extern char **environ;
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

namespace adb {

#ifdef _WIN32
void init()
{
	WSADATA d;
	WSAStartup(MAKEWORD(2, 2), &d);
}
#else
void init() {}
#endif

bool Socket::connectLocal(uint16_t port)
{
	close();
	if (aborted_)
		return false;
	sock_t s = ::socket(AF_INET, SOCK_STREAM, 0);
	if ((intptr_t)s == -1)
		return false;
#ifdef _WIN32
	SetHandleInformation((HANDLE)s, HANDLE_FLAG_INHERIT, 0);
#endif
	sockaddr_in a{};
	a.sin_family = AF_INET;
	a.sin_port = htons(port);
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (::connect(s, (sockaddr *)&a, sizeof a) != 0) {
		CLOSESOCK(s);
		return false;
	}
	int one = 1;
	setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one);
	std::lock_guard<std::mutex> l(mutex_);
	if (aborted_) {
		CLOSESOCK(s);
		return false;
	}
	fd_ = (intptr_t)s;
	return true;
}

bool Socket::sendAll(const void *data, size_t n)
{
	const char *p = (const char *)data;
	while (n) {
		auto r = ::send((sock_t)fd_.load(), p, (int)(n > 1 << 20 ? 1 << 20 : n), MSG_NOSIGNAL);
		if (r <= 0)
			return false;
		p += r;
		n -= (size_t)r;
	}
	return true;
}

bool Socket::waitReadable(int timeoutMs)
{
	auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
	for (;;) {
		if (aborted_)
			return false;
		pollfd p{};
		p.fd = (sock_t)fd_.load();
		p.events = POLLIN;
		int r = POLL(&p, 1, 200);
		if (r < 0)
			return false;
		if (r > 0)
			return true; // data, hang-up or error: recv() tells
		if (timeoutMs >= 0 && std::chrono::steady_clock::now() >= end)
			return false;
	}
}

int Socket::recvSome(void *data, size_t n)
{
	if (!open() || !waitReadable(-1))
		return -1;
	return (int)::recv((sock_t)fd_.load(), (char *)data, (int)n, 0);
}

bool Socket::recvAll(void *data, size_t n, int timeoutMs)
{
	char *p = (char *)data;
	while (n) {
		if (!open() || !waitReadable(timeoutMs))
			return false;
		auto r = ::recv((sock_t)fd_.load(), p, (int)(n > 1 << 20 ? 1 << 20 : n), 0);
		if (r <= 0)
			return false;
		p += r;
		n -= (size_t)r;
	}
	return true;
}

void Socket::abort()
{
	std::lock_guard<std::mutex> l(mutex_);
	aborted_ = true;
	if (fd_ != -1)
		::shutdown((sock_t)fd_.load(), SHUT_RDWR);
}

void Socket::close()
{
	std::lock_guard<std::mutex> l(mutex_);
	if (fd_ != -1)
		CLOSESOCK((sock_t)fd_.load());
	fd_ = -1;
}

// ---------------------------------------------------------------------------------------------------------------

bool Device::emulator() const { return serial.rfind("emulator-", 0) == 0; }

bool Device::wireless() const
{
	return serial.find(':') != std::string::npos || serial.find("._adb-tls-connect") != std::string::npos;
}

std::string Device::label() const
{
	std::string s = model.empty() ? serial : model + " (" + serial + ")";
	return wireless() ? s + " - Wi-Fi" : s;
}

std::vector<Device> parseDevices(const std::string &list)
{
	std::vector<Device> out;
	std::istringstream in(list);
	std::string line;
	while (std::getline(in, line)) {
		std::istringstream l(line);
		Device d;
		if (!(l >> d.serial >> d.state))
			continue;
		std::string w;
		while (l >> w) {
			if (w.rfind("model:", 0) == 0) {
				d.model = w.substr(6);
				for (char &c : d.model)
					if (c == '_')
						c = ' ';
			}
		}
		out.push_back(d);
	}
	return out;
}

const Device *pick(const std::vector<Device> &list, const std::string &serial)
{
	const Device *best = nullptr;
	int bestRank = 0;
	for (const Device &d : list) {
		if (!serial.empty()) {
			if (d.serial == serial)
				return &d;
			continue;
		}
		if (d.emulator())
			continue;
		// ready beats not ready, then cable beats Wi-Fi
		int rank = 1 + (d.state == "device" ? 4 : d.state == "unauthorized" ? 2 : 0) + (d.wireless() ? 0 : 1);
		if (rank > bestRank) {
			best = &d;
			bestRank = rank;
		}
	}
	return best;
}

static bool startServer(const std::string &adb)
{
#ifdef _WIN32
	auto wide = [](const std::string &s) {
		std::wstring w((size_t)MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0), 0);
		MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], (int)w.size());
		w.resize(w.size() - 1);
		return w;
	};
	std::wstring exe = wide(adb), cmd = L"\"" + exe + L"\" start-server";
	STARTUPINFOW si{};
	si.cb = sizeof si;
	PROCESS_INFORMATION pi{};
	if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
		return false;
	WaitForSingleObject(pi.hProcess, 15000);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	return true;
#else
	pid_t pid;
	char *argv[] = {(char *)adb.c_str(), (char *)"start-server", nullptr};
	if (posix_spawnp(&pid, adb.c_str(), nullptr, nullptr, argv, environ) != 0)
		return false;
	int st;
	waitpid(pid, &st, 0);
	return true;
#endif
}

bool Client::ensureServer()
{
	// one start at a time, even with several sources
	static std::mutex m;
	std::lock_guard<std::mutex> l(m);
	Socket s;
	if (s.connectLocal(port_))
		return true;
	if (!startServer(adbPath_))
		return false;
	for (int i = 0; i < 20; i++) {
		if (s.connectLocal(port_))
			return true;
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}
	return false;
}

bool Client::request(Socket &s, const std::string &payload, std::string *err)
{
	char head[5];
	snprintf(head, sizeof head, "%04x", (unsigned)payload.size());
	std::string msg = head + payload;
	char st[4];
	if (!s.sendAll(msg.data(), msg.size()) || !s.recvAll(st, 4, 10000)) {
		if (err)
			*err = "adb did not answer";
		return false;
	}
	if (memcmp(st, "OKAY", 4) == 0)
		return true;
	char len[5] = {};
	std::string why = "refused";
	if (memcmp(st, "FAIL", 4) == 0 && s.recvAll(len, 4, 2000)) {
		why.assign(strtoul(len, nullptr, 16) & 0xffff, 0);
		if (!why.empty() && !s.recvAll(&why[0], why.size(), 2000))
			why = "refused";
	}
	if (err)
		*err = why;
	return false;
}

bool Client::devices(std::vector<Device> &out)
{
	Socket s;
	char len[5] = {};
	out.clear();
	if (!s.connectLocal(port_) || !request(s, "host:devices-l", nullptr) || !s.recvAll(len, 4, 5000))
		return false;
	std::string list(strtoul(len, nullptr, 16) & 0xffff, 0);
	if (!list.empty() && !s.recvAll(&list[0], list.size(), 5000))
		return false;
	out = parseDevices(list);
	return true;
}

bool Client::openService(Socket &s, const std::string &serial, const std::string &service, std::string *err)
{
	if (!s.connectLocal(port_)) {
		if (err)
			*err = "adb server not reachable";
		return false;
	}
	if (request(s, "host:transport:" + serial, err) && request(s, service, err))
		return true;
	s.close();
	return false;
}

static void le32(char *p, uint32_t v)
{
	for (int i = 0; i < 4; i++)
		p[i] = (char)(v >> (8 * i));
}

static FILE *openUtf8(const std::string &f)
{
#ifdef _WIN32
	wchar_t w[2048];
	if (!MultiByteToWideChar(CP_UTF8, 0, f.c_str(), -1, w, 2048))
		return nullptr;
	return _wfopen(w, L"rb");
#else
	return fopen(f.c_str(), "rb");
#endif
}

bool Client::push(Socket &s, const std::string &serial, const std::string &local, const std::string &remote, std::string *err)
{
	FILE *f = openUtf8(local);
	if (!f) {
		*err = "missing file " + local;
		return false;
	}
	bool ok = openService(s, serial, "sync:", err);
	if (ok) {
		std::string path = remote + ",33188"; // 0100644
		char h[8] = {'S', 'E', 'N', 'D'};
		le32(h + 4, (uint32_t)path.size());
		ok = s.sendAll(h, 8) && s.sendAll(path.data(), path.size());
		std::vector<char> buf(8 + 65536);
		size_t n;
		while (ok && (n = fread(buf.data() + 8, 1, 65536, f)) > 0) {
			memcpy(buf.data(), "DATA", 4);
			le32(buf.data() + 4, (uint32_t)n);
			ok = s.sendAll(buf.data(), 8 + n);
		}
		char done[8] = {'D', 'O', 'N', 'E'}, ans[8];
		le32(done + 4, 0);
		ok = ok && s.sendAll(done, 8) && s.recvAll(ans, 8, 15000);
		if (!ok)
			*err = "copy to the phone was interrupted";
		else if (memcmp(ans, "OKAY", 4) != 0) {
			*err = "the phone refused the copy";
			ok = false;
		}
	}
	fclose(f);
	s.close();
	return ok;
}

} // namespace adb
