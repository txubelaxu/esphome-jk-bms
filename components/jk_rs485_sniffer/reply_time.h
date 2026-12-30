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
    this->histogram_[std::min<size_t>(complete / 1000, BUCKETS - 1)]++;
    this->slowest_not_yet_ = std::max(this->slowest_not_yet_, not_yet);
    this->slowest_ = std::max(this->slowest_, complete);
  }
  uint32_t count() const { return this->count_; }
  // The slowest answer took between these two
  uint32_t slowest_not_yet_us() const { return this->slowest_not_yet_; }
  uint32_t slowest_us() const { return this->slowest_; }
  // Whole ms under which `percent` of the answers are
  uint32_t under_ms(uint32_t percent) const {
    const uint64_t wanted = (uint64_t(this->count_) * percent + 99) / 100;
    uint64_t seen = 0;
    for (size_t i = 0; i < BUCKETS - 1; i++) {
      seen += this->histogram_[i];
      if (seen >= wanted)
        return i + 1;
    }
    return this->slowest_ / 1000 + 1;
  }

 protected:
  static constexpr size_t BUCKETS = 64;  // 1 ms each, the last one holds all that is longer
  std::array<uint32_t, BUCKETS> histogram_{};
  uint32_t count_{0};
  uint32_t slowest_not_yet_{0};
  uint32_t slowest_{0};
};

}  // namespace jk_rs485_sniffer
}  // namespace esphome
