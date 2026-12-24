#include <algorithm>
#include <cstring>
#include <string>
#include "jk_rs485_sniffer.h"


namespace esphome {
namespace jk_rs485_sniffer {

namespace {
// ESPHome 2026.11 removed the std::string-returning format_hex_pretty(). This
// local helper keeps the same output ("AA.BB.CC (N)") on every ESPHome version.
std::string jk_hex_dump(const uint8_t *data, size_t length) {
  static const char HEX_CHARS[] = "0123456789ABCDEF";
  if (data == nullptr || length == 0)
    return "";
  std::string out;
  out.reserve(length * 3 + 8);
  for (size_t i = 0; i < length; i++) {
    if (i > 0)
      out += '.';
    out += HEX_CHARS[(data[i] >> 4) & 0x0F];
    out += HEX_CHARS[data[i] & 0x0F];
  }
  out += " (" + std::to_string(length) + ")";
  return out;
}
}  // namespace


static const char *const TAG = "jk_rs485_sniffer";

static const uint16_t JKPB_RS485_MASTER_SHORT_REQUEST_SIZE = 8;
static const uint16_t JKPB_RS485_MASTER_REQUEST_SIZE = 11;
static const uint16_t JKPB_RS485_RESPONSE_SIZE = 308;

static const uint16_t JKPB_RS485_NUMBER_OF_ELEMENTS_TO_COMPUTE_CHECKSUM = 299;
static const uint16_t JKPB_RS485_FRAME_TYPE_ADDRESS = 4;
static const uint16_t JKPB_RS485_FRAME_TYPE_ADDRESS_FOR_FRAME_TYPE_x01 = 264;
static const uint16_t JKPB_RS485_FRAME_COUNTER_ADDRESS = 5;
static const uint16_t JKPB_RS485_CHECKSUM_INDEX = 299;
static const uint16_t JKPB_RS485_ADDRESS_OF_RS485_ADDRESS = 300;

static const uint16_t MIN_SILENCE_MILLISECONDS = 150;                           //MIN TIME THAT MEANS THAT THERE IS A SILENCE
static const uint16_t MIN_SILENCE_NEEDED_BEFORE_SPEAKING_MILLISECONDS = 250;

static const uint32_t TIME_BETWEEN_CELL_INFO_REQUESTS_MILLISECONDS       =  5000;
static const uint32_t TIME_BETWEEN_DEVICE_SETTINGS_REQUESTS_MILLISECONDS = 10000; //5000
// Holds the charge and float times, written together: a change made in the JK app must be read
// before one of them is written from here
static const uint32_t TIME_BETWEEN_DEVICE_INFO_REQUESTS_MILLISECONDS     = 300000;
// With a real master on the bus each request may collide with its traffic
static const uint32_t TIME_BETWEEN_DEVICE_INFO_REQUESTS_REAL_MASTER_MILLISECONDS = 3600000;

static const uint16_t SILENCE_BEFORE_ACTING_AS_MASTER = 2000;
static const uint16_t SILENCE_BEFORE_REUSING_NETWORK_ACTING_AS_MASTER=400;
static const uint16_t TIME_BEFORE_NEXT_POOLING_MILLISECONDS=750;
static const uint16_t TIME_BETWEEN_CONSECUTIVE_REQUEST_SENDINGS_TO_SAME_SLAVE=2500;


static const uint16_t TIME_BETWEEN_NETWORK_SCAN_MILLISECONDS=500;  // mejorar
static const uint16_t NO_MESSAGE_RECEIVED_TIME_SET_AS_UNAVAILABLE_MILLISECONDS = 10000;
// ESP acting as master: a node is set unavailable after this many consecutive polls
// without answer. A time limit does not work there: with many BMSs on the bus each one
// is only polled every few seconds.
static const uint8_t MAX_MISSED_REQUESTS = 3;
// Writes waiting for a bus silence. A broadcast change takes one entry per BMS.
static const size_t WRITE_QUEUE_MAX_SIZE = 32;
// A write is sent again when the BMS still reports another value, up to this many times
static const uint8_t WRITE_MAX_ATTEMPTS = 3;
// Frames received sooner than this after a write may still carry the previous value
static const uint32_t WRITE_SETTLE_TIME_MILLISECONDS = 1000;
static const uint32_t WRITE_VERIFY_TIMEOUT_MILLISECONDS = 30000;

enum RxParseResult : uint8_t {
  RX_NO_DATA = 0,
  RX_PARSED_SHORT = 1,
  RX_PARSED_REQUEST = 2,
  RX_PARSED_RESPONSE = 3,
  RX_NEED_MORE = 4,
  RX_RESYNC = 5,
  RX_CHECKSUM_FAIL = 6,
};

static const char *rx_result_to_string(uint8_t value) {
  switch (value) {
    case RX_NO_DATA:
      return "no_data";
    case RX_PARSED_SHORT:
      return "parsed_short";
    case RX_PARSED_REQUEST:
      return "parsed_request";
    case RX_PARSED_RESPONSE:
      return "parsed_response";
    case RX_NEED_MORE:
      return "need_more";
    case RX_RESYNC:
      return "resync";
    case RX_CHECKSUM_FAIL:
      return "checksum_fail";
    default:
      return "unknown";
  }
}

std::vector<unsigned char> pattern_response_header = {0x55, 0xAA, 0xEB, 0x90};

// Reversed CRC-16/MODBUS polynomial (0xA001), used below.
static const uint16_t CRC16_MODBUS_POLY_REVERSED = 0xA001;

uint16_t crc16_c(const uint8_t data[], const uint16_t len) {
    uint16_t crc = 0xFFFF;
    for (uint16_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int j = 0; j < 8; ++j) {
            if ((crc & 0x1) == 1) {
                crc = (crc >> 1) ^ CRC16_MODBUS_POLY_REVERSED;
            } else {
                crc = crc >> 1;
            }
        }
    }
    return (((crc & 0x00FF)<<8) | ((crc & 0xFF00))>>8);
}

uint16_t chksum(const uint8_t data[], const uint16_t len) {
  uint16_t checksum = 0;
  for (uint16_t i = 0; i < len; i++) {
    checksum = checksum + data[i];
  }
  return checksum;
}


void JkRS485Sniffer::set_broadcast_changes_to_all_bms(bool state) {
    this->broadcast_changes_to_all_bms_ = state;
    ESP_LOGD(TAG, state ? "Broadcast to All BMSs ACTIVATED" : "Broadcast to All BMSs DEACTIVATED");
}



bool JkRS485Sniffer::get_broadcast_changes_to_all_bms() const {
    return this->broadcast_changes_to_all_bms_;
}


void JkRS485Sniffer::handle_bms2sniffer_event(std::uint8_t slave_address, std::string event, std::uint8_t frame_type){
  // Maneja el evento aquí. Por ejemplo, puedes imprimir el evento:
  ESP_LOGD(TAG,"Received Event from BMS.. [address:0x%02X] @ %d -->  %s", slave_address, frame_type, event.c_str());
  const uint32_t now=millis();

  // rs485_network_node[] only has 16 slots (valid addresses 0-15).
  // slave_address comes from the BMS's own configured `bms_address`
  // (YAML, not range-validated there either) - guard here too so a
  // stray/typo'd address can't write past the end of the array.
  // Same class of bug as the one fixed in manage_rx_buffer_(), 2026-08-18.
  if (slave_address > 15) {
    ESP_LOGE(TAG, "slave_address 0x%02X out of range (max 15), ignoring event", slave_address);
    return;
  }

  if (frame_type==1){
    this->rs485_network_node[slave_address].last_device_settings_request_received_OK=now;  
    this->rs485_network_node[slave_address].counter_device_settings_received++;
    ESP_LOGD(TAG, "updated last_device_settings_request_received_OK");
  } else if (frame_type==2){
    this->rs485_network_node[slave_address].last_cell_info_request_received_OK=now;  
    this->rs485_network_node[slave_address].counter_cell_info_received++;
    ESP_LOGD(TAG, "updated last_cell_info_request_received_OK");
  } else if (frame_type==3){
    this->rs485_network_node[slave_address].last_device_info_request_received_OK=now;  
    this->rs485_network_node[slave_address].counter_device_info_received++;
    ESP_LOGD(TAG, "updated last_device_info_request_received_OK");
  } else {

  }


  this->last_jk_rs485_network_activity_=now;
  if (this->act_as_master==true){
    this->last_message_received_acting_as_master=now;
  }  
}

void JkRS485Sniffer::handle_bms2sniffer_switch_or_number_uint32_event(std::uint8_t slave_address, std::uint8_t third_element_of_frame, std::uint16_t register_address, std::uint32_t value) {

  // 02.10.10.78.00.02.04.00.00.00.00.37.A9
  // 02.10.10.78.00.02.04.00.00.00.01.F6.69.

  // 02.10.10.78.00.02.04.00.00.00.00.37.A9

  // 02.10.10.00.00.02.04.00.00.0D.AC.35.C6 (13)

  // rs485_network_node[] only has 16 slots - see handle_bms2sniffer_event().
  if (slave_address > 15) {
    ESP_LOGE(TAG, "slave_address 0x%02X out of range (max 15), ignoring", slave_address);
    return;
  }

  if (rs485_network_node[slave_address].available) {
    send_command_switch_or_number_to_slave_uint32(slave_address,third_element_of_frame,register_address,value);
  }

  // The charging (0x1070) and discharging (0x1074) switches are never broadcast: with
  // batteries in parallel, one click would cut the whole bank.
  const bool never_broadcast =
      third_element_of_frame == 0x10 && (register_address == 0x0070 || register_address == 0x0074);
  if (this->broadcast_changes_to_all_bms_ && never_broadcast) {
    ESP_LOGI(TAG, "Charging/discharging switch written to address 0x%02X only, not broadcast", slave_address);
  }

  if (this->broadcast_changes_to_all_bms_ && !never_broadcast){
    for (uint8_t j = 1; j < 16; ++j) {
        if (rs485_network_node[j].available && slave_address!=j) {
            send_command_switch_or_number_to_slave_uint32(j,third_element_of_frame,register_address,value);
        }
    }
    this->report_broadcast_misses_(slave_address, third_element_of_frame, register_address);
  }


  

//  return (status == 0);
}


void JkRS485Sniffer::handle_bms2sniffer_switch_or_number_int32_event(std::uint8_t slave_address, std::uint8_t third_element_of_frame, std::uint16_t register_address, std::int32_t value) {

  // 02.10.10.78.00.02.04.00.00.00.00.37.A9
  // 02.10.10.78.00.02.04.00.00.00.01.F6.69.

  // 02.10.10.78.00.02.04.00.00.00.00.37.A9

  // rs485_network_node[] only has 16 slots - see handle_bms2sniffer_event().
  if (slave_address > 15) {
    ESP_LOGE(TAG, "slave_address 0x%02X out of range (max 15), ignoring", slave_address);
    return;
  }

  if (rs485_network_node[slave_address].available) {
    send_command_switch_or_number_to_slave_int32(slave_address,third_element_of_frame,register_address,value);
  }

  if (this->broadcast_changes_to_all_bms_==true){
    for (uint8_t j = 1; j < 16; ++j) {
        if (rs485_network_node[j].available && slave_address!=j) {
            send_command_switch_or_number_to_slave_int32(j,third_element_of_frame,register_address,value);
        }
    }
    this->report_broadcast_misses_(slave_address, third_element_of_frame, register_address);
  }


  

//  return (status == 0);
}

// value is the whole register for slave_address. The register is shared by several settings, so
// the other BMSs only take the bits in mask: a copy would also overwrite their other settings.
void JkRS485Sniffer::handle_bms2sniffer_switch_or_number_uint16_event(std::uint8_t slave_address, std::uint8_t third_element_of_frame, std::uint16_t register_address, std::uint16_t value, std::uint16_t mask) {

  // rs485_network_node[] only has 16 slots - see handle_bms2sniffer_event().
  if (slave_address > 15) {
    ESP_LOGE(TAG, "slave_address 0x%02X out of range (max 15), ignoring", slave_address);
    return;
  }

  if (rs485_network_node[slave_address].available) {
    send_command_switch_or_number_to_slave_uint16(slave_address,third_element_of_frame,register_address,value);
  }

  if (this->broadcast_changes_to_all_bms_) {
    for (auto *device : this->devices_) {
      if (device->get_address() != slave_address && this->is_node_available(device->get_address())) {
        device->on_broadcast_uint16(third_element_of_frame, register_address, value, mask);
      }
    }
    this->report_broadcast_misses_(slave_address, third_element_of_frame, register_address);
  }
}

// A broadcast change does not reach the configured BMSs that are not connected
void JkRS485Sniffer::report_broadcast_misses_(uint8_t origin, uint8_t third_element_of_frame,
                                              uint16_t register_address) {
  for (auto *device : this->devices_) {
    const uint8_t address = device->get_address();
    if (address < 16 && address != origin && !this->is_node_available(address)) {
      this->write_failed(address, third_element_of_frame, register_address, "BMS not connected");
    }
  }
}

void JkRS485Sniffer::write_failed(uint8_t address, uint8_t third_element_of_frame, uint16_t register_address,
                                  const char *reason) {
  char text[80];
  snprintf(text, sizeof(text), "BMS %u, register 0x%02X%02X: %s", (unsigned) address,
           (unsigned) third_element_of_frame, (unsigned) (register_address & 0xFF), reason);
  this->writes_failed_++;
  this->last_failed_write_ = text;
  ESP_LOGE(TAG, "Write failed. %s", text);
}

bool JkRS485Sniffer::get_pending_uint16(uint8_t address, uint8_t third_element_of_frame, uint16_t register_address,
                                        uint16_t *value) const {
  const uint8_t wanted[4] = {address, 0x10, third_element_of_frame, (uint8_t) (register_address & 0xFF)};
  const auto matches = [&](const PendingWrite &write) {
    if (!same_register_(write, wanted, address) || write.frame[6] != 2)
      return false;
    *value = (uint16_t(write.frame[7]) << 8) | write.frame[8];
    return true;
  };
  return std::any_of(this->write_queue_.begin(), this->write_queue_.end(), matches) ||
         std::any_of(this->unverified_writes_.begin(), this->unverified_writes_.end(), matches);
}

void JkRS485Sniffer::send_frame_(const uint8_t *frame, size_t size, uint8_t address) {
  if (talk_pin_needed_) { this->talk_pin_->digital_write(1); }
  delayMicroseconds(50); //50us
  this->write_array(frame, size);
  this->flush();
  if (talk_pin_needed_) { this->talk_pin_->digital_write(0); }
  delayMicroseconds(50); //50us

  const uint32_t now=millis();
  this->rs485_network_node[address].last_request_sent=now;
  this->last_jk_rs485_network_activity_=now;
}

// Queues a write. loop() sends it once the bus is silent, instead of right away from the
// number/switch control() call, where it could collide with a frame already on the bus.
void JkRS485Sniffer::enqueue_write_(const uint8_t *frame, size_t size, uint8_t address) {
  if (size > sizeof(PendingWrite::frame) || address > 15) {
    ESP_LOGE(TAG, "Invalid write (address 0x%02X, %u bytes), ignoring", address, (unsigned) size);
    return;
  }
  // A newer value for a register that is still waiting replaces the older one: dragging a
  // slider in Home Assistant would otherwise fill the queue and drop the final value.
  // The same goes for one already sent: it must not be sent again over the new value.
  this->unverified_writes_.erase(
      std::remove_if(this->unverified_writes_.begin(), this->unverified_writes_.end(),
                     [&](const PendingWrite &write) { return same_register_(write, frame, address); }),
      this->unverified_writes_.end());
  for (auto &queued : this->write_queue_) {
    if (same_register_(queued, frame, address)) {
      memcpy(queued.frame, frame, size);
      queued.attempts = 0;
      return;
    }
  }
  if (this->write_queue_.size() >= WRITE_QUEUE_MAX_SIZE) {
    this->write_failed(address, frame[2], frame[3], "too many writes waiting");
    return;
  }
  PendingWrite pending{};
  memcpy(pending.frame, frame, size);
  pending.size = size;
  pending.address = address;
  this->write_queue_.push_back(pending);
}

// Sends the oldest pending write. Returns true when a frame was sent.
bool JkRS485Sniffer::send_next_write_() {
  while (!this->write_queue_.empty()) {
    PendingWrite pending = this->write_queue_.front();
    this->write_queue_.pop_front();
    if (!this->rs485_network_node[pending.address].available) {
      this->write_failed(pending.address, pending.frame[2], pending.frame[3], "BMS not connected");
      continue;
    }
    this->send_frame_(pending.frame, pending.size, pending.address);
    pending.attempts++;
    pending.sent = millis();
    this->unverified_writes_.push_back(pending);
    // Read the settings back soon instead of waiting for their usual turn. The device info
    // frame holds the 0x1400 block (charge and float times).
    auto &node = this->rs485_network_node[pending.address];
    if (pending.frame[2] >= 0x14) {
      node.last_device_info_request_received_OK = 0;
    } else {
      node.last_device_settings_request_received_OK = 0;
    }
    return true;
  }
  return false;
}

bool JkRS485Sniffer::same_register_(const PendingWrite &write, const uint8_t *frame, uint8_t address) {
  return write.address == address && write.frame[2] == frame[2] && write.frame[3] == frame[3];
}

// Compares the writes sent to this BMS with the settings it has just reported. The short
// answer to a write only says that it was received, so it is not taken as a confirmation.
void JkRS485Sniffer::verify_writes_(uint8_t address, uint8_t frame_type, const std::vector<uint8_t> &data) {
  const uint32_t now = millis();
  for (auto it = this->unverified_writes_.begin(); it != this->unverified_writes_.end();) {
    // Block 0x1000 is reported by frame type 1 and block 0x1400 by type 3, both from byte 6
    const uint16_t reg = (uint16_t(it->frame[2]) << 8) | it->frame[3];
    const uint8_t reported_by = reg >= 0x1400 ? 3 : 1;
    const size_t at = 6 + reg - (reg >= 0x1400 ? 0x1400 : 0x1000);
    const uint8_t length = it->frame[6];
    if (it->address != address || reported_by != frame_type || now - it->sent < WRITE_SETTLE_TIME_MILLISECONDS ||
        at + length > JKPB_RS485_CHECKSUM_INDEX) {
      ++it;
      continue;
    }
    // Writes are big endian. Settings are reported little endian, but the pair of times of
    // the device info frame (one byte each) keeps its order.
    bool same = true;
    for (uint8_t i = 0; i < length; i++) {
      same &= data[at + i] == it->frame[7 + (reported_by == 3 ? i : length - 1 - i)];
    }
    if (same) {
      this->writes_verified_++;
      ESP_LOGI(TAG, "Write to address 0x%02X register 0x%04X verified", address, reg);
    } else if (it->attempts < WRITE_MAX_ATTEMPTS) {
      this->writes_retried_++;
      ESP_LOGW(TAG, "Write to address 0x%02X register 0x%04X not applied, sending it again (%u of %u)", address, reg,
               (unsigned) it->attempts + 1, (unsigned) WRITE_MAX_ATTEMPTS);
      this->write_queue_.push_back(*it);
    } else {
      this->write_failed(address, it->frame[2], it->frame[3], "not applied, the BMS keeps its value");
    }
    it = this->unverified_writes_.erase(it);
  }
}

// Gives up on the writes whose settings never came back
void JkRS485Sniffer::expire_unverified_writes_() {
  const uint32_t now = millis();
  for (auto it = this->unverified_writes_.begin(); it != this->unverified_writes_.end();) {
    if (now - it->sent <= WRITE_VERIFY_TIMEOUT_MILLISECONDS) {
      ++it;
      continue;
    }
    this->write_failed(it->address, it->frame[2], it->frame[3], "not verified, no settings received");
    it = this->unverified_writes_.erase(it);
  }
}

void JkRS485Sniffer::send_command_switch_or_number_to_slave_uint32(std::uint8_t slave_address, std::uint8_t third_element_of_frame, std::uint16_t register_address, std::uint32_t value) {
  uint8_t frame[13];
  uint8_t size=0;

  //[0x0000, 0x10,   0x04,  3,  0],
  //SENT:02.10.00.04.00.02.04.00.00.0D.AC.F9.F5 (13)
      // 02.10.10.78.00.02.04.00.00.00.00.37.A9
      // 02.10.10.78.00.02.04.00.00.00.01.F6.69.
      // 02.10.10.78.00.02.04.00.00.00.00.37.A9


  frame[0]  = slave_address ;                   // Slave Address
  frame[1]  = 0x10;                             //
  frame[2]  = third_element_of_frame;           // High byte of the register's absolute Modbus
                                                 // address (block_base + offset) - see register
                                                 // map PDF. NOT an arbitrary "verb": e.g. offset
                                                 // 0x010C in the 0x1000 block is absolute 0x110C,
                                                 // so its third_element_of_frame must be 0x11.
  frame[3]  = (register_address & 0x00FF) >> 0; // Low byte of the register's absolute address
                                                 // (i.e. of block_base + offset - the high byte
                                                 // already travels in third_element_of_frame above).
  frame[4]  = 0x00;                             // Fixed filler, not part of the address.
  frame[5]  = 0x02;                             //
  frame[6]  = 4;                                // Length of data in number of Bytes
  frame[7]  = (value & 0xFF000000) >> 24;       // Data Byte 1
  frame[8]  = (value & 0x00FF0000) >> 16;       // Data Byte 2
  frame[9]  = (value & 0x0000FF00) >> 8;        // Data Byte 3
  frame[10] = (value & 0x000000FF) >> 0;        // Data Byte 4
  size=13;

  uint16_t computed_checksum = crc16_c(frame, size-2);
  frame[11] = ((computed_checksum & 0xFF00)>>8);
  frame[12] = ((computed_checksum & 0x00FF)>>0);


  ESP_LOGD(TAG, "MESSAGE REQUEST TO SEND switch >>: %s",jk_hex_dump(frame, size).c_str());
  this->enqueue_write_(frame, size, slave_address);
}

void JkRS485Sniffer::send_command_switch_or_number_to_slave_uint16(std::uint8_t slave_address, std::uint8_t third_element_of_frame, std::uint16_t register_address, std::uint16_t value) {
  uint8_t frame[13];
  uint8_t size=0;

  //02.10.11.14.00.01.   02.  02.10.   B0.19

  frame[0]  = slave_address ;                   // Slave Address
  frame[1]  = 0x10;                             //
  frame[2]  = third_element_of_frame;           // High byte of the register's absolute Modbus
                                                 // address - see send_command_switch_or_number_to_slave_uint32().
  frame[3]  = (register_address & 0x00FF) >> 0; // Low byte of the register's absolute address.
  frame[4]  = 0x00;                             // Fixed filler, not part of the address.
  frame[5]  = 0x01;                             //
  frame[6]  = 2;                                // Length of data in number of Bytes
  frame[7]  = (value & 0xFF00) >> 8;            // Data Byte 1
  frame[8]  = (value & 0x00FF) >> 0;            // Data Byte 2
  size=11; 

  uint16_t computed_checksum = crc16_c(frame, size-2);
  frame[9] = ((computed_checksum & 0xFF00)>>8);
  frame[10] = ((computed_checksum & 0x00FF)>>0);
     


  ESP_LOGD(TAG, "MESSAGE REQUEST TO SEND switch or number >>: %s",jk_hex_dump(frame, size).c_str());
  this->enqueue_write_(frame, size, slave_address);
}

void JkRS485Sniffer::send_command_switch_or_number_to_slave_int32(std::uint8_t slave_address, std::uint8_t third_element_of_frame, std::uint16_t register_address, std::int32_t value) {
  uint8_t frame[13];
  uint8_t size=0;

  frame[0]  = slave_address ;                   // Slave Address
  frame[1]  = 0x10;                             //
  frame[2]  = third_element_of_frame;           // High byte of the register's absolute Modbus
                                                 // address - see send_command_switch_or_number_to_slave_uint32().
  frame[3]  = (register_address & 0x00FF) >> 0; // Low byte of the register's absolute address.
  frame[4]  = 0x00;                             // Fixed filler, not part of the address.
  frame[5]  = 0x02;                             //
  frame[6]  = 4;                                // Length of data in number of Bytes
  frame[7]  = (value & 0xFF000000) >> 24;       // Data Byte 1
  frame[8]  = (value & 0x00FF0000) >> 16;       // Data Byte 2
  frame[9]  = (value & 0x0000FF00) >> 8;        // Data Byte 3
  frame[10] = (value & 0x000000FF) >> 0;        // Data Byte 4
  size=13;

  uint16_t computed_checksum = crc16_c(frame, size-2);
  frame[11] = ((computed_checksum & 0xFF00)>>8);
  frame[12] = ((computed_checksum & 0x00FF)>>0);



  ESP_LOGD(TAG, "MESSAGE REQUEST TO SEND switch or number >>: %s",jk_hex_dump(frame, size).c_str());
  this->enqueue_write_(frame, size, slave_address);
}


void JkRS485Sniffer::send_request_to_slave(uint8_t address, uint8_t frame_type){

    uint8_t frame[11];
    frame[0] = address ;        // start sequence
    frame[1] = 0x10;            // start sequence
    frame[2] = 0x16;            // start sequence
    
    if (frame_type==1){
      frame[3] = 0x1E;          // start sequence
    } else if (frame_type==2){
      frame[3] = 0x20;          // start sequence
    } else if (frame_type==3){
      frame[3] = 0x1C;          // start sequence
    } else {
      return;
    }  
    frame[4] = 0x00;            // holding register
    frame[5] = 0x01;            // size of the value in byte
    frame[6] = 0x02;            // command word: 0x01 (activation), 0x02 (write), 0x03 (read), 0x05 (password), 0x06 (read all)
    frame[7] = 0x00;
    frame[8] = 0x00;
    
    uint16_t computed_checksum = crc16_c(frame, 9);
    frame[9] = ((computed_checksum & 0xFF00)>>8);
    frame[10] = ((computed_checksum & 0x00FF)>>0);

    ESP_LOGV(TAG, "MESSAGE REQUEST TO SEND>>: %s",jk_hex_dump(frame, 11).c_str());
    // ESP acting as master: count the polls of an available node that got no frame since its
    // previous poll. Only polls count: a write is answered by a short frame, which does not
    // update last_message_received, and the scan targets nodes already unavailable.
    if (this->act_as_master && address <= 15 && this->rs485_network_node[address].available) {
      auto &node = this->rs485_network_node[address];
      if (node.last_poll_sent != 0 && (int32_t) (node.last_message_received - node.last_poll_sent) < 0) {
        node.missed_requests++;
        if (node.missed_requests >= MAX_MISSED_REQUESTS) {
          ESP_LOGW(TAG, "No answer from address 0x%02X to %u consecutive requests, set as unavailable", address,
                   (unsigned) node.missed_requests);
          node.missed_requests = 0;
          this->set_node_availability(address, 0);
        }
      }
      node.last_poll_sent = millis();
    }

    this->send_frame_(frame, sizeof(frame), address);
}


bool JkRS485Sniffer::decide_next_frame_type(uint8_t node, uint32_t now) {
  auto &n = this->rs485_network_node[node];
  if (now - n.last_device_info_request_received_OK > TIME_BETWEEN_DEVICE_INFO_REQUESTS_MILLISECONDS || n.last_device_info_request_received_OK == 0) {
    this->pooling_index.frame_type = 3;  //DEVICE INFO
    return true;
  }
  if (now - n.last_device_settings_request_received_OK > TIME_BETWEEN_DEVICE_SETTINGS_REQUESTS_MILLISECONDS || n.last_device_settings_request_received_OK == 0) {
    this->pooling_index.frame_type = 1;  //DEVICE SETTINGS
    return true;
  }
  if (now - n.last_cell_info_request_received_OK > TIME_BETWEEN_CELL_INFO_REQUESTS_MILLISECONDS || n.last_cell_info_request_received_OK == 0) {
    this->pooling_index.frame_type = 2;  //CELL INFO
    return true;
  }
  return false;
}

bool JkRS485Sniffer::calculate_next_pooling(void){
  //NORMAL POOLING MODE: SAME NODE
  bool found=false;

  const uint32_t now=millis();

  //PENDING INFO FROM ACTUAL ADDRESS NODE?
  if (this->rs485_network_node[this->pooling_index.node_address].available && (now-this->rs485_network_node[this->pooling_index.node_address].last_request_sent)>TIME_BETWEEN_CONSECUTIVE_REQUEST_SENDINGS_TO_SAME_SLAVE){
    found = this->decide_next_frame_type(this->pooling_index.node_address, now);
  }


  if (found==false){
    //try other address
    uint8_t found_index=0;
    for (uint8_t j = this->pooling_index.node_address+1; j < 16; ++j) {
      if (rs485_network_node[j].available && (now-this->rs485_network_node[j].last_request_sent)>TIME_BETWEEN_CONSECUTIVE_REQUEST_SENDINGS_TO_SAME_SLAVE) {
        found = this->decide_next_frame_type(j, now);
      }
      if (found==true){
        found_index=j;
        break;
      }
    }


    if (found==false){
      for (uint8_t j = 1; j <= this->pooling_index.node_address; ++j) {
        if (rs485_network_node[j].available && (now-this->rs485_network_node[j].last_request_sent)>TIME_BETWEEN_CONSECUTIVE_REQUEST_SENDINGS_TO_SAME_SLAVE) {
          found = this->decide_next_frame_type(j, now);
        }
        if (found==true){
          found_index=j;
          break;
        }
      }
    }


    if (found==true){
      this->pooling_index.node_address=found_index;
    } else {

    }
  }

  if (found==true){
    const uint32_t now=millis();
    ESP_LOGD(TAG, "POOLING NEXT AVAILABLE... [address:0x%02X] @ %d [%lu,%lu,%lu]",this->pooling_index.node_address,this->pooling_index.frame_type,
                                                          (unsigned long) (now-this->rs485_network_node[this->pooling_index.node_address].last_device_settings_request_received_OK),
                                                          (unsigned long) (now-this->rs485_network_node[this->pooling_index.node_address].last_cell_info_request_received_OK),
                                                          (unsigned long) (now-this->rs485_network_node[this->pooling_index.node_address].last_device_info_request_received_OK));
  } else {

  } 

  return(found);
}

int JkRS485Sniffer::found_next_node_to_discover(void){
  int found_index=-1;
  for (uint8_t j = this->pooling_index.scan_address+1; j < 16; ++j) {
      if (!rs485_network_node[j].available) {
          found_index=j;
          break;
      }
  }
  if (found_index==-1){
    for (uint8_t j = 1; j <= this->pooling_index.scan_address; ++j) {
        if (!rs485_network_node[j].available) {
            found_index=j;
            break;
        }
    }
  }
  return(found_index);
}
            


void JkRS485Sniffer::loop() {
  uint32_t now = millis();
  this->expire_unverified_writes_();

  const size_t pending = this->available();
  if (pending > 0 || this->rx_pending_) {
    if (pending > 0) {
      ESP_LOGV(TAG, "SILENCE: %u ms", (unsigned) (now - this->last_jk_rs485_network_activity_));
      // What does not fit stays in the UART buffer until the next loop. There is always room:
      // the parser never leaves a complete frame, nor more than one partial one, behind.
      const size_t count = std::min(pending, RX_BUFFER_MAX_SIZE - this->rx_buffer_.size());
      const size_t previous_size = this->rx_buffer_.size();
      this->rx_buffer_.resize(previous_size + count);
      if (!this->read_array(this->rx_buffer_.data() + previous_size, count)) {
        this->rx_buffer_.resize(previous_size);
      }
      now = millis();
      this->last_jk_rs485_network_activity_ = now;
    }

    // Every result but RX_NEED_MORE / RX_NO_DATA has consumed bytes, so this always ends.
    // Decoding a response publishes many entities: only one per loop, the rest wait for the next.
    uint8_t result;
    do {
      result = this->manage_rx_buffer_();
      ESP_LOGV(TAG, "RX buffer: %s, %u bytes left", rx_result_to_string(result), (unsigned) this->rx_buffer_.size());
    } while (result != RX_NEED_MORE && result != RX_NO_DATA && result != RX_PARSED_RESPONSE);
    this->rx_pending_ = result == RX_PARSED_RESPONSE && !this->rx_buffer_.empty();

  } else {
    //NO RX DATA
    if ((now-this->last_jk_rs485_network_activity_)>MIN_SILENCE_NEEDED_BEFORE_SPEAKING_MILLISECONDS){
      // The bus is idle, so whatever is left is a truncated frame that will never be completed.
      // Drop it instead of letting it corrupt the next one.
      if (!this->rx_buffer_.empty()) {
        this->discard_rx_(this->rx_buffer_.size());
        this->rx_truncated_++;
        ESP_LOGD(TAG, "Truncated frame dropped after a silence (%u so far)", (unsigned) this->rx_truncated_);
      }

      //CAN TX REQUEST IF NEEDED

      // Pending writes go before any poll, one frame per silence. When the ESP is the master
      // they also wait for the answer window of its own last request, like the polls do.
      if (!this->act_as_master ||
          now-last_message_received_acting_as_master>SILENCE_BEFORE_REUSING_NETWORK_ACTING_AS_MASTER) {
        if (this->send_next_write_()) {
          this->last_message_received_acting_as_master=now;
          return;
        }
      }

      if (now-last_master_activity>SILENCE_BEFORE_ACTING_AS_MASTER){
        if (this->act_as_master==false){
          //NO MASTER HAS BEEN DETECTED IN THE NETWORK --> ESP WILL ACT AS MASTER
          this->act_as_master=true;
          this->set_node_availability(0,0);
          ESP_LOGI(TAG, "NO JK MASTER DETECTED IN THE NETWORK. ESP WILL ACT AS MASTER");
        }
      }
      
      if (this->act_as_master) {
        if (now-last_message_received_acting_as_master>SILENCE_BEFORE_REUSING_NETWORK_ACTING_AS_MASTER){
          this->last_message_received_acting_as_master=now;      
          
          bool scan_sent=false;
          //SCAN NEXT UNAVAILABLE NODE
          if (now-this->last_network_scan>TIME_BETWEEN_NETWORK_SCAN_MILLISECONDS){
            int found_index=-1;
            found_index=this->found_next_node_to_discover();

            if (found_index==-1){
              //all nodes are available now
              ESP_LOGD(TAG, "SCANNING TO DISCOVER...ALL NODES ARE AVAILABLE");
            } else {
              ESP_LOGD(TAG, "SCANNING TO DISCOVER...0x%02X [%s]",found_index,this->nodes_available_to_string().c_str());
              this->pooling_index.scan_address=found_index;
              this->send_request_to_slave(found_index,2);

              this->last_network_scan=now;
              scan_sent=true;
            }
          }
          
          if (scan_sent==false){
            if (this->nodes_available_number>0 && now-this->last_jk_rs485_pooling_trial_>TIME_BEFORE_NEXT_POOLING_MILLISECONDS){
              this->last_jk_rs485_pooling_trial_=now;
              //NORMAL POOLING LOOP AS MASTER
              if (this->calculate_next_pooling()==true){
                //ESP_LOGI(TAG, "CALCULATED NEXT POOLING...0x%02X @ %d",this->pooling_index.node_address,this->pooling_index.frame_type);
                this->send_request_to_slave(this->pooling_index.node_address,this->pooling_index.frame_type);

              }
            }
          }
        }

      } else {
        //SPEAK WHEN A MASTER IS IN THE NETWORK
        // The real master never asks for the device info frame, so request it from each slave
        // that has never sent it, then once an hour. The master itself (0x00) does not answer
        // this request, and the search rotates so that a silent slave cannot block the others.
        for (uint8_t i = 0; i < 15; i++) {
          const uint8_t cont = 1 + (this->device_info_index_ + i) % 15;
          const auto &node = this->rs485_network_node[cont];
          if (!node.available || now - node.last_request_sent < TIME_BETWEEN_CONSECUTIVE_REQUEST_SENDINGS_TO_SAME_SLAVE)
            continue;
          if (node.last_device_info_request_received_OK == 0 ||
              now - node.last_device_info_request_received_OK > TIME_BETWEEN_DEVICE_INFO_REQUESTS_REAL_MASTER_MILLISECONDS) {
            this->send_request_to_slave(cont, 3);
            this->device_info_index_ = cont;
            break;
          }
        }

        //decide if node is available (if none info recieved during a time from that address)
        for (uint8_t cont=0;cont<16;cont++){
          if (now-this->rs485_network_node[cont].last_message_received>NO_MESSAGE_RECEIVED_TIME_SET_AS_UNAVAILABLE_MILLISECONDS){
            this->set_node_availability(cont,0);
          }
        }
      
      }
    }
  }
}

//void JkRS485Sniffer::send_rs485_message(uint8_t message[])
//}




std::string JkRS485Sniffer::nodes_available_to_string() {
    std::string bufferHex;
    bufferHex.reserve(17);
    uint8_t number_of_nodes_available=0;
    for (uint8_t cont = 0; cont < 16; cont++) {
        // Volcar el contenido del buffer en el string en formato hexadecimal
        if (this->rs485_network_node[cont].available) {
            bufferHex.push_back('1');
            number_of_nodes_available++;
        } else {
            bufferHex.push_back('0');
        }
    }
    
    this->nodes_available_number=number_of_nodes_available;
    return bufferHex;
}



void JkRS485Sniffer::set_node_availability(uint8_t address,bool value){
  // rs485_network_node[] only has 16 slots - see handle_bms2sniffer_event().
  // All current call sites already pass a bounds-checked address; this guard
  // is defense-in-depth so this function stays safe on its own, since it's
  // the single place that writes rs485_network_node[address].available.
  if (address > 15) {
    ESP_LOGE(TAG, "address 0x%02X out of range (max 15), ignoring", address);
    return;
  }

  if (this->rs485_network_node[address].available==value){
    //no changes
  } else {
    uint8_t previous_value=this->rs485_network_node[address].available;
    this->rs485_network_node[address].available=value;

    std::string previous=this->nodes_available;
    this->nodes_available=this->nodes_available_to_string();
    ESP_LOGI(TAG, "NODES AVAILABLE CHANGED: address 0x%02X (%d->%d) [%s] --> [%s]",address,previous_value,value,previous.c_str(),this->nodes_available.c_str());
  }
}




void JkRS485Sniffer::printBuffer(uint16_t max_length){
  std::string bufferHex;

  bufferHex="";
  // Volcar el contenido del buffer en el string en formato hexadecimal
  for (auto byte : this->rx_buffer_) {
      char hexByte[3];
      sprintf(hexByte, "%02X", byte);
      bufferHex += hexByte;
      if (max_length>0 and 2*max_length<=bufferHex.length()){
        break;
      }
  }  
  ESP_LOGI("BUFFER", "(%d): %s",this->rx_buffer_.size(), bufferHex.c_str());
}

void JkRS485Sniffer::detected_master_activity_now(void){
  const uint32_t now = millis();

  if (this->act_as_master){
    this->act_as_master=false;
    ESP_LOGI(TAG, "JK MASTER DETECTED IN THE NETWORK");
  }
  this->last_master_activity=now;
}



// Removes bytes that belong to no valid frame
void JkRS485Sniffer::discard_rx_(size_t count) {
  this->rx_discarded_bytes_ += count;
  this->consume_rx_(count);
}

void JkRS485Sniffer::consume_rx_(size_t count) {
  count = std::min(count, this->rx_buffer_.size());
  this->rx_buffer_.erase(this->rx_buffer_.begin(), this->rx_buffer_.begin() + count);
}

// Takes one step on rx_buffer_. The bus carries three kinds of frames:
//   short     8 bytes, CRC16 on the first 6: answer of a BMS to a write or to a poll
//   request  11 bytes, CRC16 on the first 9: poll or write sent by the real master
//   response 308 bytes, 55 AA EB 90 preamble and 8-bit sum: data sent by a BMS
// The first two have no preamble, so they are searched at every offset ahead of the first
// preamble. Bytes that cannot start a frame are dropped at once: noise or the remains of a
// damaged frame never hide the valid frames that follow.
uint8_t JkRS485Sniffer::manage_rx_buffer_(void) {
  if (this->rx_buffer_.empty()) {
    return RX_NO_DATA;
  }

  const uint8_t *raw = this->rx_buffer_.data();
  const size_t size = this->rx_buffer_.size();
  const size_t preamble_index = std::distance(
      this->rx_buffer_.begin(), std::search(this->rx_buffer_.begin(), this->rx_buffer_.end(),
                                            pattern_response_header.begin(), pattern_response_header.end()));
  const bool preamble_found = preamble_index < size;

  auto crc_ok = [raw](size_t at, size_t length) {
    return crc16_c(raw + at, length - 2) == ((uint16_t(raw[at + length - 2]) << 8) | raw[at + length - 1]);
  };

  for (size_t i = 0; i + JKPB_RS485_MASTER_SHORT_REQUEST_SIZE <= preamble_index; i++) {
    // Away from the start of the buffer, also require a plausible address and function: it
    // makes a chance match of the CRC inside damaged data very unlikely.
    if (i > 0 && (raw[i] > 0x0F || raw[i + 1] != 0x10)) {
      continue;
    }
    const uint8_t address = raw[i];
    if (crc_ok(i, JKPB_RS485_MASTER_SHORT_REQUEST_SIZE)) {
      ESP_LOGD(TAG, "Short answer for address 0x%02X received", address);
      this->discard_rx_(i);
      this->consume_rx_(JKPB_RS485_MASTER_SHORT_REQUEST_SIZE);
      return RX_PARSED_SHORT;
    }
    if (i + JKPB_RS485_MASTER_REQUEST_SIZE <= preamble_index && crc_ok(i, JKPB_RS485_MASTER_REQUEST_SIZE)) {
      ESP_LOGD(TAG, "REAL master is speaking to address 0x%02X (request)", address);
      this->discard_rx_(i);
      this->consume_rx_(JKPB_RS485_MASTER_REQUEST_SIZE);
      this->rs485_network_node[0].last_message_received = millis();
      this->detected_master_activity_now();
      this->set_node_availability(0, 1);
      return RX_PARSED_REQUEST;
    }
  }

  if (!preamble_found) {
    // Only the last bytes can still be the start of a frame (or of a preamble)
    const size_t keep = JKPB_RS485_MASTER_REQUEST_SIZE - 1;
    if (size <= keep) {
      return RX_NEED_MORE;
    }
    this->discard_rx_(size - keep);
    return RX_RESYNC;
  }
  if (preamble_index > 0) {
    this->discard_rx_(preamble_index);
    this->rx_preamble_drop_++;
    return RX_RESYNC;
  }

  // A second preamble inside the frame means that it was cut and the next one follows. The
  // 8-bit sum alone would accept 1 in 256 of these joined frames and lose the good one.
  const auto frame_end = this->rx_buffer_.begin() + std::min<size_t>(size, JKPB_RS485_RESPONSE_SIZE);
  const auto next_preamble = std::search(this->rx_buffer_.begin() + pattern_response_header.size(), frame_end,
                                         pattern_response_header.begin(), pattern_response_header.end());
  if (next_preamble != frame_end) {
    // Only the preamble is dropped: a request may sit between the two
    this->discard_rx_(pattern_response_header.size());
    this->rx_truncated_++;
    return RX_RESYNC;
  }
  if (size < JKPB_RS485_RESPONSE_SIZE) {
    return RX_NEED_MORE;
  }

  const uint8_t computed_checksum = chksum(raw, JKPB_RS485_NUMBER_OF_ELEMENTS_TO_COMPUTE_CHECKSUM);
  const uint8_t remote_checksum = raw[JKPB_RS485_CHECKSUM_INDEX];
  if (computed_checksum != remote_checksum) {
    this->rx_response_checksum_fail_++;
    ESP_LOGW(TAG, "CHECKSUM failed! 0x%02X != 0x%02X (resp_fail=%u)", computed_checksum, remote_checksum,
             (unsigned) this->rx_response_checksum_fail_);
    // Drop the preamble only: if the frame was truncated, valid ones may follow in the buffer
    this->discard_rx_(pattern_response_header.size());
    return RX_CHECKSUM_FAIL;
  }

  const uint8_t frame_type = raw[JKPB_RS485_FRAME_TYPE_ADDRESS];
  const uint8_t address = frame_type == 1 ? raw[JKPB_RS485_FRAME_TYPE_ADDRESS_FOR_FRAME_TYPE_x01 + 6]
                                          : raw[JKPB_RS485_ADDRESS_OF_RS485_ADDRESS];
  // The address is a raw byte from the wire and rs485_network_node[] only has 16 slots. An
  // impossible one means damaged data that got past the sum: look for a valid frame inside.
  if (address > 15) {
    ESP_LOGW(TAG, "Response with invalid address 0x%02X ignored", address);
    this->discard_rx_(pattern_response_header.size());
    return RX_CHECKSUM_FAIL;
  }

  const std::vector<uint8_t> data(this->rx_buffer_.begin(), this->rx_buffer_.begin() + JKPB_RS485_RESPONSE_SIZE);
  this->consume_rx_(JKPB_RS485_RESPONSE_SIZE);

  const uint32_t now = millis();
  this->rx_frames_ok_++;
  this->rs485_network_node[address].last_message_received = now;
  this->rs485_network_node[address].missed_requests = 0;
  if (address == 0) {
    this->last_master_activity = now;
  } else {
    this->set_node_availability(address, 1);
  }

  ESP_LOGD(TAG, "Response from address 0x%02X (type 0x%02X)", address, frame_type);
  ESP_LOGVV(TAG, "  %s", jk_hex_dump(data.data(), data.size()).c_str());
  this->verify_writes_(address, frame_type, data);
  if (this->devices_.empty()) {
    ESP_LOGW(TAG, "Response from address 0x%02X but no jk_rs485_bms is configured", address);
  }
  for (auto *device : this->devices_) {
    device->on_jk_rs485_sniffer_data(address, frame_type, data, this->nodes_available);
  }
  return RX_PARSED_RESPONSE;
}


void JkRS485Sniffer::dump_config() {
  ESP_LOGCONFIG(TAG, "JkRS485Sniffer:");
  ESP_LOGCONFIG(TAG, "  RX timeout: %d ms", this->rx_timeout_);
  ESP_LOGCONFIG(TAG, "  RX frames OK: %u, checksum failures: %u", (unsigned) this->rx_frames_ok_,
                (unsigned) this->rx_response_checksum_fail_);
  ESP_LOGCONFIG(TAG, "  RX resyncs: %u, truncated: %u, discarded bytes: %u", (unsigned) this->rx_preamble_drop_,
                (unsigned) this->rx_truncated_, (unsigned) this->rx_discarded_bytes_);
  ESP_LOGCONFIG(TAG, "  Writes verified: %u, sent again: %u, failed: %u", (unsigned) this->writes_verified_,
                (unsigned) this->writes_retried_, (unsigned) this->writes_failed_);
}
float JkRS485Sniffer::get_setup_priority() const {
  // After UART bus
  return setup_priority::BUS - 1.0f;
}

}  // namespace jk_rs485_sniffer
}  // namespace esphome
