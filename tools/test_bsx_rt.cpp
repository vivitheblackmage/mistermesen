// test_bsx_rt.cpp -- the real-time channels in Mesen (MesenCE's
// Core/Netplay/Mister/MnpBsxNet.cpp, as Main's support/snes/bsx_net.cpp; the
// MiSTer project's SPEC 16.11) against a small server in this test that speaks
// both ways, HTTP and UDP on one port, as the netplay server does: the offer
// with the live channel (only to rt=1), the cookie, the words taken in order
// and once whichever way they came, and pushes of the live packet as it
// changes. The same test as Main's support/netplay/test/test_bsx_rt.cpp.
//   old: a server without the offer: everything over HTTP as before
//   up: a burst at one word a frame, and one of 150 at once: every word, in
//     order, once, soon
//   down: a push is in File() at once, and the newest is kept while the live
//     channel is not read (stream 2 tuned to an answer channel)
//   loss: the UDP lost both ways for 2 s: the live channel and the words over
//     HTTP meanwhile, then UDP again, and still every word once; then a third
//     of the datagrams lost at random: every word still once
//   gone: the server forgot the session: HTTP, a new offer, and on
//   anew: a Mesen that starts anew (a game reload) goes on with the session's count
// Built and run by test_bsx_rt.sh.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>
#include "Netplay/Mister/MnpBsxNet.h"

static int checks, failed;
static void check(bool ok, const char *what)
{
	checks++;
	if (!ok) { failed++; printf("FAIL %s\n", what); }
}

typedef std::chrono::steady_clock clk;
static double ms_since(clk::time_point t) { return std::chrono::duration<double, std::milli>(clk::now() - t).count(); }

static bool wait_for(const std::function<bool()> &cond, int ms)
{
	for (int t = 0; t < ms; t += 2)
	{
		if (cond()) return true;
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	return cond();
}

static void put16(std::string &b, unsigned v) { b += (char)(v & 0xFF); b += (char)(v >> 8); }
static void put32(std::string &b, uint32_t v) { put16(b, v & 0xFFFF); put16(b, v >> 16); }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t le32(const uint8_t *p) { return le16(p) | (uint32_t)le16(p + 2) << 16; }

static std::string body(uint32_t version, const std::vector<std::pair<uint32_t, std::string>> &files)
{
	std::string b = "BSX1";
	put32(b, version);
	put16(b, files.size());
	for (auto &f : files)
	{
		put16(b, f.first >> 16);
		put16(b, f.first & 0xFFFF);
		put32(b, f.second.size());
		b += f.second;
	}
	return b;
}

static const uint16_t PORT = 18561, LIVE = 0x3F4E, FIRST = 0x2400, LAST = 0x27FF;

// A word the server heard: its sequence in the session (0: a plain answer), the channel, and how.
struct Heard { uint32_t seq; uint16_t ch; bool udp; clk::time_point at; };

// The server: the netplay server's real-time channel as SPEC 16.11 has it, cut to what Main sees.
struct FakeServer {
	bool offer = true;              // the live channel is real-time (else: a server without it)
	bool gone = false;              // G to every U
	bool drop = false;              // every datagram lost, both ways
	int drop_pct = 0;               // this many in a hundred lost at random, both ways
	std::atomic<int> http_ms{0};    // how long an HTTP answer takes
	std::string token = "TOKEN-0123456789";
	uint32_t taken = 0;
	std::string packet = "NPW2\0";
	uint32_t live_seq = 0;
	std::string pushed;             // the packet last pushed
	clk::time_point pushed_at;
	sockaddr_in client{};
	bool proven = false;
	std::vector<Heard> heard;
	std::vector<std::string> votes; // the POST lines
	std::atomic<unsigned> live_asks{0}, ups{0}, ups_with_words{0}, pushes{0};
	std::mutex mtx;
	std::atomic<bool> stop{false};
	int ls = -1, us = -1;
	std::thread http, udp;
	std::mt19937 rng{7};

	bool start()
	{
		ls = socket(AF_INET, SOCK_STREAM, 0);
		us = socket(AF_INET, SOCK_DGRAM, 0);
		int one = 1;
		setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		a.sin_port = htons(PORT);
		if (bind(ls, (sockaddr *)&a, sizeof(a)) || listen(ls, 8) || bind(us, (sockaddr *)&a, sizeof(a))) return false;
		http = std::thread([this] { serve_http(); });
		udp = std::thread([this] { serve_udp(); });
		return true;
	}
	~FakeServer()
	{
		stop = true;
		if (http.joinable()) http.join();
		if (udp.joinable()) udp.join();
		if (ls >= 0) close(ls);
		if (us >= 0) close(us);
	}
	bool lost() { return drop || (drop_pct && (int)(rng() % 100) < drop_pct); }

	// a word in the session, whichever way it came: once, the ones after a gap as well
	void take(uint32_t seq, uint16_t ch, bool by_udp)
	{
		if (seq <= taken) return;
		taken = seq;
		heard.push_back({seq, ch, by_udp, clk::now()});
	}

	std::string offer_file()
	{
		std::string o = "NPR1";
		put16(o, 0);
		put16(o, LIVE);
		put16(o, FIRST);
		put16(o, LAST);
		o += token;
		put32(o, taken);
		return o;
	}

	void serve_http()
	{
		while (!stop)
		{
			fd_set fs;
			FD_ZERO(&fs);
			FD_SET(ls, &fs);
			timeval tv{0, 20000};
			if (select(ls + 1, &fs, nullptr, nullptr, &tv) <= 0) continue;
			int c = accept(ls, nullptr, nullptr);
			if (c < 0) continue;
			char req[2048];
			ssize_t n = recv(c, req, sizeof(req) - 1, 0);
			req[n > 0 ? n : 0] = 0;
			std::string r(req), line = r.substr(0, r.find('\r'));
			std::string b;
			int code = 200;
			{
				std::lock_guard<std::mutex> g(mtx);
				if (line.find("POST /bsx/vote?") == 0)
				{
					votes.push_back(line);
					unsigned ch = 0;
					size_t at = line.find("&ch=");
					if (at != std::string::npos) ch = (unsigned)atoi(line.c_str() + at + 4);
					size_t rt = line.find("&rt="), sq = line.find("&seq=");
					std::string hex;
					for (unsigned char t : token) { char h[3]; snprintf(h, sizeof(h), "%02x", t); hex += h; }
					if (rt != std::string::npos && sq != std::string::npos && line.compare(rt + 4, 32, hex) == 0)
						take((uint32_t)atol(line.c_str() + sq + 5), (uint16_t)ch, false);
					else heard.push_back({0, (uint16_t)ch, false, clk::now()});
					b = "ok\n";
				}
				else if (line.find("GET /bsx/ch?") == 0 && line.find("lci=16206&") != std::string::npos)
				{
					live_asks++;
					std::vector<std::pair<uint32_t, std::string>> files = {{MnpBsxKey(LIVE, 0), packet}};
					if (offer && line.find("&rt=1&") != std::string::npos) files.push_back({MnpBsxKey(MNP_BSX_LCI_RT_OFFER, 0), offer_file()});
					b = body(1, files);
				}
				else if (line.find("GET /bsx?") == 0)
				{
					if (line.find("&v=1 ") != std::string::npos) code = 304;
					else b = body(1, {{MnpBsxKey(0x124, 0), "map"}});
				}
				else code = 404;
			}
			if(http_ms) std::this_thread::sleep_for(std::chrono::milliseconds(http_ms));
			char head[160];
			snprintf(head, sizeof(head), "HTTP/1.1 %d X\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n", code, b.size());
			std::string out = head + b;
			if (send(c, out.data(), out.size(), 0) < 0) {}
			close(c);
		}
	}

	void send_to(const sockaddr_in &to, const std::string &d)
	{
		if (lost()) return;
		if (sendto(us, d.data(), d.size(), 0, (const sockaddr *)&to, sizeof(to)) < 0) {}
	}

	std::string head(char type)
	{
		std::string d = "NPR1";
		d += type;
		d += '\0';
		return d;
	}

	// (under mtx) the live packet to the proven client: at once when it changed, at most every 50 ms
	void push_if_due(bool again)
	{
		if (!proven || offer == false) return;
		if (!again && (packet == pushed || ms_since(pushed_at) < 50)) return;
		live_seq++;
		std::string d = head('L');
		put32(d, taken);
		put32(d, live_seq);
		put16(d, LIVE);
		put16(d, packet.size());
		d += packet;
		pushed = packet;
		pushed_at = clk::now();
		pushes++;
		send_to(client, d);
	}

	void serve_udp()
	{
		while (!stop)
		{
			fd_set fs;
			FD_ZERO(&fs);
			FD_SET(us, &fs);
			timeval tv{0, 5000};
			if (select(us + 1, &fs, nullptr, nullptr, &tv) <= 0)
			{
				std::lock_guard<std::mutex> g(mtx);
				push_if_due(false);
				continue;
			}
			uint8_t in[1500];
			sockaddr_in from{};
			socklen_t fl = sizeof(from);
			ssize_t n = recvfrom(us, in, sizeof(in), 0, (sockaddr *)&from, &fl);
			std::lock_guard<std::mutex> g(mtx);
			if (n < 39 || memcmp(in, "NPR1U", 5) || n != 39 + 2 * in[38] || lost()) continue;
			if (gone || memcmp(in + 6, token.data(), 16)) { send_to(from, head('G')); continue; }
			if (memcmp(in + 22, "COOKIE01", 8)) { send_to(from, head('C') + "COOKIE01"); continue; }
			ups++;
			if (in[38]) ups_with_words++;
			for (int i = 0; i < in[38]; i++) take(le32(in + 34) + i, le16(in + 39 + 2 * i), true);
			bool moved = !proven || client.sin_port != from.sin_port;
			client = from;
			proven = true;
			std::string a = head('A');
			put32(a, taken);
			put32(a, live_seq);
			a += "COOKIE01";
			send_to(from, a);
			// the client lacks the last push and it left 100 ms ago, or a new address: again
			push_if_due(moved || (le32(in + 30) != live_seq && ms_since(pushed_at) >= 100));
		}
	}
};

// The program on the core as the feed sees it: the live channel read every frame unless paused.
struct Reader {
	MnpBsxNet& net;
	std::atomic<bool> paused{false}, stop{false};
	std::thread thr;
	explicit Reader(MnpBsxNet& n) : net(n)
	{
		thr = std::thread([this] {
			std::vector<uint8_t> got;
			while (!stop)
			{
				if (!paused) net.File(LIVE, 0, got);
				std::this_thread::sleep_for(std::chrono::milliseconds(16));
			}
		});
	}
	~Reader() { stop = true; thr.join(); }
};

static std::string live_now(MnpBsxNet& net)
{
	std::vector<uint8_t> got;
	return net.File(LIVE, 0, got) ? std::string(got.begin(), got.end()) : std::string();
}

// every word of `sent` once, in order, by sequence (the plain answers are not counted)
static bool all_once(FakeServer &s, const std::vector<uint16_t> &sent, size_t from_heard = 0)
{
	std::lock_guard<std::mutex> g(s.mtx);
	if (s.heard.size() - from_heard != sent.size()) return false;
	for (size_t i = 0; i < sent.size(); i++)
	{
		const Heard &h = s.heard[from_heard + i];
		if (h.ch != sent[i] || (i && h.seq != s.heard[from_heard + i - 1].seq + 1)) return false;
	}
	return true;
}

static void test_old_server(FakeServer &s)
{
	{
		std::lock_guard<std::mutex> g(s.mtx);
		s.offer = false;
	}
	MnpBsxNet net("127.0.0.1", PORT, "k", "Ana", 200);
	Reader rd(net);
	check(wait_for([&] { return s.live_asks >= 4; }, 3000), "old: the live channel fetched over HTTP again and again");
	net.Vote(0x2412);
	check(wait_for([&] { return net.Voted() == 1; }, 3000), "old: the answer as a POST");
	std::lock_guard<std::mutex> g(s.mtx);
	check(net.GetRtState() == MnpBsxNet::RtState::Off && s.ups == 0, "old: no UDP");
	check(!s.votes.empty() && s.votes.back().find("POST /bsx/vote?key=k&ch=9234&name=Ana ") == 0, "old: the POST as before (no rt=)");
	printf("[bsx_rt] old: %u live fetches, vote %s\n", s.live_asks.load(), s.votes.back().c_str());
	s.offer = true;
	s.heard.clear();
	s.votes.clear();
	s.live_asks = 0;
}

static void test_realtime(FakeServer &s)
{
	MnpBsxNet net("127.0.0.1", PORT, "k", "Ana", 200);
	Reader rd(net);
	check(wait_for([&] { return net.GetRtState() == MnpBsxNet::RtState::On; }, 3000), "on: real-time over UDP after the offer");
	unsigned asks = s.live_asks;
	std::this_thread::sleep_for(std::chrono::milliseconds(600));
	check(s.live_asks <= asks + 1, "on: the live channel no longer fetched over HTTP");

	// down: a push is in file() at once
	double worst_down = 0, sum_down = 0;
	for (int i = 0; i < 10; i++)
	{
		std::string want = "NPW2-" + std::to_string(i);
		clk::time_point t;
		{
			std::lock_guard<std::mutex> g(s.mtx);
			s.packet = want;
			t = clk::now();
		}
		bool ok = wait_for([&] { return live_now(net) == want; }, 1000);
		double d = ms_since(t);
		check(ok, "down: the push in File()");
		worst_down = std::max(worst_down, d);
		sum_down += d;
		std::this_thread::sleep_for(std::chrono::milliseconds(70));
	}
	printf("[bsx_rt] down: server change to File() %.1f ms on average, %.1f at worst\n", sum_down / 10, worst_down);
	check(worst_down < 60, "down: within 60 ms on localhost");

	// down while stream 2 is tuned up: the newest kept, there when it reads again
	rd.paused = true;
	net.Vote(0x2401);
	{
		std::lock_guard<std::mutex> g(s.mtx);
		s.packet = "NPW2-tuned-1";
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(80));
	{
		std::lock_guard<std::mutex> g(s.mtx);
		s.packet = "NPW2-tuned-2";
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(80));
	rd.paused = false;
	check(live_now(net) == "NPW2-tuned-2", "down: the newest push kept while the live channel was not read");

	// up: one word a frame for 4 s: every one, in order, once, soon
	size_t base;
	{
		std::lock_guard<std::mutex> g(s.mtx);
		base = s.heard.size();
		s.ups_with_words = 0;
	}
	std::vector<uint16_t> sent;
	std::vector<clk::time_point> sent_at;
	for (int i = 0; i < 240; i++)
	{
		uint16_t ch = (uint16_t)(FIRST + (i * 37) % 1024);
		sent.push_back(ch);
		sent_at.push_back(clk::now());
		net.Vote(ch);
		std::this_thread::sleep_for(std::chrono::microseconds(16639));
	}
	check(wait_for([&] { return all_once(s, sent, base); }, 3000), "up: 240 words at one a frame: every one, in order, once");
	double worst_up = 0, sum_up = 0;
	unsigned udp = 0, ups;
	{
		std::lock_guard<std::mutex> g(s.mtx);
		for (size_t i = 0; i < sent.size() && base + i < s.heard.size(); i++)
		{
			double d = std::chrono::duration<double, std::milli>(s.heard[base + i].at - sent_at[i]).count();
			worst_up = std::max(worst_up, d);
			sum_up += d;
			udp += s.heard[base + i].udp;
		}
		ups = s.ups_with_words;
	}
	printf("[bsx_rt] up: 240 words at one a frame in %u datagrams (%u over UDP), Vote() to the server %.1f ms on average, %.1f at worst\n",
	       ups, udp, sum_up / sent.size(), worst_up);
	check(udp == sent.size() && worst_up < 50, "up: all over UDP, each within 50 ms");
	check(net.RtWordsWaiting() == 0, "up: none left waiting");

	// up: 150 at once (more than a datagram holds): batched, every one once
	{
		std::lock_guard<std::mutex> g(s.mtx);
		base = s.heard.size();
		s.ups_with_words = 0;
	}
	sent.clear();
	for (int i = 0; i < 150; i++) { sent.push_back((uint16_t)(0x2600 + i)); net.Vote(sent.back()); }
	check(wait_for([&] { return all_once(s, sent, base); }, 3000), "up: 150 at once: every one, in order, once");
	printf("[bsx_rt] up: 150 at once in %u datagrams\n", s.ups_with_words.load());
	check(s.ups_with_words <= 6, "up: 150 at once in a few datagrams");

	// loss: 2 s of nothing over UDP: HTTP meanwhile (the live channel, the words with the token)
	{
		std::lock_guard<std::mutex> g(s.mtx);
		s.drop = true;
		base = s.heard.size();
		asks = s.live_asks;
		s.votes.clear();
	}
	sent.clear();
	clk::time_point dropped = clk::now();
	for (int i = 0; i < 120; i++)
	{
		sent.push_back((uint16_t)(0x2500 + i));
		net.Vote(sent.back());
		std::this_thread::sleep_for(std::chrono::microseconds(16639));
	}
	check(net.GetRtState() == MnpBsxNet::RtState::Trying, "loss: back to trying");
	check(wait_for([&] { return s.live_asks > asks; }, 1000), "loss: the live channel over HTTP again");
	{
		std::lock_guard<std::mutex> g(s.mtx);
		s.packet = "NPW2-over-http";
	}
	check(wait_for([&] { return live_now(net) == "NPW2-over-http"; }, 1000), "loss: the live packet over HTTP");
	{
		std::lock_guard<std::mutex> g(s.mtx);
		bool seq = !s.votes.empty() && s.votes[0].find("&rt=544f4b454e2d30313233343536373839&seq=") != std::string::npos;
		check(seq, "loss: the words over HTTP with the token and their sequence");
		if (!s.votes.empty()) printf("[bsx_rt] loss: %s\n", s.votes[0].c_str());
		s.drop = false;
	}
	printf("[bsx_rt] loss: trying again %.0f ms after the UDP went quiet\n", ms_since(dropped));
	check(wait_for([&] { return net.GetRtState() == MnpBsxNet::RtState::On; }, 6000), "loss: real-time over UDP again");
	check(wait_for([&] { return all_once(s, sent, base); }, 3000), "loss: every word of the outage once, in order");
	unsigned by_http = 0;
	{
		std::lock_guard<std::mutex> g(s.mtx);
		for (size_t i = base; i < s.heard.size(); i++) by_http += !s.heard[i].udp;
	}
	printf("[bsx_rt] loss: %u of %zu words over HTTP\n", by_http, sent.size());

	// a third of the datagrams lost at random, both ways: every word once
	{
		std::lock_guard<std::mutex> g(s.mtx);
		s.drop_pct = 33;
		base = s.heard.size();
	}
	sent.clear();
	for (int i = 0; i < 180; i++)
	{
		sent.push_back((uint16_t)(0x2700 + i % 256));
		net.Vote(sent.back());
		std::this_thread::sleep_for(std::chrono::microseconds(16639));
	}
	check(wait_for([&] { return all_once(s, sent, base); }, 5000), "lossy: a third lost: every word once, in order");
	{
		std::lock_guard<std::mutex> g(s.mtx);
		s.drop_pct = 0;
		s.packet = "NPW2-after-loss";
	}
	check(wait_for([&] { return live_now(net) == "NPW2-after-loss"; }, 3000), "lossy: pushes after it");
	printf("[bsx_rt] lossy: %u pushes, %u up datagrams with words in all\n", net.RtPushes(), net.RtUps());

	// gone: the server forgot the session (it started anew): G to the old token,
	// a new offer over HTTP, and on with the new session's count
	{
		std::lock_guard<std::mutex> g(s.mtx);
		s.token = "TOKEN-abcdefghij";
		s.taken = 1000;
		s.proven = false;
		base = s.heard.size();
		asks = s.live_asks;
	}
	clk::time_point forgot = clk::now();
	check(wait_for([&] { std::lock_guard<std::mutex> g(s.mtx); return s.proven && net.GetRtState() == MnpBsxNet::RtState::On; }, 3000), "gone: the new offer taken, real-time again");
	printf("[bsx_rt] gone: on the new session after %.0f ms (%u HTTP fetches)\n", ms_since(forgot), s.live_asks - asks);
	net.Vote(0x2433);
	check(wait_for([&] { std::lock_guard<std::mutex> g(s.mtx); return s.heard.size() > base; }, 1000), "gone: a word after it");
	{
		std::lock_guard<std::mutex> g(s.mtx);
		check(s.heard.size() == base + 1 && s.heard[base].seq == 1001 && s.heard[base].ch == 0x2433, "gone: numbered on from the new session's count");
	}

	// idle: not read for 3 s: no more datagrams
	rd.paused = true;
	std::this_thread::sleep_for(std::chrono::milliseconds(3300));
	unsigned u0 = s.ups;
	std::this_thread::sleep_for(std::chrono::milliseconds(800));
	check(s.ups == u0 && net.GetRtState() == MnpBsxNet::RtState::Off, "idle: quiet when the live channel is not read");
	rd.paused = false;
	check(wait_for([&] { return net.GetRtState() == MnpBsxNet::RtState::On; }, 1000), "idle: on again at once when read again");
}

static void test_anew(FakeServer &s)
{
	size_t base;
	{
		std::lock_guard<std::mutex> g(s.mtx);
		base = s.heard.size();
	}
	MnpBsxNet net("127.0.0.1", PORT, "k", "Ana", 200);
	Reader rd(net);
	check(wait_for([&] { return net.GetRtState() == MnpBsxNet::RtState::On; }, 3000), "anew: a new MnpBsxNet on the same session");
	net.Vote(0x2444);
	check(wait_for([&] { std::lock_guard<std::mutex> g(s.mtx); return s.heard.size() > base; }, 1000), "anew: its word heard");
	std::lock_guard<std::mutex> g(s.mtx);
	check(s.heard.size() == base + 1 && s.heard[base].seq == 1002, "anew: numbered on from the session's count");
}

// The server starts anew while Link walks: a word a frame, more than HTTP takes (40 ms each). The new
// offer must still be fetched, and the live packet with it: else the words go one by one over HTTP
// for good, ever later, and the others stand still.
static void test_anew_walking(FakeServer &s)
{
	MnpBsxNet net("127.0.0.1", PORT, "k", "Ana", 200);
	Reader rd(net);
	check(wait_for([&] { return net.GetRtState() == MnpBsxNet::RtState::On; }, 3000), "walking: real-time first");
	std::atomic<bool> stop{false};
	std::thread walk([&] {
		for (unsigned i = 0; !stop; i++)
		{
			net.Vote((uint16_t)(0x2500 + i % 256));
			std::this_thread::sleep_for(std::chrono::microseconds(16639));
		}
	});
	{
		std::lock_guard<std::mutex> g(s.mtx);
		s.token = "TOKEN-walkabout!";
		s.taken = 0;
		s.proven = false;
		s.packet = "NPW2-walking";
	}
	s.http_ms = 40;
	clk::time_point forgot = clk::now();
	bool on = wait_for([&] { std::lock_guard<std::mutex> g(s.mtx); return s.proven && net.GetRtState() == MnpBsxNet::RtState::On; }, 5000);
	printf("[bsx_rt] walking: %s after %.0f ms, %u words waiting\n", on ? "real-time again" : "still over HTTP", ms_since(forgot), net.RtWordsWaiting());
	check(on, "walking: real-time again after the server started anew");
	check(wait_for([&] { return live_now(net) == "NPW2-walking"; }, 1000), "walking: the newest live packet");
	check(wait_for([&] { return net.RtWordsWaiting() < 10; }, 2000), "walking: no words left behind");
	stop = true;
	walk.join();
	s.http_ms = 0;
}

int main()
{
	MnpBsxRtOffer o{};
	std::vector<uint8_t> bad(32, 0);
	check(!MnpBsxRtOfferParse(bad, &o), "offer: not without NPR1");
	FakeServer s;
	if (!s.start())
	{
		printf("SKIP test_bsx_rt: no port %u\n", PORT);
		return 0;
	}
	{
		std::string f = s.offer_file();
		std::vector<uint8_t> good(f.begin(), f.end());
		check(MnpBsxRtOfferParse(good, &o) && o.live == LIVE && o.first == FIRST && o.last == LAST && o.port == 0 && !memcmp(o.token, "TOKEN-0123456789", 16) && o.taken == 0, "offer: parsed");
		good.pop_back();
		check(!MnpBsxRtOfferParse(good, &o), "offer: not cut short");
	}
	test_old_server(s);
	test_realtime(s);
	test_anew(s);
	test_anew_walking(s);
	printf("%s test_bsx_rt: %d checks, %d failed\n", failed ? "FAIL" : "PASS", checks, failed);
	return failed ? 1 : 0;
}
