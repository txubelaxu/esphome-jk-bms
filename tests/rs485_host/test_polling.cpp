// How the ESP shares the bus time when it acts as master: refresh rate of the cells, requests
// to empty addresses, time to find the BMSs and delay of the writes.
#include <map>
#include "jk_rs485_sniffer/jk_rs485_sniffer.h"
using namespace esphome;
using namespace esphome::jk_rs485_sniffer;
using Bytes = std::vector<uint8_t>;

uint32_t g_now = 1000, g_blocked_us = 0;
std::deque<uint8_t> g_rx;
static std::deque<std::pair<uint32_t, Bytes>> in_flight;
struct FakeBms { uint32_t delay{0}; bool answers{true}, answers_info{true}; bool answers_settings{true}; uint8_t reg[256]{}; };
static std::map<int, FakeBms> bms;
static int last_asked, talked_over;  // sent to another while BMS 2 was still answering
static uint32_t answer_end;
static int polls, empty_polls, silent_polls, collisions;
static std::map<int, int> polls_to;
static uint32_t write_sent, answer_delay = 60, part_gap = 8;

static Bytes with_crc(Bytes b) {
  uint16_t c = 0xFFFF;
  for (auto x : b) { c ^= x; for (int i = 0; i < 8; i++) c = (c & 1) ? (c >> 1) ^ 0xA001 : c >> 1; }
  b.push_back(c); b.push_back(c >> 8); return b;
}
void bus_tx(const Bytes &f) {
  if (!in_flight.empty()) collisions++;
  talked_over += last_asked == 2 && g_now < answer_end; last_asked = f[0]; answer_end = 0;
  const int a = f[0];
  const bool poll = f[2] == 0x16, there = bms.count(a) && bms[a].answers;
  if (!poll) {
    write_sent = g_now;
    if (!there) return;
    for (int i = 0; i < 4; i++) bms[a].reg[f[3] + i] = f[10 - i];
    in_flight.push_back({g_now + answer_delay, with_crc(Bytes(f.begin(), f.begin() + 6))});
    return;
  }
  polls++; polls_to[a]++; empty_polls += !bms.count(a); silent_polls += bms.count(a) && !bms[a].answers;
  const int type = f[3] == 0x1E ? 1 : f[3] == 0x20 ? 2 : 3;
  if (!there || (type == 3 && !bms[a].answers_info) || (type == 1 && !bms[a].answers_settings)) return;
  Bytes r(300, 0); r[0] = 0x55; r[1] = 0xAA; r[2] = 0xEB; r[3] = 0x90; r[4] = type;
  if (type == 1) { r[270] = a; for (int i = 0; i < 250; i++) r[6 + i] = bms[a].reg[i]; }
  uint8_t s = 0; for (int i = 0; i < 299; i++) s += r[i];
  r[299] = s;
  const Bytes ack = with_crc({uint8_t(a), 0x10, 0x16, f[3], 0, 1}); r.insert(r.end(), ack.begin(), ack.end());
  const uint32_t delay = bms[a].delay ? bms[a].delay : answer_delay;
  answer_end = g_now + delay + part_gap * 3;
  for (int i = 0; i < 4; i++) in_flight.push_back({g_now + delay + part_gap * i, Bytes(r.begin() + 77 * i, r.begin() + 77 * (i + 1))});
}
// Like jk_rs485_bms: the cells are only accepted once the settings are known
struct Dev : JkRS485SnifferDevice {
  JkRS485Sniffer *hub; int address; bool settings{false}; std::vector<uint32_t> cells; uint32_t last_frame{0}, silence{0};
  uint8_t get_address() const override { return address; }
  void on_jk_rs485_sniffer_data(const uint8_t &origin, const uint8_t &type, const Bytes &, const std::string &) override {
    if (origin != address) return;
    if (last_frame) silence = std::max(silence, g_now - last_frame);  // jk_rs485_bms goes offline after 30 s
    last_frame = g_now;
    if (type == 2 && !settings) return;
    if (type == 1) settings = true;
    if (type == 2) cells.push_back(g_now);
    hub->handle_bms2sniffer_event(address, "", type);
  }
  uint32_t longest_gap(uint32_t from) const {
    uint32_t last = from, gap = 0;
    for (auto t : cells) if (t >= from) { gap = std::max(gap, t - last); last = t; }
    return std::max(gap, g_now - last);
  }
};
struct Bench {
  JkRS485Sniffer hub{}; std::deque<Dev> dev;
  explicit Bench(int n) {
    g_now = 1000; g_rx.clear(); in_flight.clear(); bms.clear(); collisions = 0;
    hub.set_talk_pin_needed(false); hub.setup();
    for (int i = 1; i <= n; i++) { bms[i]; dev.emplace_back(); dev.back().hub = &hub; dev.back().address = i; hub.register_device(&dev.back()); }
  }
  void run(uint32_t ms) {
    for (const uint32_t end = g_now + ms; g_now < end; g_now += 8) {
      while (!in_flight.empty() && in_flight.front().first <= g_now) {
        for (auto b : in_flight.front().second) g_rx.push_back(b);
        in_flight.pop_front();
      }
      hub.loop();
    }
  }
  uint32_t longest_gap(uint32_t from) const { uint32_t gap = 0; for (auto &d : dev) gap = std::max(gap, d.longest_gap(from)); return gap; }
};
template<typename H> void fast(H &hub) {
  if constexpr (requires { hub.set_cell_info_interval(2000); }) {
    hub.set_cell_info_interval(2000); hub.set_settings_interval(30000); hub.set_poll_interval(450); hub.set_bms_poll_gap(900);
  }
}
static int failures = 0;
static void check(const char *what, bool ok) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); failures += !ok; }

int main() {
  { // BMS 3 and 4 are on the bus, but not in the YAML
    Bench alone(2); fast(alone.hub); alone.run(60000); const uint32_t before = g_now; alone.run(600000);
    const auto count = [](Bench &b, uint32_t from) { return std::count_if(b.dev[0].cells.begin(), b.dev[0].cells.end(), [&](uint32_t t) { return t >= from; }); };
    const long expected = count(alone, before);
    Bench b(2); fast(b.hub); bms[3]; bms[4]; b.run(60000); polls = 0; polls_to.clear(); const uint32_t from = g_now; b.run(600000);
    const int others = polls_to[3] + polls_to[4];
    printf("      (not in the YAML: %d of %d requests; cells of BMS 1 read %ld times, %ld without them)\n", others, polls, count(b, from), expected);
    check("BMS not in the YAML: asked once every 30 s", others >= 36 && others <= 42);  // 2 of them, 600 s
    check("BMS not in the YAML: the others are read as often as without it", count(b, from) * 100 >= expected * 95);
    check("BMS not in the YAML: still listed as available", b.hub.is_node_available(3) && b.hub.is_node_available(4));
    bms[3].answers = false; b.run(180000);
    check("BMS not in the YAML: removed when it stops answering", !b.hub.is_node_available(3) && b.hub.is_node_available(4)); }
  { // The same with a real master, which polls BMS 1 and 3
    Bench b(1); bms[3]; polls_to.clear();
    for (int i = 0; i < 200; i++) {
      const int a = i % 2 ? 3 : 1; const Bytes ask = with_crc({uint8_t(a), 0x10, 0x16, 0x20, 0, 1, 2, 0, 0});
      in_flight.push_back({g_now, ask}); b.run(16);
      bus_tx(ask); polls_to[a]--; b.run(1484);
    }
    printf("      (real master: device info asked %d times to BMS 1, %d to BMS 3, not in the YAML)\n", polls_to[1], polls_to[3]);
    check("real master: device info not asked to a BMS that is not in the YAML", polls_to[1] >= 1 && polls_to[1] <= 3 && polls_to[3] == 0); }
  { Bench b(2); b.run(10000);
    check("2 BMS: cells of both read within 10 s of the start", !b.dev[0].cells.empty() && !b.dev[1].cells.empty());
    b.run(50000); polls = empty_polls = 0; const uint32_t from = g_now; b.run(1200000);
    printf("      (cells every %.1f s, longest gap %.1f s, %d%% of the requests to empty addresses)\n",
           1200.0 / (b.dev[0].cells.size() - std::count_if(b.dev[0].cells.begin(), b.dev[0].cells.end(), [&](uint32_t t) { return t < from; })),
           b.longest_gap(from) / 1000.0, 100 * empty_polls / polls);
    check("2 BMS: cells never older than 9 s", b.longest_gap(from) < 9000);
    check("2 BMS: at most 4 % of the requests to empty addresses", empty_polls * 25 <= polls);
    uint32_t total = 0, worst = 0;
    for (int i = 0; i < 100; i++) {
      b.run(10000 + 137 * i % 3000); write_sent = 0; const uint32_t asked = g_now;
      b.hub.handle_bms2sniffer_switch_or_number_uint32_event(1, 0x10, 0x20, i); b.run(1500);
      const uint32_t delay = write_sent ? write_sent - asked : 9999; total += delay; worst = std::max(worst, delay);
    }
    printf("      (writes sent after %u ms on average, %u at most)\n", total / 100, worst);
    check("writes sent soon", total / 100 < 150 && worst < 700);
    bms[2].answers = false; b.run(60000); b.dev[1].settings = false; bms[2].answers = true; const uint32_t back = g_now; b.run(15000);
    check("a BMS that comes back is read again within 15 s", b.dev[1].cells.back() > back);
    bms[7]; b.run(14 * 60000); check("a BMS connected later without configuration is found too", b.hub.is_node_available(7));
    check("2 BMS: no collisions", collisions == 0); }
  { Bench b(2); bms[15]; b.run(70000); check("at the start, a BMS at the wrong address is found within 70 s", b.hub.is_node_available(15)); }
  { Bench b(15); while (b.longest_gap(1000) == g_now - 1000 && g_now < 200000) b.run(8);
    printf("      (15 BMS: cells of all of them read %.1f s after the start)\n", g_now / 1000.0 - 1);
    check("15 BMS: all found and read within 45 s of the start", g_now < 46000); }
  { Bench b(2); fast(b.hub); b.run(60000); bms[2].answers = false; b.run(60000);
    polls = silent_polls = 0; const uint32_t from = g_now; b.run(600000);
    printf("      (fast, BMS 2 missing: %d%% of the requests to it, BMS 1 longest gap %.1f s)\n", 100 * silent_polls / polls, b.dev[0].longest_gap(from) / 1000.0);
    check("fast, BMS 2 missing: it does not slow down BMS 1", silent_polls * 2 < polls && b.dev[0].longest_gap(from) < 3300);
    uint32_t slowest = 0;
    for (int i = 0; i < 20; i++) {
      bms[2].answers = false; b.run(60000 + 137 * i); b.dev[1].settings = false; bms[2].answers = true; const uint32_t back = g_now;
      while (b.dev[1].cells.back() < back && g_now - back < 60000) b.run(8);
      slowest = std::max(slowest, g_now - back);
    }
    printf("      (and read again %.1f s after it comes back at most)\n", slowest / 1000.0);
    check("fast: a BMS that comes back is read within 8 s", slowest < 8000); }
  { Bench b(15); b.run(120000); const uint32_t from = g_now; b.run(1200000);
    printf("      (15 BMS: longest gap %.1f s)\n", b.longest_gap(from) / 1000.0);
    check("15 BMS: cells of all of them always read (offline limit 60 s)", b.longest_gap(from) < 40000); }
  { Bench b(2); bms[1].answers_info = false; b.run(60000); const uint32_t from = g_now; b.run(300000);
    check("a BMS that never sends the device info is read anyway", b.longest_gap(from) < 15000); }
  for (const uint32_t delay : {60, 350}) {  // time the BMS takes to answer
    answer_delay = delay; Bench b(2); fast(b.hub); b.run(60000); const uint32_t from = g_now; b.run(600000);
    printf("      (fast, answers in %u ms: longest gap %.1f s)\n", delay, b.longest_gap(from) / 1000.0);
    check("fast: cells never older than 5 s, no collisions", b.longest_gap(from) < 5000 && collisions == 0);
    uint32_t slowest = 0;
    for (int i = 0; i < 100; i++) {
      b.run(10000 + 371 * i % 9000); const uint32_t asked = g_now, before = b.hub.get_writes_verified();
      b.hub.handle_bms2sniffer_switch_or_number_uint32_event(1 + i % 2, 0x10, 0x20, 5000 + i);
      while (b.hub.get_writes_verified() == before && g_now - asked < 40000) b.run(8);
      slowest = std::max(slowest, g_now - asked);
    }
    printf("      (writes verified in %.1f s at most)\n", slowest / 1000.0);
    check("fast: 100 writes verified within 6 s, none sent again nor failed", slowest < 6000 &&
          b.hub.get_writes_retried() == 0 && b.hub.get_writes_failed() == 0 && collisions == 0);
  }
  answer_delay = 60;
  { Bench b(15); fast(b.hub); b.run(120000); const uint32_t from = g_now; b.run(600000);
    printf("      (fast, 15 BMS: longest gap %.1f s)\n", b.longest_gap(from) / 1000.0);
    check("fast, 15 BMS: cells of all of them always read", b.longest_gap(from) < 30000 && collisions == 0); }
  { Bench b(2); fast(b.hub); b.run(60000); bms[2].answers = false; b.run(5000);
    check("fast: 5 s without answers do not make a BMS unavailable", b.hub.is_node_available(2));
    b.run(15000); check("fast: 20 s do", !b.hub.is_node_available(2)); }
  for (const bool quick : {false, true}) for (const uint32_t delay : {60, 350}) {
    answer_delay = delay; Bench b(15); if (quick) fast(b.hub); b.run(120000);
    b.hub.set_broadcast_changes_to_all_bms(true); bool all = true; uint32_t slowest = 0;
    for (auto &d : b.dev) d.silence = 0;
    for (const int changes : {1, 2, 3, 8, 1, 3}) {
      const uint32_t before = b.hub.get_writes_verified(), asked = g_now;
      for (int k = 0; k < changes; k++) b.hub.handle_bms2sniffer_switch_or_number_uint32_event(1, 0x10, 0x20 + 4 * k, asked + changes);
      while (b.hub.get_writes_verified() < before + 15 * changes && g_now - asked < 200000) b.run(8);
      slowest = std::max(slowest, g_now - asked); all &= b.hub.get_writes_verified() == before + 15 * changes;
      b.run(7000 + 900 * changes);
    }
    uint32_t silence = 0; for (auto &d : b.dev) silence = std::max(silence, d.silence);
    printf("      (15 BMS, %s, answers in %u ms: 8 settings to all verified in %.0f s, longest silence of a BMS %.1f s)\n",
           quick ? "fast" : "default", delay, slowest / 1000.0, silence / 1000.0);
    check("15 BMS: broadcast changes all verified, none failed nor sent again", all && b.hub.get_writes_failed() == 0 &&
          b.hub.get_writes_retried() == 0 && collisions == 0);
    check("15 BMS: no BMS goes offline meanwhile (30 s without frames)", silence < 27000);
  }
  answer_delay = 60;
  { Bench b(2); fast(b.hub); b.run(60000); bms[1].answers_settings = false; const uint32_t from = g_now;
    b.hub.handle_bms2sniffer_switch_or_number_uint32_event(1, 0x10, 0x20, 1); b.run(45000);
    check("settings that never come: reported as failed, cells of both still read", b.hub.get_writes_failed() == 1 && b.longest_gap(from) < 8000); }
  answer_delay = 60;
  auto quick_bus = [](JkRS485Sniffer &hub) { fast(hub); hub.set_poll_interval(100); hub.set_bms_poll_gap(500); };
  { Bench b(15); quick_bus(b.hub); b.run(120000); const uint32_t from = g_now; b.run(600000);
    printf("      (short silence, 15 BMS: longest gap %.1f s)\n", b.longest_gap(from) / 1000.0);
    check("short silence, 15 BMS: cells never older than 7 s, no collisions", b.longest_gap(from) < 7000 && collisions == 0); }
  for (const uint32_t gap : {90, 200}) {  // the answer comes in four parts with pauses
    part_gap = gap; Bench b(4); quick_bus(b.hub); b.run(60000); const uint32_t from = g_now; b.run(300000);
    check("short silence: nothing sent during the pauses of an answer", collisions == 0 && b.longest_gap(from) < 9000); }
  part_gap = 8;
  { Bench b(2); quick_bus(b.hub); bms[1].delay = 450; bms[2].delay = 350; b.run(60000); talked_over = 0; b.run(300000);
    printf("      (late answers of BMS 1: BMS 2 interrupted %d times)\n", talked_over);
    check("short silence: a late answer of BMS 1 does not cut the one of BMS 2", talked_over == 0); }
  { Bench b(2); quick_bus(b.hub); b.run(60000); bms[2].answers = false; const uint32_t from = g_now; b.run(300000);
    check("short silence, BMS 2 missing: no collisions, BMS 1 on time", collisions == 0 && b.dev[0].longest_gap(from) < 3300);
    check("unanswered requests counted, no damaged frames", b.hub.get_polls_unanswered() >= 3 && b.hub.get_frames_damaged() == 0 && b.hub.get_frames_received() > 150); }
  return failures;
}
