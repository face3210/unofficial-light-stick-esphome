// SPDX-License-Identifier: MIT
#pragma once

#include "esphome/core/defines.h"
#ifdef USE_LIGHT_STICK_CONSOLE

#include "command.h"
#include "light_stick.h"

namespace esphome::light_stick {

/// Takes commands on the port of the logger, one per line. Every command gets
/// one reply line: "LS:ok", "LS:wait <reason>" if nothing can be sent at the
/// moment, or "LS:error <reason>".
class LightStickConsole : public Component {
 public:
  void set_hub(LightStickHub *hub) { this->hub_ = hub; }
  void loop() override;
  float get_setup_priority() const override { return setup_priority::LATE; }

 protected:
  /// Runs a command and returns the reply.
  std::string run_(const std::string &line);

  LightStickHub *hub_{nullptr};
  LineReader reader_;
};

}  // namespace esphome::light_stick
#endif
