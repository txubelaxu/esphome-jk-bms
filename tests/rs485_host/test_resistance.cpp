// Resistance of the bank, measured from the jumps of the current.
#include "bench.h"
#include <random>

int main() {
  std::mt19937 rng(7); std::normal_distribution<float> noise(0, 1);
  const auto near = [](float value, float expected, float margin) { return std::fabs(value - expected) <= margin; };
  // The voltage follows the current with a delay, as seen in real data
  const auto feed = [&](BatteryResistance &r, uint32_t &t, int seconds, float amps, float &last, uint32_t period, uint32_t lag, float mohm) {
    const uint32_t from = t; int jumps = 0;
    for (; t - from < uint32_t(seconds) * 1000; t += period) {
      const float seen = t - from < lag ? last : amps;
      jumps += r.update(t, 53.0f + seen * mohm / 1000 + 0.002f * noise(rng), amps + 0.3f * noise(rng));
    }
    last = amps; return jumps;
  };
  for (const uint32_t period : {380u, 1100u}) for (const uint32_t start : {1000u, 0xFFFF8000u}) {
    BatteryResistance r; uint32_t t = start; float last = 0; int jumps = 0;
    for (int i = 0; i < 12; i++) jumps += feed(r, t, 30, i % 2 ? -40 : 15 - 2 * i, last, period, 1200, 7.4f);
    printf("      (a reading every %u ms: %.2f mOhm)\n", period, r.milliohm());
    check("resistance: right although the voltage follows later, one result per jump", near(r.milliohm(), 7.4f, 0.15f) && jumps >= 11 && jumps <= 12 && r.count() == jumps);
  }
  { BatteryResistance r; uint32_t t = 1000; float last = 0; int jumps = 0;
    for (int i = 0; i < 40; i++) jumps += feed(r, t, 20, i % 2 ? 5 : 0, last, 380, 0, 7.4f);
    check("resistance: small jumps are not used", jumps == 0 && std::isnan(r.milliohm()));
    for (int i = 0; i < 200; i++) jumps += feed(r, t, 3, i % 2 ? 40 : 0, last, 380, 0, 7.4f);
    check("resistance: nor a current that does not settle", jumps == 0);
    for (int i = 0; i < 20; i++) jumps += feed(r, t, 30, i % 2 ? 40 : 0, last, 4000, 0, 7.4f);
    check("resistance: nor readings too far apart", jumps == 0);
    for (int i = 0; i < 4; i++) jumps += feed(r, t, 30, i % 2 ? 40 : 0, last, 380, 0, 7.4f);
    check("resistance: unknown with fewer than 5 jumps", r.count() < 5 && std::isnan(r.milliohm()));
    for (int i = 0; i < 44; i++) feed(r, t, 30, i % 2 ? 40 : 0, last, 380, 0, 7.4f);
    const float before = r.milliohm();
    for (int i = 0; i < 6; i++) feed(r, t, 30, i % 2 ? 40 : 0, last, 380, 0, 40);
    check("resistance: a few wrong jumps do not matter", near(r.milliohm(), before, 0.2f));
    for (int i = 0; i < 40; i++) feed(r, t, 30, i % 2 ? 40 : 0, last, 380, 0, 9.0f);
    check("resistance: it follows a real change", near(r.milliohm(), 9.0f, 0.15f));
    BatteryResistance other; const bool good = other.restore(r.save());
    check("resistance: the copy is the same", good && other.milliohm() == r.milliohm() && other.count() == r.count());
    auto bad = r.save(); bad.jumps[3] = NAN; const bool nan = other.restore(bad); bad = r.save(); bad.count = 200; const bool count = other.restore(bad);
    bad = r.save(); bad.next = 90; check("resistance: damaged copies are not used", !nan && !count && !other.restore(bad) && !other.restore({})); }
  // An inverter takes a second or two to follow a load: the current goes from one level to the other in steps
  { const auto ramps = [&](uint32_t ramp_ms, uint32_t period) {
      BatteryResistance r; uint32_t t = 1000; float amps = 0; int jumps = 0;
      for (int i = 0; i < 12; i++) {
        const float from = amps, to = i % 2 ? -40 : 10;
        for (uint32_t s = 0; s < 30000; s += period, t += period) {
          amps = s >= ramp_ms ? to : from + (to - from) * s / ramp_ms;
          jumps += r.update(t, 53.0f + amps * 7.4f / 1000 + 0.002f * noise(rng), amps + 0.3f * noise(rng));
        }
      }
      return std::make_pair(jumps, r.milliohm()); };
    for (const uint32_t period : {380u, 550u, 1100u}) {
      const auto quick = ramps(1500, period), slow = ramps(5000, period);
      printf("      (a reading every %u ms: %d jumps of 1.5 s, %.2f mOhm; %d jumps of 5 s)\n", period, quick.first, quick.second, slow.first);
      check("resistance: a jump that takes 1.5 s is used, one that takes 5 s is not", quick.first >= 11 && near(quick.second, 7.4f, 0.15f) && slow.first == 0);
    } }
  // Through the bus: complete frames only, and with the short reads
  measure_connections = true;
  { Bench b(1, 0); for (int i = 0; i < 16; i++) { bms[1].ma = i % 2 ? 50000 : -30000; bms[1].mv = 53000 + bms[1].ma / 1000 * 7; b.run(30000); }
    check("a reading every 5 s is not enough: unknown, not a wrong value", b.u[0].i.state == 50 && std::isnan(b.u[0].resistance.state)); }
  for (const uint32_t live : {0, 400}) {
    g_flash.clear();
    const auto often = [live](Bench &b) { if (!live) { b.hub.set_cell_info_interval(1000); b.hub.set_poll_interval(100); b.hub.set_bms_poll_gap(500); } };
    const auto load = [](Bench &b, int jumps, float mohm) {
      for (int i = 0; i < jumps; i++) { for (auto &[a, x] : bms) { x.ma = i % 2 ? 50000 : -30000; x.mv = 53000 + x.ma / 1000 * (mohm + a - 1); } b.run(30000); } };
    std::vector<uint32_t> settings;
    { Bench b(2, live); often(b); load(b, 4, 7); check(live ? "short reads: unknown at first" : "complete frames: unknown at first", std::isnan(b.u[0].resistance.state));
      { jk_rs485_sniffer::BmsSnapshot shot; b.u[0].dev.get_snapshot(&shot);
        check("the panel says how many jumps there are, and no value yet", shot.resistance_jumps >= 1 && shot.resistance_jumps < 5 && std::isnan(shot.resistance)); }
      load(b, 12, 7); printf("      (%.2f and %.2f mOhm)\n", b.u[0].resistance.state, b.u[1].resistance.state);
      check("each BMS its own resistance", near(b.u[0].resistance.state, 7, 0.1f) && near(b.u[1].resistance.state, 8, 0.1f));
      { jk_rs485_sniffer::BmsSnapshot shot; b.u[1].dev.get_snapshot(&shot);
        check("and the panel has the value", near(shot.resistance, 8, 0.1f) && shot.resistance_jumps >= 5); }
      bms[1].alive = false; b.run(120000); const bool gone = std::isnan(b.u[0].resistance.state) && !std::isnan(b.u[1].resistance.state);
      bms[1].alive = true; b.run(70000); check("unknown while offline, and back with the BMS", gone && near(b.u[0].resistance.state, 7, 0.1f));
      for (auto &x : b.u) x.dev.on_safe_shutdown(); }
    { Bench b(2, live); often(b); b.run(70000);
      check("known after a restart, and the copy of the settings is not touched", near(b.u[0].resistance.state, 7, 0.1f) && near(b.u[1].resistance.state, 8, 0.1f) && b.u[0].changed.state == "OK" && b.u[1].changed.state == "OK");
      b.u[0].dev.reset_cell_extra_resistance(); b.run(70000);
      check("started again after a repair, only that BMS", std::isnan(b.u[0].resistance.state) && !std::isnan(b.u[1].resistance.state)); }
    { Bench b(2, live); often(b); b.run(70000); check("and it stays so after another restart", std::isnan(b.u[0].resistance.state) && !std::isnan(b.u[1].resistance.state)); }
  }
  return failures;
}
