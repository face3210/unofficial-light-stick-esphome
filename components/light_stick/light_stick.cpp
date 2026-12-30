// SPDX-License-Identifier: MIT
#include "light_stick.h"

#include <algorithm>
#include <cinttypes>
#include <cstdlib>
#include <utility>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::light_stick {

static const char *const TAG = "light_stick";

static constexpr size_t MAX_PENDING = 8;
static constexpr uint32_t MAX_GAP_US = 500000;
// Entities publish their restored values during boot. Nothing is sent for them,
// and other commands wait until this is over.
static constexpr uint32_t BOOT_DELAY_MS = 3000;
// Folds quick changes, such as light transitions, into one transmission.
static constexpr uint32_t UPDATE_DELAY_MS = 80;
// A followed color that has not changed for this long gets a full command.
static constexpr uint32_t SETTLE_MS = 1000;
// A followed color is sent three times, in case a stick misses one. That takes
// about 0.7 s with the listening after it, so colors that change faster than
// this are sent once.
static constexpr uint32_t FAST_CHANGE_MS = 800;
// How long the LED shows a test pulse.
static constexpr uint32_t PULSE_MS = 400;
// Added to the length of a transmission before the radio receives again.
static constexpr uint32_t END_MARGIN_MS = 10;
#ifdef USE_LIGHT_STICK_CC1101
// The radio receives whenever it does not send. Two controllers on the channel
// would garble each other, so this one waits until the channel has been clear
// for a while.
static constexpr uint32_t CHANNEL_CLEAR_MS = 10 * 60 * 1000;
// Shortest time to listen between two transmissions, about two long frames.
static constexpr uint32_t LISTEN_MS = 300;
static constexpr float RX_SYMBOL_RATE = 4000.0f;
// In async mode the chip samples the data pin at 8x this rate, so it sets the
// timing resolution of the transmitted pulses (6 us here).
static constexpr float TX_SYMBOL_RATE = 20000.0f;
#else
static constexpr uint32_t LISTEN_MS = 0;
#endif

void LightStickHub::setup() {
#ifdef USE_LIGHT_STICK_CC1101
  if (this->radio_ != nullptr) {
    this->radio_->register_listener(this);
    this->radio_->set_sync1(SYNC_WORD >> 8);
    this->radio_->set_sync0(SYNC_WORD & 0xFF);
    this->radio_->set_packet_length(FRAME_START_SIZE);
    // The radio defers its own pin setup, so this has to come later.
    this->defer([this]() { this->start_rx_(); });
  }
#endif
  this->set_timeout("boot", BOOT_DELAY_MS, [this]() {
    this->ready_ = true;
    this->send_next_();
  });
}

void LightStickHub::start_tx_() {
#ifdef USE_LIGHT_STICK_CC1101
  if (this->radio_ == nullptr)
    return;
  this->radio_->set_idle();
  this->radio_->set_packet_mode(false);
  this->radio_->set_symbol_rate(TX_SYMBOL_RATE);
  this->radio_->begin_tx();
#endif
}

void LightStickHub::start_rx_() {
#ifdef USE_LIGHT_STICK_CC1101
  if (this->radio_ == nullptr)
    return;
  this->radio_->set_idle();
  this->radio_->set_symbol_rate(RX_SYMBOL_RATE);
  this->radio_->set_packet_mode(true);
  this->radio_->begin_rx();
#endif
}

#ifdef USE_LIGHT_STICK_CC1101
void LightStickHub::on_packet(const std::vector<uint8_t> &packet, float freq_offset, float rssi, uint8_t lqi) {
  if (!is_frame_start(packet))
    return;
  if (!this->channel_busy_)
    ESP_LOGW(TAG, "Channel busy (%.0f dBm)", rssi);
  this->channel_busy_ = true;
  this->pending_.clear();
  this->update_waiting_ = false;
  // The state of the sticks is unknown now.
  this->builder_.forget();
  this->set_timeout("channel", CHANNEL_CLEAR_MS, [this]() {
    this->channel_busy_ = false;
    ESP_LOGI(TAG, "Channel clear");
  });
}
#endif

void LightStickHub::set_led_enabled(bool enabled) {
  if (enabled == this->led_enabled_)
    return;
  this->led_enabled_ = enabled;
  this->cancel_timeout("led");
  this->show_state_();
}

void LightStickHub::show_(bool on, uint8_t red, uint8_t green, uint8_t blue) {
  if (this->led_ == nullptr)
    return;
  on = on && this->led_enabled_;
  auto call = this->led_->make_call();
  call.set_state(on);
  if (on) {
    const float top = std::max({red, green, blue, uint8_t{1}});
    call.set_rgb(red / top, green / top, blue / top);
    call.set_color_brightness(top / 255.0f);
  }
  call.set_transition_length(0);
  call.set_save(false);
  call.perform();
}

void LightStickHub::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Light Stick:\n"
                "  Checksum seed: 0x%02X\n"
                "  Bit time: %" PRIu32 " us\n"
                "  Repeats: %u",
                this->checksum_seed_, this->bit_time_, this->repeats_);
}

void LightStickHub::set_protocol(size_t protocol) {
  if (protocol > static_cast<size_t>(Protocol::RGB))
    return;
  this->stop_following_();
  this->request_.protocol = static_cast<Protocol>(protocol);
  this->schedule_update_();
}

void LightStickHub::set_effect(size_t effect) {
  if (effect > static_cast<size_t>(Effect::FADE_OUT))
    return;
  this->stop_following_();
  this->request_.effect = static_cast<Effect>(effect);
  this->schedule_update_();
}

void LightStickHub::set_color(float red, float green, float blue) {
  this->stop_following_();
  this->set_request_color_(red, green, blue);
}

void LightStickHub::follow_color(float red, float green, float blue) {
  this->following_ = true;
  const uint32_t now = millis();
  this->request_.quick = now - this->last_follow_ < FAST_CHANGE_MS ? 1 : 3;
  this->last_follow_ = now;
  this->set_request_color_(red, green, blue);
  this->set_timeout("settle", SETTLE_MS, [this]() {
    this->request_.quick = 0;
    this->schedule_update_();
  });
}

void LightStickHub::set_request_color_(float red, float green, float blue) {
  this->request_.red = red;
  this->request_.green = green;
  this->request_.blue = blue;
  this->schedule_update_();
}

void LightStickHub::stop_following_() {
  this->following_ = false;
  this->request_.quick = 0;
  this->cancel_timeout("settle");
}

void LightStickHub::resend() {
  this->stop_following_();
  this->builder_.forget();
  this->schedule_update_();
}

bool LightStickHub::test_pulse() { return this->queue_({{{0xA6, 0x07}}, this->repeats_, 20000, true}); }

bool LightStickHub::unlock_buttons() {
  return this->queue_({{{0xDA, 0xFF, 0xFF, 0xFF, 0x01, 0x00}}, this->repeats_, 20000, true});
}

bool LightStickHub::send_frames(const std::string &text, bool add_checksum, int repeats, int gap_ms) {
  Transmission transmission;
  if (!parse_frames(text, transmission.frames)) {
    ESP_LOGW(TAG, "Not sent, cannot parse frames: '%s'", text.c_str());
    return false;
  }
  transmission.repeats = std::max(repeats, 1);
  transmission.gap_us = std::clamp<int>(gap_ms, 0, MAX_GAP_US / 1000) * 1000;
  transmission.add_checksum = add_checksum;
  // The state of the sticks is unknown after a hand-made frame.
  this->builder_.forget();
  return this->queue_(std::move(transmission));
}

void LightStickHub::schedule_update_() {
  if (!this->ready_ || this->update_scheduled_)
    return;
  this->update_scheduled_ = true;
  this->set_timeout("update", UPDATE_DELAY_MS, [this]() {
    this->update_scheduled_ = false;
    if (this->channel_busy_) {
      ESP_LOGW(TAG, "Not sent, channel busy");
      return;
    }
    // Built when the radio is free, so that it holds the newest state.
    this->update_waiting_ = true;
    if (!this->sending_)
      this->send_next_();
  });
}

bool LightStickHub::queue_(Transmission transmission) {
  if (this->channel_busy_) {
    ESP_LOGW(TAG, "Not sent, channel busy");
    return false;
  }
  if (this->pending_.size() >= MAX_PENDING) {
    ESP_LOGW(TAG, "Not sent, too many transmissions are waiting");
    return false;
  }
  this->pending_.push_back(std::move(transmission));
  if (this->ready_ && !this->sending_)
    this->send_next_();
  return true;
}

void LightStickHub::send_next_() {
  if (this->pending_.empty()) {
    if (!this->update_waiting_)
      return;
    this->update_waiting_ = false;
    LightRequest request = this->request_;
    request.repeats = this->repeats_;
    // A fade would go dark on every new color.
    if (this->following_ && request.effect >= Effect::FADE_IN)
      request.effect = Effect::SOLID;
    this->pending_ = this->builder_.build(request);
  }
  Transmission transmission = std::move(this->pending_.front());
  this->pending_.erase(this->pending_.begin());
  this->shown_.apply(transmission.frames);
  this->cancel_timeout("led");
  if (this->shown_.pulse) {
    this->show_(true, 0x00, 0xFF, 0x00);
    this->set_timeout("led", PULSE_MS, [this]() { this->show_state_(); });
  } else {
    this->show_state_();
  }
  if (transmission.add_checksum) {
    for (Frame &frame : transmission.frames)
      frame.push_back(checksum(frame, this->checksum_seed_));
  }
  const uint32_t repeats = std::clamp<uint32_t>(transmission.repeats, 1, 10);

  auto call = this->transmitter_->transmit();
  auto *data = call.get_data();
  data->reset();
  const uint32_t wait = encode_frames(transmission.frames, this->bit_time_, transmission.gap_us, *data);
  uint32_t length_us = wait;
  for (int32_t pulse : data->get_data())
    length_us += std::abs(pulse);
  call.set_send_times(repeats);
  call.set_send_wait(wait);

  this->sending_ = true;
  this->start_tx_();
  call.perform();

  const std::string text = format_frames(transmission.frames);
  ESP_LOGI(TAG, "TX %s(x%" PRIu32 ", bit %" PRIu32 " us, seed 0x%02X)", text.c_str(), repeats, this->bit_time_,
           this->checksum_seed_);
#ifdef USE_TEXT_SENSOR
  if (this->last_frames_sensor_ != nullptr)
    this->last_frames_sensor_->publish_state(text);
#endif

  // perform() returns while the pulses are still going out.
  this->set_timeout("sent", length_us / 1000 * repeats + END_MARGIN_MS, [this]() {
    this->start_rx_();
    this->set_timeout("listened", LISTEN_MS, [this]() {
      this->sending_ = false;
      this->send_next_();
    });
  });
}

light::LightTraits LightStickLight::get_traits() {
  auto traits = light::LightTraits();
  traits.set_supported_color_modes({light::ColorMode::RGB});
  return traits;
}

void LightStickLight::write_state(light::LightState *state) {
  float red, green, blue;
  state->current_values_as_rgb(&red, &green, &blue);
  this->hub_->set_color(red, green, blue);
}

}  // namespace esphome::light_stick
