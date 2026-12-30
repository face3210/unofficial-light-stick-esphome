// SPDX-License-Identifier: MIT
#include "protocol.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace esphome::light_stick {

// Pause between frames.
static constexpr uint32_t COMMAND_GAP_US = 20000;
static constexpr uint32_t RGB_GAP_US = 850;

// Allowed among the 48 fixed symbols at the start of a received frame. Random
// noise stays within this limit about once in 50 million times.
static constexpr int MAX_SYMBOL_ERRORS = 5;

// Color byte of a 00 command that keeps the current color.
static constexpr uint8_t KEEP_COLOR = 0xAA;

// Rough values for the 16 colors of the 00 commands, for finding the nearest.
static constexpr uint8_t PALETTE[16][3] = {
    {0xFF, 0x00, 0x00},  // red
    {0x00, 0xFF, 0x00},  // green
    {0x00, 0x00, 0xFF},  // blue
    {0xFF, 0x00, 0x80},  // pink
    {0xFF, 0xFF, 0xFF},  // white
    {0xFF, 0xFF, 0x00},  // yellow
    {0x80, 0xC0, 0xFF},  // light blue
    {0x00, 0xFF, 0x90},  // light green
    {0x80, 0x00, 0xFF},  // purple
    {0xFF, 0x80, 0x00},  // orange
    {0xFF, 0x80, 0xC0},  // light pink
    {0x00, 0x80, 0xFF},  // deeper blue
    {0xFF, 0xFF, 0x80},  // light yellow
    {0x00, 0xFF, 0xE0},  // deeper green
    {0xFF, 0x80, 0x80},  // light red
    {0xD0, 0xE0, 0xFF},  // brighter white
};

// 00 command for all 16 zones.
static Frame command_frame(uint8_t state, uint8_t color) { return {0x00, 0xFF, 0xFF, 0xFF, state, color}; }

static int hex_value(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

bool parse_frames(const std::string &text, std::vector<Frame> &frames) {
  frames.clear();
  Frame current;
  int high = -1;  // first digit of an unfinished byte
  for (char c : text) {
    const int value = hex_value(c);
    if (value >= 0) {
      if (high < 0) {
        high = value;
      } else {
        current.push_back((high << 4) | value);
        high = -1;
      }
      continue;
    }
    if ((c == 'x' || c == 'X') && high == 0) {
      high = -1;  // "0x" prefix
      continue;
    }
    if (high >= 0)
      return false;
    if ((c == ',' || c == ';') && !current.empty()) {
      frames.push_back(current);
      current.clear();
    }
  }
  if (high >= 0)
    return false;
  if (!current.empty())
    frames.push_back(current);
  return !frames.empty();
}

std::string format_frames(const std::vector<Frame> &frames) {
  static constexpr size_t MAX_LENGTH = 240;
  std::string text;
  char hex[4];
  for (size_t i = 0; i < frames.size(); i++) {
    if (i > 0 && text.size() < MAX_LENGTH)
      text += "| ";
    for (uint8_t byte : frames[i]) {
      if (text.size() >= MAX_LENGTH)
        return text;
      snprintf(hex, sizeof(hex), "%02X ", byte);
      text += hex;
    }
  }
  return text;
}

bool is_frame_start(const std::vector<uint8_t> &symbols) {
  if (symbols.size() < FRAME_START_SIZE)
    return false;
  // A weak signal garbles a few symbols, or shifts them all by one or two.
  for (size_t shift = 0; shift < 3; shift++) {
    int errors = 0;
    for (size_t i = 0; i < FRAME_START_SIZE * 8; i++) {
      const size_t place = (i + shift) % 3;
      if (place != 2 && ((symbols[i / 8] >> (7 - i % 8)) & 1) != place)
        errors++;
    }
    if (errors <= MAX_SYMBOL_ERRORS)
      return true;
  }
  return false;
}

void StickState::apply(const std::vector<Frame> &frames) {
  this->pulse = false;
  for (const Frame &frame : frames) {
    if (frame.size() >= 20 && frame[0] == 0xD8) {
      // The first zone slot, rotated back. See rgb_frame_().
      const uint16_t rotated = (frame[1] << 8) | frame[2];
      const uint16_t word = (rotated >> 2) | (rotated << 14);
      this->red = ((word >> 8) & 0xF) * 0x11;
      this->green = ((word >> 4) & 0xF) * 0x11;
      this->blue = (word & 0xF) * 0x11;
      this->on = (word & 0xFFF) != 0;
    } else if (frame.size() >= 6 && frame[0] == 0x00) {
      const uint8_t state = frame[4];
      const uint8_t color = frame[5];
      if (color < 16) {
        this->red = PALETTE[color][0];
        this->green = PALETTE[color][1];
        this->blue = PALETTE[color][2];
      }
      this->on = state != 0 && state != 6;  // off and fade out
    } else if (frame.size() >= 2 && frame[0] == 0xA6 && frame[1] == 0x07) {
      this->pulse = true;
    }
  }
}

uint8_t checksum(const Frame &frame, uint8_t seed) {
  uint8_t sum = seed;
  for (uint8_t byte : frame)
    sum += byte;
  return sum;
}

void CommandBuilder::forget() {
  this->last_state_ = -1;
  this->last_word_ = -1;
}

std::vector<Transmission> CommandBuilder::build(const LightRequest &request) {
  const bool on = std::max({request.red, request.green, request.blue}) > 0.001f;
  const bool fade = on && (request.effect == Effect::FADE_IN || request.effect == Effect::FADE_OUT);
  LightRequest checked = request;
  checked.repeats = std::clamp<uint8_t>(request.repeats, 1, request.quick > 0 ? 2 * request.quick : 10);
  if (request.protocol == Protocol::RGB)
    return this->build_rgb_(checked, on, fade);
  return this->build_palette_(checked, on, fade);
}

void CommandBuilder::prepare_fade_(std::vector<Frame> &frames, const LightRequest &request, uint8_t color) {
  if (request.effect == Effect::FADE_IN) {
    // The sticks only fade in from dark.
    frames.insert(frames.end(), request.repeats, command_frame(0, color));
  } else if (this->last_state_ < 0 || this->last_state_ == 0 || this->last_state_ == 6) {
    // They ignore a second fade out, and need a color to start from.
    frames.insert(frames.end(), request.repeats, command_frame(1, color));
  }
}

std::vector<Transmission> CommandBuilder::build_palette_(const LightRequest &request, bool on, bool fade) {
  // State byte: 0 off, 1 solid, 2 to 4 flash, 5 fade in, 6 fade out.
  uint8_t state = 0;
  uint8_t color = 0;
  if (on) {
    state = static_cast<uint8_t>(request.effect) + 1;
    // Nearest palette color at full brightness; these commands have no dimming.
    const float top = std::max({request.red, request.green, request.blue});
    const float want[3] = {request.red / top * 255, request.green / top * 255, request.blue / top * 255};
    float best = 1e9f;
    for (int i = 0; i < 16; i++) {
      float distance = 0;
      for (int c = 0; c < 3; c++)
        distance += (want[c] - PALETTE[i][c]) * (want[c] - PALETTE[i][c]);
      if (distance < best) {
        best = distance;
        color = i;
      }
    }
  }
  std::vector<Transmission> all;
  if (fade) {
    std::vector<Frame> frames;
    this->prepare_fade_(frames, request, color);
    if (!frames.empty())
      all.push_back({frames, 1, COMMAND_GAP_US, true});
  }
  all.push_back({{command_frame(state, color)}, request.repeats, COMMAND_GAP_US, true});
  this->last_word_ = -1;  // a palette color replaces the D8 color
  this->last_state_ = state;
  return all;
}

std::vector<Transmission> CommandBuilder::build_rgb_(const LightRequest &request, bool on, bool fade) {
  int red = lroundf(request.red * 15);
  int green = lroundf(request.green * 15);
  int blue = lroundf(request.blue * 15);
  if (on && red + green + blue == 0) {
    // Too dim for 4 bits: use the lowest step of the strongest channel.
    if (request.red >= request.green && request.red >= request.blue) {
      red = 1;
    } else if (request.green >= request.blue) {
      green = 1;
    } else {
      blue = 1;
    }
  }
  const bool flash = on && request.effect >= Effect::SLOW_FLASH && request.effect <= Effect::FAST_FLASH;
  const int function = flash ? static_cast<int>(request.effect) : 0;
  const uint16_t word = (function << 12) | (red << 8) | (green << 4) | blue;

  std::vector<Frame> frames;
  if (!fade && request.quick > 0) {
    // One frame is enough for a stick that receives it.
    for (int i = request.quick; i > 0; i--) {
      frames.push_back(this->rgb_frame_(word, this->next_phase_));
      this->next_phase_ = this->next_phase_ == 0 ? 2 : this->next_phase_ - 1;
    }
    this->last_word_ = word;
    return {{frames, 1, RGB_GAP_US, true}};
  }
  if (!fade) {
    for (uint8_t phase : {2, 1, 0, 2, 1, 0})
      frames.push_back(this->rgb_frame_(word, phase));
    this->next_phase_ = 2;
    this->last_word_ = word;
    return {{frames, 1, RGB_GAP_US, true}};
  }

  // D8 has no fade. Set the color with D8 if the sticks do not have it yet,
  // which they show at once, then fade with a 00 command that keeps the color.
  // A fade in gets a single color frame, so the color shows only briefly.
  const bool fade_in = request.effect == Effect::FADE_IN;
  if (this->last_word_ != word) {
    for (int i = fade_in ? 1 : 2; i > 0; i--) {
      frames.push_back(this->rgb_frame_(word, this->next_phase_));
      this->next_phase_ = this->next_phase_ == 0 ? 2 : this->next_phase_ - 1;
    }
    this->last_word_ = word;
  }
  this->prepare_fade_(frames, request, KEEP_COLOR);
  std::vector<Transmission> all;
  if (!frames.empty())
    all.push_back({frames, 1, COMMAND_GAP_US, true});
  const uint8_t state = fade_in ? 5 : 6;
  all.push_back({{command_frame(state, KEEP_COLOR)}, request.repeats, COMMAND_GAP_US, true});
  this->last_state_ = state;
  return all;
}

Frame CommandBuilder::rgb_frame_(uint16_t word, uint8_t phase) const {
  // The same word, rotated left by two bits, goes into all nine zone slots.
  const uint16_t rotated = (word << 2) | (word >> 14);
  Frame frame{0xD8};
  for (int slot = 0; slot < 9; slot++) {
    frame.push_back(rotated >> 8);
    frame.push_back(rotated & 0xFF);
  }
  frame.push_back(phase);
  return frame;
}

}  // namespace esphome::light_stick
