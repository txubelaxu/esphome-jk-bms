// Feeds byte streams to the real sniffer, with a real master polling the bus (the ESP only
// listens), and checks which frames survive noise, truncation and bad fragmentation.
#include <map>
#include <random>
#include "jk_rs485_sniffer/jk_rs485_sniffer.h"
using namespace esphome;
using namespace esphome::jk_rs485_sniffer;
using Bytes = std::vector<uint8_t>;

uint32_t g_now = 1000, g_blocked_us = 0;
std::deque<uint8_t> g_rx;
void bus_tx(const Bytes &) {}

struct Capture : JkRS485SnifferDevice {
  std::vector<uint32_t> ids;
  int per_loop = 0, max_per_loop = 0;
  void on_jk_rs485_sniffer_data(const uint8_t &, const uint8_t &, const Bytes &d, const std::string &) override {
    ids.push_back(d[10] | d[11] << 8);
    max_per_loop = std::max(max_per_loop, ++per_loop);
  }
};
struct Sniffer : JkRS485Sniffer {
  bool master() { return act_as_master_; }
  size_t buffered() { return rx_buffer_.size(); }
};
struct Bench {
  Sniffer s{};
  Capture c;
  Bench() {
    g_rx.clear();
    s.set_talk_pin_needed(false);
    s.setup();
    s.register_device(&c);
  }
  void loop(int n = 1) {
    while (n--) {
      c.per_loop = 0;
      s.loop();
      g_now += 5;
    }
  }
  void feed(const Bytes &b) { g_rx.insert(g_rx.end(), b.begin(), b.end()); }
  void silence() { loop(60); }  // 300 ms, shorter than what makes the ESP act as master
};

static Bytes with_crc(Bytes b) {
  uint16_t c = 0xFFFF;
  for (auto x : b) {
    c ^= x;
    for (int i = 0; i < 8; i++)
      c = (c & 1) ? (c >> 1) ^ 0xA001 : c >> 1;
  }
  b.push_back(c);
  b.push_back(c >> 8);
  return b;
}
static Bytes ack(int a) { return with_crc({uint8_t(a), 0x10, 0x16, 0x20, 0, 1}); }
static Bytes request(int a) { return with_crc({uint8_t(a), 0x10, 0x16, 0x20, 0, 1, 2, 0, 0}); }
static Bytes response(int a, int id, std::mt19937 *rng = nullptr) {
  Bytes f(300, 0);
  f[0] = 0x55;
  f[1] = 0xAA;
  f[2] = 0xEB;
  f[3] = 0x90;
  f[4] = 2;
  if (rng)
    for (int i = 12; i < 299; i++)
      f[i] = (*rng)();
  f[10] = id;
  f[11] = id >> 8;
  uint8_t s = 0;
  for (int i = 0; i < 299; i++)
    s += f[i];
  f[299] = s;
  Bytes t = ack(a);
  f.insert(f.end(), t.begin(), t.end());
  return f;
}
static Bytes cat(std::initializer_list<Bytes> l) {
  Bytes r;
  for (auto &b : l)
    r.insert(r.end(), b.begin(), b.end());
  return r;
}

static int failures = 0;
static void check(const char *what, bool ok) {
  printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
  failures += !ok;
}
using Ids = std::vector<uint32_t>;

int main() {
  {
    Bench b;
    for (auto x : cat({request(1), response(1, 7)})) {
      b.feed({x});
      b.loop();
    }
    check("frames received byte by byte", b.c.ids == Ids{7});
  }
  {
    Bench b;
    b.feed(cat({response(1, 1), response(2, 2), response(3, 3)}));
    b.loop(6);
    check("three responses in one read, no more bytes needed", b.c.ids == Ids({1, 2, 3}));
    check("one response decoded per loop at most", b.c.max_per_loop == 1);
  }
  {
    Bench b;
    b.silence();
    g_now += 3000;
    b.loop(2);
    const bool was = b.s.master();
    b.feed(cat({{0x00}, request(2)}));
    b.loop(2);
    check("master request found behind a noise byte", was && !b.s.master());
  }
  {
    Bench b;
    g_now += 3000;
    b.loop(2);
    const bool was = b.s.master();
    Bytes many;
    for (int i = 0; i < 9; i++)
      many = cat({many, ack(1)});
    b.feed(cat({many, request(2)}));
    b.loop(2);
    check("request behind nine short answers", was && !b.s.master());
  }
  {
    Bench b;
    Bytes cut = response(1, 1);
    cut.resize(200);
    b.feed(cat({cut, response(2, 2)}));
    b.loop(6);
    check("truncated response does not cost the next one", b.c.ids == Ids{2});
  }
  {
    Bench b;
    Bytes cut = response(1, 1);
    cut.resize(200);
    b.feed(cut);
    b.loop();
    b.silence();
    check("truncated response dropped once the bus is idle", b.s.buffered() == 0);
  }
  {
    Bench b;
    Bytes bad = response(1, 1);
    bad[50] ^= 0xFF;
    Bytes r = response(2, 2);
    b.feed(cat({bad, Bytes(r.begin(), r.begin() + 2)}));
    b.loop(3);
    b.feed(Bytes(r.begin() + 2, r.end()));
    b.loop(3);
    check("preamble split after a corrupt response", b.c.ids == Ids{2});
  }
  {
    Bench b;
    b.feed(cat({response(0x40, 1), response(2, 2)}));
    b.loop(6);
    check("invalid address does not cost the next response", b.c.ids == Ids{2});
  }
  {
    Bench b;
    std::mt19937 rng(7);
    size_t worst = 0;
    for (int i = 0; i < 200000; i++) {
      b.feed({uint8_t(rng())});
      if (i % 40 == 0) {
        b.loop();
        worst = std::max(worst, b.s.buffered());
      }
    }
    printf("      (200 kB of continuous noise: at most %zu bytes buffered)\n", worst);
    check("continuous noise is not accumulated", worst < 308 + 40);
  }
  {  // Long random run: 8000 cycles of request + response, 1 out of 4 responses damaged
    Bench b;
    std::mt19937 rng(42);
    std::map<uint32_t, bool> expected;
    int good = 0, lost = 0, bogus = 0;
    for (int n = 0; n < 8000; n++) {
      Bytes r = response(1 + n % 15, n, &rng);
      const int damage = rng() % 16;
      if (damage == 0)
        r.erase(r.begin() + 20 + rng() % 200, r.begin() + 230 + rng() % 60);  // lost bytes
      else if (damage == 1)
        r[20 + rng() % 270] ^= 1 << (rng() % 8);  // flipped bit
      else if (damage == 2)
        r.resize(5 + rng() % 290);  // cut short
      else if (damage == 3)
        r.erase(r.begin(), r.begin() + 1 + rng() % 250);  // start lost
      else {
        expected[n] = true;
        good++;
      }
      Bytes noise(rng() % 3 == 0 ? rng() % 12 : 0);
      for (auto &x : noise)
        x = rng();
      Bytes all = cat({request(1 + n % 15), noise, r});
      for (size_t at = 0; at < all.size();) {
        const size_t k = std::min<size_t>(all.size() - at, 1 + rng() % 200);
        b.feed(Bytes(all.begin() + at, all.begin() + at + k));
        at += k;
        b.loop();
      }
      b.loop(1 + rng() % 3);
    }
    b.silence();
    for (auto id : b.c.ids) {
      if (expected.count(id))
        expected.erase(id);
      else
        bogus++;
    }
    lost = expected.size();
    printf("      (%d intact responses: %d lost, %d damaged ones accepted)\n", good, lost, bogus);
    // An 8-bit sum cannot catch every damaged frame
    check("no intact response lost in a noisy bus", lost == 0);
    check("damaged responses rejected (8-bit sum limit)", bogus < 16);
  }
  return failures;
}
