// Drives the real jk_rs485_sniffer / jk_rs485_bms sources against two simulated JK-PB
// (0x01 and 0x02) on a virtual RS485 bus, with the ESP acting as master.
#include <map>
#include "jk_rs485_bms/jk_rs485_bms.h"
using namespace esphome;
using namespace esphome::jk_rs485_bms;

uint32_t g_now = 1000, g_blocked_us = 0;
std::deque<uint8_t> g_rx;

static uint16_t crc(const uint8_t *d, size_t n) {
  uint16_t c = 0xFFFF;
  while (n--) { c ^= *d++; for (int i = 0; i < 8; i++) c = (c & 1) ? (c >> 1) ^ 0xA001 : c >> 1; }
  return c;
}
struct FakeBms { std::vector<uint8_t> settings, cells, info; bool alive{true}; int polls{0}; };
static std::map<int, FakeBms> bms;
static std::deque<std::pair<uint32_t, std::vector<uint8_t>>> in_flight;
static std::vector<std::vector<uint8_t>> writes;
static int collisions = 0, failures = 0;

static void put32(std::vector<uint8_t> &f, int at, uint32_t v) { for (int i = 0; i < 4; i++) f[at + i] = v >> (8 * i); }
static std::vector<uint8_t> new_frame(int type) {
  std::vector<uint8_t> f(308, 0);
  f[0] = 0x55; f[1] = 0xAA; f[2] = 0xEB; f[3] = 0x90; f[4] = type;
  return f;
}
static std::vector<uint8_t> sealed(std::vector<uint8_t> f, int addr) {
  if (f[4] == 1) f[270] = addr;
  uint8_t s = 0; for (int i = 0; i < 299; i++) s += f[i];
  f[299] = s; f[300] = addr;
  return f;
}
void bus_tx(const std::vector<uint8_t> &f) {
  if (!in_flight.empty()) collisions++;
  const int addr = f[0], reg = f[2] << 8 | f[3];
  const bool poll = f[2] == 0x16;
  if (!poll) writes.push_back(f);
  if (!bms.count(addr) || !bms[addr].alive) return;
  auto &b = bms[addr];
  if (poll) {
    b.polls++;
    in_flight.push_back({g_now + 120, sealed(f[3] == 0x1E ? b.settings : f[3] == 0x20 ? b.cells : b.info, addr)});
    return;
  }
  if (reg == 0x1504) { b.info[266] = f[7]; b.info[267] = f[8]; }
  else if (f[6] == 2) { b.settings[6 + reg - 0x1000] = f[8]; b.settings[7 + reg - 0x1000] = f[7]; }
  else put32(b.settings, 6 + reg - 0x1000, uint32_t(f[7]) << 24 | f[8] << 16 | f[9] << 8 | f[10]);
  std::vector<uint8_t> ack(f.begin(), f.begin() + 6);
  uint16_t c = crc(ack.data(), 6); ack.push_back(c); ack.push_back(c >> 8);
  in_flight.push_back({g_now + 120, ack});
}

static void check(const char *what, bool ok) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); failures += !ok; }

struct Unit {
  JkRS485Bms dev{};
  binary_sensor::BinarySensor online, alarm;
  sensor::Sensor cell, res;
  JkRS485BmsNumber cells, bulk, scp, precharge, rcv, rfv;
  JkRS485BmsSwitch charging, heating, display;
};
template<typename T> void wire(T &e, JkRS485Bms &d, uint16_t reg, uint8_t hi, uint8_t len) {
  e.set_parent(&d); e.set_register_address(reg); e.set_third_element_of_frame(hi); e.set_data_length(len);
}

int main(int argc, char **argv) {
  // Scaling factors as declared in number/__init__.py, passed by run.sh
  const float f_scp = atof(argv[1]), f_pre = atof(argv[2]);
  static jk_rs485_sniffer::JkRS485Sniffer hub{};
  static Unit u[2];
  hub.set_talk_pin_needed(false);
  hub.setup();
  hub.set_broadcast_changes_to_all_bms(true);
  for (int i = 0; i < 2; i++) {
    auto &b = bms[i + 1];
    b.settings = new_frame(1); b.cells = new_frame(2); b.info = new_frame(3);
    put32(b.settings, 114, 16); put32(b.settings, 118, 1); put32(b.settings, 122, 1);
    put32(b.settings, 134, 1500); put32(b.settings, 274, 5);
    b.settings[282] = 0x50; b.settings[283] = 0x02;  // display on + smart sleep + float mode
    for (int c = 0; c < 16; c++) { b.cells[6 + 2 * c] = 0x1C; b.cells[7 + 2 * c] = 0x0D; b.cells[80 + 2 * c] = 75; }
    b.info[266] = 10; b.info[267] = 25;
    auto &x = u[i]; auto &d = x.dev;
    d.set_sniffer_parent(&hub); d.set_address(i + 1); hub.register_device(&d);
    d.set_status_online_binary_sensor(&x.online); d.set_alarm_wireres_binary_sensor(&x.alarm);
    d.set_cell_voltage_sensor(0, &x.cell); d.set_cell_resistance_sensor(0, &x.res);
    wire(x.cells, d, 0x006C, 0x10, 4); x.cells.set_factor(0); d.set_cell_count_settings_number(&x.cells);
    wire(x.bulk, d, 0x0020, 0x10, 4); x.bulk.set_factor(3); d.set_cell_request_charge_voltage_number(&x.bulk);
    wire(x.scp, d, 0x0080, 0x10, 4); x.scp.set_factor(f_scp); d.set_short_circuit_protection_delay_number(&x.scp);
    wire(x.precharge, d, 0x010C, 0x11, 4); x.precharge.set_factor(f_pre); d.set_precharging_time_from_discharge_number(&x.precharge);
    wire(x.rcv, d, 0x0104, 0x15, 2); d.set_cell_request_charge_voltage_time_number(&x.rcv);
    wire(x.rfv, d, 0x0104, 0x15, 2); d.set_cell_request_float_voltage_time_number(&x.rfv);
    wire(x.charging, d, 0x0070, 0x10, 4); d.set_charging_switch(&x.charging);
    wire(x.heating, d, 0x0014, 0x11, 2); d.set_heating_switch(&x.heating);
    wire(x.display, d, 0x0014, 0x11, 2); d.set_display_always_on_switch(&x.display);
    d.setup();
  }
  auto run = [&](uint32_t ms) {
    for (uint32_t end = g_now + ms, tick = 0; g_now < end; g_now += 5, tick += 5) {
      while (!in_flight.empty() && in_flight.front().first <= g_now) {
        for (auto b : in_flight.front().second) g_rx.push_back(b);
        in_flight.pop_front();
      }
      hub.loop();
      if (tick % 3000 == 0) for (auto &x : u) x.dev.update();
    }
  };
  auto last32 = [](size_t i) { auto &f = writes[i]; return uint32_t(f[7]) << 24 | f[8] << 16 | f[9] << 8 | f[10]; };

  u[0].heating.write_state(true); u[0].rcv.call(2);
  run(3);
  check("no grouped register write before its values were read", writes.empty());

  writes.clear(); run(60000);
  check("both BMS online, cell voltage read", u[0].online.state && u[1].online.state && std::fabs(u[0].cell.state - 3.356f) < 0.001f);
  check("short circuit delay read in us", u[0].scp.state == 1500);

  writes.clear(); collisions = 0; g_blocked_us = 0;
  u[0].charging.write_state(false); run(4000);
  check("charging OFF on BMS 1 leaves BMS 2 charging (broadcast on)", bms[1].settings[118] == 0 && bms[2].settings[118] == 1);

  writes.clear(); u[0].bulk.call(3.35f); run(4000);
  check("3.35 V written as 3350 mV to both BMS", writes.size() == 2 && last32(0) == 3350 && last32(1) == 3350);

  hub.set_broadcast_changes_to_all_bms(false);
  writes.clear(); u[0].scp.call(1500); run(2000);
  check("short circuit delay 1500 us written as 1500", writes.size() == 1 && last32(0) == 1500);
  writes.clear(); u[0].precharge.call(5); run(2000);
  check("precharge 5 s written as 5", writes.size() == 1 && last32(0) == 5);

  writes.clear(); u[0].heating.write_state(true); run(2000);
  check("heating toggled, undeclared bits kept (0x0251)", writes.size() == 1 && writes[0][7] == 0x02 && writes[0][8] == 0x51);

  run(20000); writes.clear(); u[0].rcv.call(0.9f); run(2000);
  check("charge time 0.9 h written as 9, float time kept", writes.size() == 1 && writes[0][7] == 9 && writes[0][8] == 25);

  hub.set_broadcast_changes_to_all_bms(true);
  for (int i = 0; i < 40; i++) { u[i % 2].bulk.call(3.40f + i * 0.001f); run(35); }
  run(30000);
  check("no transmission over an answer in flight", collisions == 0);
  check("writes do not block the loop", g_blocked_us < 100000);
  check("fast slider changes: the last value reaches both BMS", bms[1].settings[38] == (3439 & 0xFF) && bms[2].settings[38] == (3439 & 0xFF));

  bms[2].alive = false; bms[2].polls = 0; run(45000);
  check("silent BMS goes offline, the other stays online", !u[1].online.state && u[0].online.state);
  check("silent BMS: alarm unknown, voltage and resistance N/A", !u[1].alarm.has_state() && std::isnan(u[1].cell.state) && std::isnan(u[1].res.state));
  writes.clear(); u[1].bulk.call(3.45f); u[1].rcv.call(1); run(3000);
  bool to2 = false; for (auto &w : writes) to2 |= w[0] == 2;
  check("nothing written to a silent BMS", !to2);
  bms[2].alive = true; run(60000);
  check("BMS comes back online", u[1].online.state && !std::isnan(u[1].cell.state));
  return failures;
}
