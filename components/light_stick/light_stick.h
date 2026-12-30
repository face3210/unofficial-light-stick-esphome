// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

#include "esphome/components/light/light_output.h"
#include "esphome/components/light/light_state.h"
#include "esphome/components/remote_base/remote_base.h"
#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#ifdef USE_LIGHT_STICK_CC1101
#include "esphome/components/cc1101/cc1101.h"
#endif
#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif

#include "protocol.h"

namespace esphome::light_stick {

class LightStickHub : public Component
#ifdef USE_LIGHT_STICK_CC1101
    ,
                      public cc1101::CC1101Listener
#endif
{
 public:
  void setup() override;
  // After the radio and the transmitter, which share the data pin.
  float get_setup_priority() const override { return setup_priority::LATE; }
  void dump_config() override;

  void set_transmitter(remote_base::RemoteTransmitterBase *transmitter) { this->transmitter_ = transmitter; }
#ifdef USE_LIGHT_STICK_CC1101
  void set_radio(cc1101::CC1101Component *radio) { this->radio_ = radio; }
  void on_packet(const std::vector<uint8_t> &packet, float freq_offset, float rssi, uint8_t lqi) override;
#endif
  /// A light that shows the color being sent, such as the LED of the board.
  void set_led(light::LightState *led) { this->led_ = led; }
  void set_led_enabled(bool enabled);
#ifdef USE_TEXT_SENSOR
  void set_last_frames_sensor(text_sensor::TextSensor *sensor) { this->last_frames_sensor_ = sensor; }
#endif

  // Radio settings, used from the next transmission on.
  void set_checksum_seed(uint8_t seed) { this->checksum_seed_ = seed; }
  void set_bit_time(uint32_t bit_time) { this->bit_time_ = bit_time; }
  void set_repeats(uint8_t repeats) { this->repeats_ = repeats; }

  // These send the light state again. The numbers are those of the Protocol
  // and Effect enums.
  void set_protocol(size_t protocol);
  void set_effect(size_t effect);
  void set_color(float red, float green, float blue);
  /// For a color that keeps changing: sends short commands, always the newest
  /// color, and a full one when the color has settled.
  void follow_color(float red, float green, float blue);
  void resend();

  /// Short light green flash on every stick.
  bool test_pulse();
  /// Re-enables the stick's own button if it is locked.
  bool unlock_buttons();
  /// Sends hand-made frames, see parse_frames().
  bool send_frames(const std::string &text, bool add_checksum, int repeats, int gap_ms);

  /// True while another transmitter uses the channel. Nothing is sent then.
  bool is_channel_busy() const { return this->channel_busy_; }
  /// False for the first seconds after a start, when light changes are not sent.
  bool is_ready() const { return this->ready_; }
  uint8_t get_repeats() const { return this->repeats_; }

 protected:
  void set_request_color_(float red, float green, float blue);
  void stop_following_();
  void schedule_update_();
  bool queue_(Transmission transmission);
  void send_next_();
  void start_tx_();
  void start_rx_();
  void show_(bool on, uint8_t red, uint8_t green, uint8_t blue);
  void show_state_() { this->show_(this->shown_.on, this->shown_.red, this->shown_.green, this->shown_.blue); }

  remote_base::RemoteTransmitterBase *transmitter_{nullptr};
#ifdef USE_LIGHT_STICK_CC1101
  cc1101::CC1101Component *radio_{nullptr};
#endif
  light::LightState *led_{nullptr};
#ifdef USE_TEXT_SENSOR
  text_sensor::TextSensor *last_frames_sensor_{nullptr};
#endif
  CommandBuilder builder_;
  StickState shown_;
  std::vector<Transmission> pending_;
  LightRequest request_{0.0f, 0.0f, 0.0f, Protocol::RGB, Effect::SOLID, 6};
  uint32_t bit_time_{250};
  uint8_t checksum_seed_{0x86};
  uint8_t repeats_{6};
  bool led_enabled_{true};
  bool ready_{false};
  bool sending_{false};  // also while listening after a transmission
  bool channel_busy_{false};
  bool update_scheduled_{false};
  bool update_waiting_{false};
  bool following_{false};
  uint32_t last_follow_{0};  // when the followed color last changed
};

class LightStickLight : public light::LightOutput {
 public:
  void set_hub(LightStickHub *hub) { this->hub_ = hub; }
  light::LightTraits get_traits() override;
  void write_state(light::LightState *state) override;

 protected:
  LightStickHub *hub_{nullptr};
};

}  // namespace esphome::light_stick
