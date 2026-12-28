// SPDX-License-Identifier: MIT
#include "command.h"

#include <cstdlib>

namespace esphome::light_stick {

static const char *const EFFECTS[] = {"solid", "slow_flash", "medium_flash", "fast_flash", "fade_in", "fade_out"};
static const char *const MODES[] = {"palette", "rgb"};

/// Reads all of `text` as a number from `low` to `high`.
static bool parse_number(const std::string &text, int base, uint32_t low, uint32_t high, uint32_t &number) {
  const char *const digits = base == 16 ? "0123456789abcdefABCDEF" : "0123456789";
  if (text.empty() || text.size() > 6 || text.find_first_not_of(digits) != std::string::npos)
    return false;
  number = strtoul(text.c_str(), nullptr, base);
  return number >= low && number <= high;
}

template<size_t N> static bool find_name(const char *const (&names)[N], const std::string &text, uint32_t &number) {
  for (size_t i = 0; i < N; i++) {
    if (text == names[i]) {
      number = i;
      return true;
    }
  }
  return false;
}

const char *parse_command(const std::string &line, Command &command) {
  const size_t space = line.find(' ');
  const std::string name = line.substr(0, space);
  const std::string value = space == std::string::npos ? "" : line.substr(space + 1);
  command = {};

  if (name == "color" || name == "follow") {
    command.type = name == "color" ? Command::Type::COLOR : Command::Type::FOLLOW;
    uint32_t rgb = 0;
    if (value.size() != 6 || !parse_number(value, 16, 0, 0xFFFFFF, rgb))
      return "expected a color such as ff8000";
    command.red = (rgb >> 16) / 255.0f;
    command.green = ((rgb >> 8) & 0xFF) / 255.0f;
    command.blue = (rgb & 0xFF) / 255.0f;
    return nullptr;
  }
  if (name == "mode") {
    command.type = Command::Type::MODE;
    return find_name(MODES, value, command.number) ? nullptr : "expected palette or rgb";
  }
  if (name == "effect") {
    command.type = Command::Type::EFFECT;
    return find_name(EFFECTS, value, command.number)
               ? nullptr
               : "expected solid, slow_flash, medium_flash, fast_flash, fade_in or fade_out";
  }
  if (name == "seed") {
    command.type = Command::Type::SEED;
    return parse_number(value, 16, 0, 0xFF, command.number) ? nullptr : "expected a hex byte such as 86";
  }
  if (name == "repeats") {
    command.type = Command::Type::REPEATS;
    return parse_number(value, 10, 1, 10, command.number) ? nullptr : "expected 1 to 10";
  }
  if (name == "bit_time") {
    command.type = Command::Type::BIT_TIME;
    return parse_number(value, 10, 100, 1000, command.number) ? nullptr : "expected 100 to 1000";
  }
  if (name == "raw") {
    command.type = Command::Type::RAW;
    command.text = value;
    return value.empty() ? "expected hex bytes" : nullptr;
  }

  if (!value.empty())
    return "unknown command";
  if (name == "off") {
    command.type = Command::Type::COLOR;  // black
  } else if (name == "status") {
    command.type = Command::Type::STATUS;
  } else if (name == "pulse") {
    command.type = Command::Type::PULSE;
  } else if (name == "unlock") {
    command.type = Command::Type::UNLOCK;
  } else if (name == "resend") {
    command.type = Command::Type::RESEND;
  } else {
    return "unknown command";
  }
  return nullptr;
}

bool LineReader::feed(uint8_t byte) {
  if (this->complete_) {
    this->line_.clear();
    this->complete_ = false;
  }
  if (byte == '\r' || byte == '\n') {
    this->complete_ = !this->line_.empty() && !this->too_long_;
    if (!this->complete_)
      this->line_.clear();
    this->too_long_ = false;
    return this->complete_;
  }
  if (this->line_.size() >= MAX_LENGTH) {
    this->too_long_ = true;
  } else {
    this->line_.push_back(static_cast<char>(byte));
  }
  return false;
}

}  // namespace esphome::light_stick
