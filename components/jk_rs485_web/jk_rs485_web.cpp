#include "jk_rs485_web.h"
#ifdef USE_ESP32
#include <cstdlib>
#include "panel_json.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome {
namespace jk_rs485_web {

static const char *const TAG = "jk_rs485_web";
static const uint32_t COPY_MS = 500;
static const uint32_t NOBODY_LOOKING_MS = 10000;

void JkRS485Web::setup() {
  this->base_->init();
  this->base_->add_handler(this);
}

void JkRS485Web::dump_config() {
  ESP_LOGCONFIG(TAG, "Panel of the BMSs: port %u, /jk, %u bytes", (unsigned) this->base_->get_port(),
                (unsigned) this->page_size_);
}

void JkRS485Web::loop() {
  if (!this->requested_)
    return;
  const uint32_t now = millis();
  if ((int32_t) (now - this->last_request_) > (int32_t) NOBODY_LOOKING_MS) {
    this->requested_ = false;
    // (the other task may write last_request_ meanwhile, so the difference has a sign)
    LockGuard lock(this->mutex_);
    std::vector<uint8_t>().swap(this->incident_);
    this->loaded_ = 0;
    return;
  }

  uint32_t wanted;
  {
    LockGuard lock(this->mutex_);
    wanted = this->wanted_;
    this->wanted_ = 0;
  }
  if (wanted != 0) {
    std::vector<uint8_t> raw;
    for (auto *device : this->parent_->get_devices()) {
      if (device->get_address() == wanted >> 24)
        device->load_incident(wanted & 0xFFFFFF, &raw);
    }
    LockGuard lock(this->mutex_);
    this->incident_ = std::move(raw);  // empty: not kept any more
    this->loaded_ = wanted;
  }

  if (now - this->last_copy_ < COPY_MS)
    return;
  this->last_copy_ = now;
  std::string json = "{\"bms\":[";
  json.reserve(400 * this->parent_->get_devices().size() + 16);
  for (auto *device : this->parent_->get_devices()) {
    jk_rs485_sniffer::BmsSnapshot bms;
    if (device->get_snapshot(&bms))
      append_bms(json, bms);
  }
  json += "]}";
  LockGuard lock(this->mutex_);
  this->live_.swap(json);
  this->live_time_ = now;
}

bool JkRS485Web::canHandle(AsyncWebServerRequest *request) const {
  if (request->method() != HTTP_GET)
    return false;
  char buffer[AsyncWebServerRequest::URL_BUF_SIZE];
  const StringRef url = request->url_to(buffer);
#ifndef USE_WEBSERVER
  if (url == "/")
    return true;
#endif
  return url == "/jk" || url == "/jk/live" || url == "/jk/incident";
}

void JkRS485Web::handleRequest(AsyncWebServerRequest *request) {
  char buffer[AsyncWebServerRequest::URL_BUF_SIZE];
  const StringRef url = request->url_to(buffer);
  if (url == "/jk/live") {
    this->send_live_(request);
  } else if (url == "/jk/incident") {
    this->send_incident_(request);
  } else {
    auto *response = request->beginResponse(200, "text/html", this->page_, this->page_size_);
    response->addHeader("Content-Encoding", "gzip");
    response->addHeader("Cache-Control", "no-cache");
    request->send(response);
  }
}

void JkRS485Web::send_live_(AsyncWebServerRequest *request) {
  this->last_request_ = millis();
  this->requested_ = true;
  std::string json;
  {
    LockGuard lock(this->mutex_);
    // Nobody was looking: the copy is old, the next one comes in a moment
    if (this->live_time_ != 0 && millis() - this->live_time_ < 5000)
      json = this->live_;
  }
  if (json.empty()) {
    request->send(204);
    return;
  }
  request->send(request->beginResponse(200, "application/json", json));
}

// 204 (the server of ESPHome has no 202) until the main loop has read it from the flash: the page asks again
void JkRS485Web::send_incident_(AsyncWebServerRequest *request) {
  const uint32_t address = strtoul(request->arg("bms").c_str(), nullptr, 10);
  const uint32_t number = strtoul(request->arg("n").c_str(), nullptr, 10);
  if (address > 15 || number == 0 || number > 0xFFFFFF) {
    request->send(400);
    return;
  }
  const uint32_t wanted = address << 24 | number;
  this->last_request_ = millis();
  this->requested_ = true;
  std::string raw;
  {
    LockGuard lock(this->mutex_);
    if (this->loaded_ != wanted) {
      this->wanted_ = wanted;
    } else {
      raw.assign(this->incident_.begin(), this->incident_.end());
      this->loaded_ = 0;
    }
    if (this->wanted_ == wanted) {
      raw.clear();
    } else if (raw.empty()) {
      raw = "-";
    }
  }
  if (raw.empty()) {
    request->send(204);
  } else if (raw.size() == 1) {
    request->send(404);
  } else {
    request->send(request->beginResponse(200, "application/octet-stream", raw));
  }
}

}  // namespace jk_rs485_web
}  // namespace esphome
#endif
