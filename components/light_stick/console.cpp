// SPDX-License-Identifier: MIT
#include "console.h"
#ifdef USE_LIGHT_STICK_CONSOLE

#include "esphome/components/logger/logger.h"

namespace esphome::light_stick {

void LightStickConsole::loop() {
  uint8_t byte;
  while (logger::global_logger->console_read(byte)) {
    if (!this->reader_.feed(byte))
      continue;
    const std::string reply = "LS:" + this->run_(this->reader_.line()) + "\r\n";
    logger::global_logger->console_write(reinterpret_cast<const uint8_t *>(reply.data()), reply.size());
  }
}

std::string LightStickConsole::run_(const std::string &line) {
  Command command;
  const char *const problem = parse_command(line, command);
  if (problem != nullptr)
    return std::string("error ") + problem;

  bool done = true;
  switch (command.type) {
    // Settings are kept, whether or not anything can be sent.
    case Command::Type::MODE:
      this->hub_->set_protocol(command.number);
      return "ok";
    case Command::Type::EFFECT:
      this->hub_->set_effect(command.number);
      return "ok";
    case Command::Type::SEED:
      this->hub_->set_checksum_seed(command.number);
      return "ok";
    case Command::Type::REPEATS:
      this->hub_->set_repeats(command.number);
      return "ok";
    case Command::Type::BIT_TIME:
      this->hub_->set_bit_time(command.number);
      return "ok";
    default:
      break;
  }

  if (!this->hub_->is_ready())
    return "wait starting";
  if (this->hub_->is_channel_busy())
    return "wait channel busy";
  switch (command.type) {
    case Command::Type::COLOR:
      this->hub_->set_color(command.red, command.green, command.blue);
      break;
    case Command::Type::FOLLOW:
      this->hub_->follow_color(command.red, command.green, command.blue);
      break;
    case Command::Type::RESEND:
      this->hub_->resend();
      break;
    case Command::Type::PULSE:
      done = this->hub_->test_pulse();
      break;
    case Command::Type::UNLOCK:
      done = this->hub_->unlock_buttons();
      break;
    case Command::Type::RAW:
      done = this->hub_->send_frames(command.text, true, this->hub_->get_repeats(), 20);
      break;
    default:
      break;
  }
  return done ? "ok" : "error not sent, see the log";
}

}  // namespace esphome::light_stick
#endif
