// Recording of the last minute before an incident.
#include "bench.h"
using Record = IncidentRecorder::Record;

static Record saved(int address, uint32_t number) {
  Record r{}; ESPPreferenceObject{uint32_t(0x4A4B5400 + address * 16 + number % 3)}.load(&r); return r;
}
static bool has(const Unit &x, const char *text) { return x.incident.state.find(text) != std::string::npos; }

int main() {
  record_incidents = true;
  { Bench b(2, 500); b.run(120000); auto &x = b.u[0]; auto &f = bms[1];
    check("normal use: nothing recorded, nothing written", x.incident.state == "None" && g_flash_syncs == 0);
    f.ma = -95000; b.run(6000); check("a peak of 6 s is not an incident", x.incident.state == "None");
    f.ma = -10000; b.run(60000); g_flash_writes = 0;
    f.ma = -95300; b.run(13000);
    check("over the limit: saved at once, before the cut-off", has(x, ": overcurrent. Peak -95.3 A") && saved(1, 1).valid() && g_flash_syncs > 0);
    check("and the same moment of the other BMS", has(b.u[1], ": incident in another BMS. Peak -10.0 A") && saved(2, 1).number == 1);
    b.run(14000); const int before = g_flash_writes;
    f.ma = 0; f.alarms = 1u << 13; f.switches = 1; f.mv = 53900; b.run(3000);
    check("cut-off: saved again with its alarm and its switch", has(x, "overcurrent, about to cut off, discharge off, alarm Discharge OCP. Peak") && g_flash_writes > before);
    b.run(30000); const Record r = saved(1, 1); const auto &first = r.at(0), &last = r.at(r.count - 1);
    printf("      (%u readings, from %.1f s to %.1f s, %d writes for 2 BMS)\n", r.count, r.seconds(first), r.seconds(last), g_flash_writes);
    check("the whole overcurrent is there, and 15 s more", r.seconds(first) < -12 && r.seconds(last) > 30 && first.current == -100 && last.current == 0);
    bool order = true, over = false;
    for (int i = 1; i < r.count; i++) { order &= r.seconds(r.at(i)) > r.seconds(r.at(i - 1)); over |= r.at(i).current == -953 && r.at(i).voltage == 5300 && r.at(i).switches == 3; }
    check("readings in order, with their values", order && over && last.switches == 1 && last.alarms == 1u << 13 && last.voltage == 5390 && last.cell_max >= last.cell_min && last.cell_min > 3200);
    const int writes = g_flash_writes;
    for (int k = 0; k < 20; k++) { f.alarms ^= 1u << 13; b.run(10000); }
    check("an alarm that comes and goes is not recorded each time", g_flash_writes == writes);
    f.alarms = 0; f.switches = 3; f.ma = -95000; b.run(28000);
    check("over the limit again: recorded before the cut-off too", g_flash_writes > writes && has(x, "about to cut off. Peak -95.0 A"));
    f.ma = 0; b.run(60000); const int quiet = g_flash_writes;
    f.alarms |= 1u << 18; b.run(5000); check("alarm of the GPS: ignored", g_flash_writes == quiet); }
  { Bench b(2, 500); b.run(30000);
    check("still there after a restart", has(b.u[0], ". Peak -95.") && has(b.u[1], "another BMS")); const uint32_t n0 = b.u[0].dev.last_incident();
    bms[1].alarms = 1u << 4; b.run(60000); check("next incident, with its number", saved(1, n0 + 1).number == n0 + 1 && has(b.u[0], "alarm Cell OVP"));
    bms[1].alarms = 1u << 4 | 1u << 11; b.run(60000); check("another alarm soon after: recorded too", saved(1, n0 + 2).number == n0 + 2 && has(b.u[0], "Cell UVP"));
    bms[2].alive = false; b.run(90000); check("a BMS that stops answering", has(b.u[1], ": no answer. Peak"));
    bms[2].alive = true; b.run(700000);
    b.u[0].dev.record_incident(); b.run(40000); check("asked for", has(b.u[0], ": asked for, alarm") );
    b.u[0].dev.record_incident(); b.run(40000); const uint32_t n = b.u[0].dev.last_incident();
    check("the last 3 are kept", saved(1, n).number == n && saved(1, n - 1).number == n - 1 && saved(1, n - 2).number == n - 2);
    g_log_lines = 0; b.u[0].dev.log_incidents(); b.run(8); const int one = g_log_lines; b.run(10000);
    check("written to the log little by little", one < 10 && g_log_lines > 300); }
  { Bench b(1, 500, [](int, Fake &f) { f.alarms = 1u << 5; f.switches = 0; }); const int writes = g_flash_writes; b.run(60000);
    check("an alarm that was already there when the ESP starts is not an incident", g_flash_writes == writes); }
  { g_flash.clear(); Bench b(1, 0); b.run(60000); bms[1].alarms = ~0u; bms[1].ma = -1500000; b.run(60000);
    check("without short reads, and all the alarms fit in Home Assistant", saved(1, 1).valid() && b.u[0].incident.state.size() <= 255 && has(b.u[0], "Peak -1500.0 A")); }
  { IncidentRecorder r; IncidentRecorder::Sample s{}; uint32_t t = 0xFFFFFFFFu - 30000;
    for (int i = 0; i < 100; i++, t += 400) { s.current = i; r.add(t, s); if (i == 50) r.trigger(t, 4, 0); }
    check("right when the clock of the ESP overflows", r.finished(t) == true || r.recording() == false || r.record().seconds(r.record().at(99)) > 19);
    check("times go on after it", std::fabs(r.record().seconds(r.record().at(99)) - 19.6f) < 0.2f && std::fabs(r.record().seconds(r.record().at(0)) + 20) < 0.2f);
    r.add(t, s); const int count = r.record().count; s.current++; r.add(t + 100, s); const bool left_out = r.record().count == count; s.alarms = 1; r.add(t + 150, s);
    check("closer readings are left out unless an alarm changes", left_out && r.record().count == count + 1); }
  { Record bad{}; bad.version = 1; bad.number = 1; bad.next = 999; check("damaged copies are not used", !bad.valid()); }
  return failures;
}
