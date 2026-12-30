#pragma once
#include <algorithm>
#include <array>
#include <cstdint>

namespace esphome {
namespace jk_rs485_sniffer {

// How long the BMSs take to answer a short read, from the last byte of the request to the last byte
// of the answer. The bus is only looked at once per loop, so each time is known as a range: the
// answer was not complete at `not_yet` and it was at `complete` (both in us since the request).
class ReplyTime {
 public:
  void add(uint32_t not_yet, uint32_t complete) {
    this->count_++;
    this->earliest_[bucket_(not_yet)]++;
    this->latest_[bucket_(complete)]++;
    this->min_ = std::min(this->min_, not_yet);
    this->max_ = std::max(this->max_, complete);
    this->max_not_yet_ = std::max(this->max_not_yet_, not_yet);
  }
  uint32_t count() const { return this->count_; }
  uint32_t min_us() const { return this->count_ ? this->min_ : 0; }
  uint32_t max_us() const { return this->max_; }
  // The slowest answer took at least this long
  uint32_t max_not_yet_us() const { return this->max_not_yet_; }
  // Whole ms under which `per_thousand` of the answers are
  uint32_t earliest_ms(uint32_t per_thousand) const { return this->percentile_(this->earliest_, per_thousand); }
  uint32_t latest_ms(uint32_t per_thousand) const { return this->percentile_(this->latest_, per_thousand); }

 protected:
  static constexpr size_t BUCKETS = 512;  // 1 ms each, the last one also holds what is longer
  using Histogram = std::array<uint32_t, BUCKETS>;
  static size_t bucket_(uint32_t us) { return std::min<size_t>(us / 1000, BUCKETS - 1); }
  uint32_t percentile_(const Histogram &histogram, uint32_t per_thousand) const {
    const uint64_t wanted = (uint64_t(this->count_) * per_thousand + 999) / 1000;
    uint64_t seen = 0;
    for (size_t i = 0; i < BUCKETS; i++) {
      seen += histogram[i];
      if (seen >= wanted && seen > 0)
        return i + 1;
    }
    return 0;
  }
  Histogram earliest_{};
  Histogram latest_{};
  uint32_t count_{0};
  uint32_t min_{UINT32_MAX};
  uint32_t max_{0};
  uint32_t max_not_yet_{0};
};

}  // namespace jk_rs485_sniffer
}  // namespace esphome
