// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "protocol.h"

// The text commands of the USB console. Nothing in here depends on ESPHome, so
// tests/ can build it on a PC.

namespace esphome::light_stick {

struct Command {
  enum class Type : uint8_t {
    STATUS,
    COLOR,    // red, green, blue
    FOLLOW,   // red, green, blue
    MODE,     // number, a Protocol
    EFFECT,   // number, an Effect
    PULSE,
    UNLOCK,
    RESEND,
    SEED,      // number
    REPEATS,   // number
    BIT_TIME,  // number
    RAW,       // text
  };
  Type type;
  uint32_t number;
  float red;
  float green;
  float blue;
  std::string text;
};

/// Reads one line, such as "color ff8000". Returns nullptr if it is a valid
/// command, otherwise what is wrong with it.
const char *parse_command(const std::string &line, Command &command);

/// Collects received bytes into lines. Skips lines that are too long.
class LineReader {
 public:
  static constexpr size_t MAX_LENGTH = 200;

  /// Returns true when `byte` ends a line, which line() then holds.
  bool feed(uint8_t byte);
  const std::string &line() const { return this->line_; }

 protected:
  std::string line_;
  bool complete_{false};
  bool too_long_{false};
};

}  // namespace esphome::light_stick
