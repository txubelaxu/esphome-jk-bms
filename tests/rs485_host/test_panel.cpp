// What the panel of jk_rs485_web shows. With a folder as argument, it leaves there the files for the page.
#include "bench.h"
#include "jk_rs485_web/panel_json.h"
#include <cstdio>

static std::string json(Bench &b) {
  std::string text = "{\"bms\":[";
  for (int i = 0; i < 2; i++) {
    jk_rs485_sniffer::BmsSnapshot bms;
    if (b.u[i].dev.get_snapshot(&bms)) jk_rs485_web::append_bms(text, bms);
  }
  return text + "]}";
}
static void leave(const char *folder, const char *name, const void *data, size_t size) {
  if (folder == nullptr) return;
  FILE *f = fopen((std::string(folder) + "/" + name).c_str(), "wb"); fwrite(data, 1, size, f); fclose(f);
}

int main(int argc, char **argv) {
  const char *folder = argc > 1 ? argv[1] : nullptr;
  record_incidents = true;
  Bench b(2, 500);
  std::string text = json(b);
  check("before the first answer: no invented values", text.find("\"v\":null") != std::string::npos && text.find("\"on\":0") != std::string::npos && text.find("nan") == std::string::npos);
  bms[1].ma = -23400; b.run(60000); text = json(b); printf("      %s\n", text.c_str());
  check("values of the BMS", text.find("{\"a\":1,\"on\":1,\"al\":0,\"sw\":3,\"inc\":0") != std::string::npos && text.find("\"i\":-23.4") != std::string::npos);
  check("resistance of the bank: not measured, or no value yet", text.find("\"r\":null,\"rj\":") != std::string::npos);
  jk_rs485_sniffer::BmsSnapshot one; b.u[0].dev.get_snapshot(&one);
  bool cells = one.cells == 16; for (int i = 0; i < one.cells; i++) cells &= one.cell_mv[i] > 3000 && one.cell_mv[i] < 3700;
  check("its 16 cells", cells && one.temperature_max > -20 && one.temperature_max < 80);
  std::vector<uint8_t> raw; check("incident that does not exist", !b.u[0].dev.load_incident(1, &raw) && raw.empty());
  bms[1].ma = -95300; b.run(16000); check("seconds left before the cut-off", json(b).find("\"left\":null") > json(b).find("\"a\":2") - 200 && std::isfinite([&] { jk_rs485_sniffer::BmsSnapshot s; b.u[0].dev.get_snapshot(&s); return s.overcurrent_left; }()));
  leave(folder, "over.json", json(b).data(), json(b).size());
  b.run(14000); bms[1].ma = 0; bms[1].alarms = 1u << 13; bms[1].switches = 1; b.run(40000);
  check("incident as saved", b.u[0].dev.load_incident(1, &raw) && raw.size() == sizeof(IncidentRecorder::Record));
  check("the page knows its layout", sizeof(IncidentRecorder::Sample) == 16 && offsetof(IncidentRecorder::Record, samples) == 28 && offsetof(IncidentRecorder::Record, time) == 22);
  leave(folder, "1-1.bin", raw.data(), raw.size());
  if (b.u[1].dev.load_incident(1, &raw)) leave(folder, "2-1.bin", raw.data(), raw.size());
  bms[2].alive = false; b.run(90000); text = json(b);
  check("a BMS that does not answer: no old values", text.find("{\"a\":2,\"on\":0") != std::string::npos && text.find("\"c\":[]", text.find("\"a\":2")) != std::string::npos);
  leave(folder, "live.json", text.data(), text.size());
  return failures != 0;
}
