// test_bsx_big.cpp -- a broadcast of more than 4 MiB (a week of broadcasts: 1 MB
// programs of 32 packets of 32 KB): Mesen says how much it reads (max=, BODY_MAX)
// and holds all of it, also when it comes slower than an ordinary answer may; one
// larger than BODY_MAX is not taken. As Main's test_bsx_net has it.
#include "pch.h"
#include "Netplay/Mister/MnpBsxNet.h"
#include <arpa/inet.h>
#include <atomic>
#include <cstdio>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

typedef std::chrono::steady_clock clk;
static const uint16_t PORT = 18563;
static int checks = 0, failed = 0;

static void check(bool ok, const char* what)
{
	checks++;
	if(!ok) {
		failed++;
		printf("[bsx_big] FAIL: %s\n", what);
	}
}

static bool waitFor(const std::function<bool()>& done, int ms)
{
	clk::time_point until = clk::now() + std::chrono::milliseconds(ms);
	while(!done()) {
		if(clk::now() >= until) return false;
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	}
	return true;
}

static void put16(std::string& b, unsigned v)
{
	b += (char)(v & 0xFF);
	b += (char)(v >> 8);
}

static void put32(std::string& b, uint32_t v)
{
	put16(b, v & 0xFFFF);
	put16(b, v >> 16);
}

static std::string bodyOf(uint32_t version, const std::vector<std::pair<uint32_t, std::string>>& files)
{
	std::string b = "BSX1";
	put32(b, version);
	put16(b, (unsigned)files.size());
	for(auto& f : files) {
		put16(b, f.first >> 16);
		put16(b, f.first & 0xFFFF);
		put32(b, (uint32_t)f.second.size());
		b += f.second;
	}
	return b;
}

int main()
{
	int ls = socket(AF_INET, SOCK_STREAM, 0);
	int one = 1;
	setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	sockaddr_in a {};
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	a.sin_port = htons(PORT);
	if(bind(ls, (sockaddr*)&a, sizeof(a)) || listen(ls, 8)) {
		printf("SKIP test_bsx_big: no port %u\n", PORT);
		return 0;
	}

	std::vector<std::pair<uint32_t, std::string>> files = { { MnpBsxKey(0x124, 0), "map" } };
	for(uint16_t lci : { 0x128, 0x137, 0x138, 0x26D, 0x26E, 0x360 }) {
		for(int n = 0; n < (lci == 0x360 ? 16 : 32); n++) files.push_back({ MnpBsxKey(lci, n), std::string(32778, (char)n) });
	}
	const std::string week = bodyOf(9, files);   // 5.8 MB
	const std::string huge = bodyOf(10, { { MnpBsxKey(0x124, 0), std::string(MnpBsxNet::BODY_MAX + 8192, 'x') } });

	std::string lineSeen;
	std::mutex m;
	std::atomic<bool> stop { false };
	std::atomic<int> slowMs { 0 };   // the whole answer spread over so long
	std::thread server([&] {
		while(!stop) {
			fd_set set;
			FD_ZERO(&set);
			FD_SET(ls, &set);
			timeval tv { 0, 50000 };
			if(select(ls + 1, &set, nullptr, nullptr, &tv) <= 0) continue;
			int c = accept(ls, nullptr, nullptr);
			if(c < 0) continue;
			char req[2048];
			ssize_t n = recv(c, req, sizeof(req) - 1, 0);
			req[n > 0 ? n : 0] = 0;
			std::string line = std::string(req).substr(0, std::string(req).find('\r'));
			{
				std::lock_guard<std::mutex> g(m);
				lineSeen = line;
			}
			const std::string& b = line.find("key=huge") != std::string::npos ? huge : week;
			std::string out = "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(b.size()) + "\r\nConnection: close\r\n\r\n" + b;
			const size_t piece = out.size() / 100 + 1;
			for(size_t at = 0; at < out.size() && !stop;) {
				size_t end = std::min(out.size(), at + piece);
				while(at < end) {
					ssize_t k = send(c, out.data() + at, end - at, MSG_NOSIGNAL);
					if(k <= 0) break;
					at += (size_t)k;
				}
				if(at < end) break;
				if(slowMs) std::this_thread::sleep_for(std::chrono::milliseconds(slowMs / 100));
			}
			close(c);
		}
	});

	{
		MnpBsxNet net("127.0.0.1", PORT, "big", "Ana", 60000);
		check(waitFor([&] { return net.Version() == 9; }, 10000), "a broadcast of 5.8 MB arrives");
		std::vector<uint8_t> got;
		check(net.File(0x26E, 31, got) && got.size() == 32778 && got[0] == 31, "its last program's last packet");
		check(net.File(0x124, 0, got) && got.size() == 3, "its channel map");
		std::lock_guard<std::mutex> g(m);
		check(lineSeen.find("&max=" + std::to_string(MnpBsxNet::BODY_MAX) + "&v=") != std::string::npos, "Mesen says how much it reads (max=)");
	}
	{
		MnpBsxNet net("127.0.0.1", PORT, "huge", "Ana", 60000);
		std::this_thread::sleep_for(std::chrono::milliseconds(1500));
		check(net.Version() == 0, "one larger than BODY_MAX is not taken");
	}
	{
		slowMs = 20000;
		clk::time_point from = clk::now();
		MnpBsxNet net("127.0.0.1", PORT, "slow", "Ana", 60000);
		check(waitFor([&] { return net.Version() == 9; }, 40000), "one that takes 20 s arrives as well");
		printf("[bsx_big] the slow one: %.1f s\n", std::chrono::duration<double>(clk::now() - from).count());
	}
	stop = true;
	server.join();
	close(ls);
	printf("%s test_bsx_big: %d checks, %d failed\n", failed ? "FAIL" : "PASS", checks, failed);
	return failed ? 1 : 0;
}
