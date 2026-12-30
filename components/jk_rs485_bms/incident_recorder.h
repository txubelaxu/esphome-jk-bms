#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace esphome {
namespace jk_rs485_bms {

// Keeps the last readings of a BMS in RAM. When something happens (see Reason) they become an
// incident, to be saved in flash: at once, because the ESP may lose its power in the next seconds,
// with each new reason, and for the last time once some more readings have followed.
class IncidentRecorder {
 public:
  enum Reason : uint16_t {
    OVERCURRENT = 1,      // long enough over the limit of the BMS for a warning
    CUT_OFF_NEAR = 2,     // and about to be cut off
    ALARM = 4,            // a new one
    DISCHARGE_OFF = 8,
    CHARGE_OFF = 16,
    NO_ANSWER = 32,       // the BMS went offline
    OTHER_BMS = 64,       // incident in another BMS
    ASKED = 128,          // from a button
    ALWAYS = CUT_OFF_NEAR | ASKED,  // recorded even if it has just happened
  };
  static constexpr uint16_t SAMPLES = 150;             // a minute with short reads
  static constexpr uint32_t MIN_GAP_MS = 300;          // closer readings are left out, if nothing changes
  static constexpr uint32_t AFTER_MS = 20000;          // recorded after the last reason
  static constexpr uint32_t SAME_REASON_MS = 600000;   // not recorded again so soon: it may come and go
  static constexpr uint32_t VERSION = 1;

  struct Sample {
    uint32_t alarms;
    uint16_t time;       // 0.1 s, only the difference between two of them means something
    int16_t current;     // 0.1 A
    uint16_t voltage;    // 0.01 V
    uint16_t cell_max;   // mV
    uint16_t cell_min;   // mV
    uint8_t soc;         // %
    uint8_t switches;    // bit 0: charge on, bit 1: discharge on
  };
  struct Record {
    int64_t epoch;       // 0: the ESP did not know the time
    uint32_t version;
    uint32_t number;     // 1, 2, 3...
    uint32_t alarms;     // all those seen since the incident began
    uint16_t reasons;
    uint16_t time;       // of the first reason, as in the samples
    uint16_t next;       // where the next sample goes, so the oldest one when it is full
    uint16_t count;
    Sample samples[SAMPLES];
    bool valid() const { return this->version == VERSION && this->number > 0 && this->next < SAMPLES && this->count <= SAMPLES; }
    // i = 0: the oldest
    const Sample &at(uint16_t i) const { return this->samples[(this->next + SAMPLES - this->count + i) % SAMPLES]; }
    // Seconds since the first reason, negative before it
    float seconds(const Sample &sample) const { return (int16_t) (sample.time - this->time) / 10.0f; }
  };

  void set_last_number(uint32_t number) { this->record_.number = number; }
  const Record &record() const { return this->record_; }
  bool recording() const { return this->recording_; }

  void add(uint32_t now, Sample sample) {
    this->advance_(now);
    sample.time = this->time_();
    if (this->record_.count > 0) {
      const Sample &last = this->record_.at(this->record_.count - 1);
      if (this->clock_ - this->last_sample_ < MIN_GAP_MS && sample.alarms == last.alarms && sample.switches == last.switches)
        return;
    }
    this->last_sample_ = this->clock_;
    this->record_.samples[this->record_.next] = sample;
    this->record_.next = (this->record_.next + 1) % SAMPLES;
    this->record_.count = std::min<uint16_t>(this->record_.count + 1, SAMPLES);
    if (this->recording_)
      this->record_.alarms |= sample.alarms;
  }

  // Returns true when the record has to be saved. `other_alarm`: one that the last incident did not have
  bool trigger(uint32_t now, uint16_t reasons, int64_t epoch, bool other_alarm = false) {
    this->advance_(now);
    const uint16_t always = ALWAYS | (other_alarm ? ALARM : 0);
    for (uint8_t bit = 0; bit < 16 && !this->recording_; bit++) {
      const uint16_t reason = 1u << bit;
      if ((reasons & reason) && !(always & reason) && this->seen_[bit] != 0 && this->clock_ - this->seen_[bit] < SAME_REASON_MS)
        reasons &= ~reason;
    }
    if (this->recording_)
      reasons &= ~this->record_.reasons | (other_alarm ? ALARM : 0);
    if (reasons == 0)
      return false;
    if (!this->recording_) {
      this->recording_ = true;
      this->record_.version = VERSION;
      this->record_.number++;
      this->record_.epoch = epoch;
      this->record_.time = this->time_();
      this->record_.reasons = 0;
      this->record_.alarms = this->record_.count > 0 ? this->record_.at(this->record_.count - 1).alarms : 0;
    }
    this->record_.reasons |= reasons;
    this->last_reason_ = this->clock_;
    return true;
  }

  // Returns true once, when the incident is over and has to be saved for the last time
  bool finished(uint32_t now) {
    this->advance_(now);
    if (!this->recording_ || this->clock_ - this->last_reason_ < AFTER_MS)
      return false;
    this->recording_ = false;
    for (uint8_t bit = 0; bit < 16; bit++) {
      if ((this->record_.reasons >> bit) & 1)
        this->seen_[bit] = this->clock_;
    }
    return true;
  }

 protected:
  // millis() goes back to 0 after 49 days: this does not
  void advance_(uint32_t now) {
    this->clock_ += now - this->last_now_;
    this->last_now_ = now;
  }
  uint16_t time_() const { return this->clock_ / 100; }

  Record record_{};
  uint64_t clock_{1};
  uint64_t last_sample_{0};
  uint64_t last_reason_{0};
  uint64_t seen_[16]{};  // when an incident with this reason ended
  uint32_t last_now_{0};
  bool recording_{false};
};

}  // namespace jk_rs485_bms
}  // namespace esphome
