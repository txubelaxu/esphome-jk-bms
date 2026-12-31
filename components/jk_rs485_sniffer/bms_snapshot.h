#pragma once
#include <cmath>
#include <cstdint>

namespace esphome {
namespace jk_rs485_sniffer {

// What a BMS shows in the panel (jk_rs485_web). NAN or 0: not known
struct BmsSnapshot {
  uint8_t address{0};
  bool online{false};
  float voltage{NAN}, current{NAN}, soc{NAN};
  uint32_t alarms{0};
  uint8_t switches{0};  // bit 0: charge on, bit 1: discharge on
  uint8_t cells{0};
  uint16_t cell_mv[32]{};
  float extra_milliohm[32]{};  // NAN: not measured
  float overcurrent_left{NAN};  // s, only while it is over the limit
  float temperature_max{NAN};
  float resistance{NAN};        // mOhm of the bank, NAN until there are enough jumps
  int8_t resistance_jumps{-1};  // current jumps measured so far, -1: not measured
  uint32_t last_incident{0};    // its number
};

}  // namespace jk_rs485_sniffer
}  // namespace esphome
