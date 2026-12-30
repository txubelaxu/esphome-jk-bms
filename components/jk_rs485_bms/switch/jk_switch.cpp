#include "../jk_rs485_bms.h"
#include "../jk_switch.h"

#ifndef ESPHOME_LOG_TAG  // ESPHome < 2026.11.0
#define ESPHOME_LOG_TAG(name, tag) static const char *const name = tag
#endif

namespace esphome::jk_rs485_bms {

ESPHOME_LOG_TAG(TAG, "jk_rs485_bms.switch");

static const uint8_t FUNCTION_WRITE = 0x00;
static const uint8_t COMMAND_WRITE_REGISTER = 0x05;

void JkRS485BmsSwitch::dump_config() { LOG_SWITCH("", "JkRS485BmsSwitch DUMP CONFIG", this); }

void JkRS485BmsSwitch::write_state(bool state) {
  if (this->parent_ == nullptr) {
    ESP_LOGE(TAG, "Parent is null");
    return;
  }

  if (this->data_length_ > 0) {
    // The entity keeps its state when the BMS cannot receive the change
    if (!this->parent_->accepts_write(this->register_address_, this->third_element_of_frame_))
      return;
    this->publish_state(state);
    if (this->register_address_ == 0x0014) {
      this->parent_->trigger_bms2sniffer_switch16_event(this->register_address_, this->third_element_of_frame_, this,
                                                        state);
    } else {
      std::uint64_t value_to_send = (state) ? 0x00000001 : 0x00000000;
      this->parent_->trigger_bms2sniffer_switch_or_number_uint32_event(this->register_address_,
                                                                       this->third_element_of_frame_, value_to_send);
    }
  }
}

}  // namespace esphome::jk_rs485_bms
