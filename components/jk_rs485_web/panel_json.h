#pragma once
#include <cstdio>
#include <string>
#include "../jk_rs485_sniffer/bms_snapshot.h"

namespace esphome {
namespace jk_rs485_web {

inline void append_number(std::string &json, const char *key, float value, int decimals) {
  char text[40];
  if (std::isfinite(value)) {
    snprintf(text, sizeof(text), ",\"%s\":%.*f", key, decimals, value);
  } else {
    snprintf(text, sizeof(text), ",\"%s\":null", key);  // JSON has no NaN
  }
  json += text;
}

inline void append_bms(std::string &json, const jk_rs485_sniffer::BmsSnapshot &bms) {
  char text[96];
  snprintf(text, sizeof(text), "%s{\"a\":%u,\"on\":%u,\"al\":%lu,\"sw\":%u,\"inc\":%lu", json.back() == '}' ? "," : "",
           (unsigned) bms.address, (unsigned) bms.online, (unsigned long) bms.alarms, (unsigned) bms.switches,
           (unsigned long) bms.last_incident);
  json += text;
  append_number(json, "v", bms.voltage, 2);
  append_number(json, "i", bms.current, 1);
  append_number(json, "soc", bms.soc, 0);
  append_number(json, "left", bms.overcurrent_left, 0);
  append_number(json, "tmax", bms.temperature_max, 1);
  append_number(json, "r", bms.resistance, 2);
  snprintf(text, sizeof(text), ",\"rj\":%d", (int) bms.resistance_jumps);
  json += text;
  json += ",\"c\":[";
  for (uint8_t i = 0; i < bms.cells && i < 32; i++) {
    snprintf(text, sizeof(text), i ? ",%u" : "%u", (unsigned) bms.cell_mv[i]);
    json += text;
  }
  json += "],\"x\":[";
  for (uint8_t i = 0; i < bms.cells && i < 32; i++) {
    if (std::isfinite(bms.extra_milliohm[i])) {
      snprintf(text, sizeof(text), i ? ",%.2f" : "%.2f", bms.extra_milliohm[i]);
    } else {
      snprintf(text, sizeof(text), i ? ",null" : "null");
    }
    json += text;
  }
  json += "]}";
}

}  // namespace jk_rs485_web
}  // namespace esphome
