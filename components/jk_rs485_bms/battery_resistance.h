#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace esphome {
namespace jk_rs485_bms {

// Resistance of the whole bank as the BMS sees it (cells, busbars and terminals), in mOhm.
//
// When the current jumps from one steady value to another, the voltage moves by resistance x
// jump. The averages of a few seconds before and after the jump are compared, not the readings
// next to it: the voltage and the current of the BMS do not follow a jump at the same time.
// The result is the median of the last jumps, so that a wrong one does not matter.
class BatteryResistance {
 public:
  static constexpr uint32_t BEFORE_MS = 6000;    // average before the jump
  static constexpr uint32_t RAMP_MS = 2000;      // the jump itself can take this long: not used
  static constexpr uint32_t SETTLE_MS = 2000;    // not used, right after it
  static constexpr uint32_t AFTER_MS = 4000;     // average after that
  static constexpr uint32_t MIN_SPAN_MS = 2000;  // of the readings of an average
  static constexpr uint32_t MAX_GAP_MS = 3500;
  static constexpr float MIN_JUMP_A = 8.0f, STEADY_A = 3.0f;
  static constexpr float MIN_MILLIOHM = 0.3f, MAX_MILLIOHM = 100.0f;
  static constexpr uint8_t JUMPS = 40, ENOUGH = 5;

  // Voltage in V and current in A of the same reading. Returns true if there is a new jump.
  bool update(uint32_t now_ms, float voltage, float current) {
    if (!std::isfinite(voltage) || !std::isfinite(current)) {
      this->pause();
      return false;
    }
    if (this->readings_ > 0 && now_ms - this->at_(this->readings_ - 1).ms > MAX_GAP_MS)
      this->pause();
    if (this->readings_ > 0 && now_ms - this->at_(this->readings_ - 1).ms < MIN_INTERVAL_MS)
      return false;
    if (this->readings_ == READINGS) {
      this->first_ = (this->first_ + 1) % READINGS;
      this->readings_--;
    }
    this->at_(this->readings_++) = {now_ms, voltage, current};
    Window before, settle, after;
    for (uint8_t i = 0; i < this->readings_; i++) {
      const Reading &r = this->at_(i);
      const uint32_t age = now_ms - r.ms;
      if (age <= AFTER_MS)
        after.add(r);
      else if (age < AFTER_MS + SETTLE_MS)
        settle.add(r);
      else if (age >= AFTER_MS + SETTLE_MS + RAMP_MS && age <= AFTER_MS + SETTLE_MS + RAMP_MS + BEFORE_MS)
        before.add(r);
    }
    // The jump has to be over before the settling time, not in it. An inverter takes a second or two
    // to follow a load: a reading in the middle of the jump is in neither average.
    if (!before.steady() || !after.steady() || (settle.count > 0 && !after.steady_with(settle)))
      return false;
    const float jump = after.current() - before.current();
    if (std::fabs(jump) < MIN_JUMP_A)
      return false;
    this->pause();  // the same jump is not used twice
    const float milliohm = 1000.0f * (after.voltage() - before.voltage()) / jump;
    if (milliohm < MIN_MILLIOHM || milliohm > MAX_MILLIOHM)
      return false;
    this->jumps_[this->next_] = milliohm;
    this->next_ = (this->next_ + 1) % JUMPS;
    this->count_ = std::min<uint8_t>(this->count_ + 1, JUMPS);
    return true;
  }

  uint8_t count() const { return this->count_; }
  // NAN until there are enough jumps
  float milliohm() const {
    if (this->count_ < ENOUGH)
      return NAN;
    float sorted[JUMPS];
    std::copy(this->jumps_, this->jumps_ + this->count_, sorted);
    std::sort(sorted, sorted + this->count_);
    return (sorted[(this->count_ - 1) / 2] + sorted[this->count_ / 2]) / 2.0f;
  }
  // The next readings cannot be compared with the previous ones
  void pause() { this->readings_ = 0; }

  // Data that survives a restart
  struct Saved {
    uint32_t version;
    uint32_t count;
    uint32_t next;
    float jumps[JUMPS];
  };
  static constexpr uint32_t SAVED_VERSION = 1;
  Saved save() const {
    Saved saved{SAVED_VERSION, this->count_, this->next_, {}};
    std::copy(this->jumps_, this->jumps_ + JUMPS, saved.jumps);
    return saved;
  }
  bool restore(const Saved &saved) {
    bool valid = saved.version == SAVED_VERSION && saved.count > 0 && saved.count <= JUMPS && saved.next < JUMPS &&
                 (saved.count == JUMPS || saved.next == saved.count);
    for (uint32_t i = 0; valid && i < saved.count; i++)
      valid = saved.jumps[i] >= MIN_MILLIOHM && saved.jumps[i] <= MAX_MILLIOHM;
    if (!valid)
      return false;
    *this = BatteryResistance();
    this->count_ = saved.count;
    this->next_ = saved.next;
    std::copy(saved.jumps, saved.jumps + JUMPS, this->jumps_);
    return true;
  }

 protected:
  static constexpr uint32_t MIN_INTERVAL_MS = 300;
  static constexpr uint8_t READINGS = (BEFORE_MS + RAMP_MS + SETTLE_MS + AFTER_MS) / MIN_INTERVAL_MS + 2;
  struct Reading {
    uint32_t ms;
    float voltage, current;
  };
  struct Window {
    float sum_v{0}, sum_i{0}, min_i{0}, max_i{0};
    uint32_t first{0}, last{0};
    uint8_t count{0};
    void add(const Reading &r) {
      this->min_i = this->count == 0 ? r.current : std::min(this->min_i, r.current);
      this->max_i = this->count == 0 ? r.current : std::max(this->max_i, r.current);
      if (this->count == 0)
        this->first = r.ms;
      this->last = r.ms;
      this->sum_v += r.voltage;
      this->sum_i += r.current;
      this->count++;
    }
    bool steady() const {
      return this->count >= 2 && this->last - this->first >= MIN_SPAN_MS && this->max_i - this->min_i < STEADY_A;
    }
    bool steady_with(const Window &other) const {
      return std::max(this->max_i, other.max_i) - std::min(this->min_i, other.min_i) < STEADY_A;
    }
    float voltage() const { return this->sum_v / this->count; }
    float current() const { return this->sum_i / this->count; }
  };
  Reading &at_(uint8_t i) { return this->history_[(this->first_ + i) % READINGS]; }

  Reading history_[READINGS]{};
  uint8_t first_{0}, readings_{0};
  float jumps_[JUMPS]{};
  uint8_t next_{0}, count_{0};
};

}  // namespace jk_rs485_bms
}  // namespace esphome
