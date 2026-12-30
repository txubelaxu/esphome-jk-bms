#pragma once
#include "esphome/core/defines.h"
#ifdef USE_ESP32
#include <atomic>
#include <string>
#include <vector>
#include "esphome/components/web_server_base/web_server_base.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "../jk_rs485_sniffer/jk_rs485_sniffer.h"

namespace esphome {
namespace jk_rs485_web {

// Read only page with all the BMSs. The web server runs in a task of its own, so the requests never
// touch the BMSs: they get a copy that the main loop prepares, only while somebody is looking.
class JkRS485Web : public Component, public AsyncWebHandler {
 public:
  JkRS485Web(web_server_base::WebServerBase *base, jk_rs485_sniffer::JkRS485Sniffer *parent)
      : base_(base), parent_(parent) {}
  void set_page(const uint8_t *page, size_t size) {
    this->page_ = page;
    this->page_size_ = size;
  }
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::WIFI - 1.0f; }

  bool canHandle(AsyncWebServerRequest *request) const override;
  void handleRequest(AsyncWebServerRequest *request) override;
  bool isRequestHandlerTrivial() const override { return true; }

 protected:
  void send_live_(AsyncWebServerRequest *request);
  void send_incident_(AsyncWebServerRequest *request);

  web_server_base::WebServerBase *base_;
  jk_rs485_sniffer::JkRS485Sniffer *parent_;
  const uint8_t *page_{nullptr};
  size_t page_size_{0};

  std::atomic<uint32_t> last_request_{0};
  std::atomic<bool> requested_{false};
  uint32_t last_copy_{0};
  // Shared with the task of the web server, always with the mutex
  Mutex mutex_;
  std::string live_{"{\"bms\":[]}"};
  uint32_t live_time_{0};
  uint32_t wanted_{0};  // address << 24 | number of the incident asked for, 0: none
  uint32_t loaded_{0};  // the one in incident_
  std::vector<uint8_t> incident_;
};

}  // namespace jk_rs485_web
}  // namespace esphome
#endif
