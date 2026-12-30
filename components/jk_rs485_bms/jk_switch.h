#pragma once

#include "esphome/core/component.h"
#include "esphome/components/switch/switch.h"

namespace esphome::jk_rs485_bms {

class JkRS485Bms;
class JkRS485BmsSwitch : public switch_::Switch, public Component {
 public:
  // Needed to create instances without arguments
  JkRS485BmsSwitch() = default;

  void set_parent(JkRS485Bms *parent) { this->parent_ = parent; };
  void set_register_address(uint16_t register_address) { this->register_address_ = register_address; };
  void set_third_element_of_frame(uint8_t third_element_of_frame) {
    this->third_element_of_frame_ = third_element_of_frame;
  };
  void set_data_length(uint8_t data_length) { this->data_length_ = data_length; };
  void dump_config() override;
  void loop() override {}
  float get_setup_priority() const override { return setup_priority::DATA; }

  void write_state(bool state) override;

 protected:
  JkRS485Bms *parent_{nullptr};
  uint16_t register_address_{0};
  uint8_t third_element_of_frame_{0};
  uint8_t data_length_{0};
};

}  // namespace esphome::jk_rs485_bms
