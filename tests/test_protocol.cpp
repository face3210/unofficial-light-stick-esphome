// SPDX-License-Identifier: MIT
//
// Runs on a PC, without ESPHome:
//   cd components/light_stick
//   g++ -std=c++20 ../../tests/test_protocol.cpp protocol.cpp command.cpp -o ../../test_protocol
//   ../../test_protocol
#include "../components/light_stick/command.h"
#include "../components/light_stick/protocol.h"

#include <cstdio>
#include <random>
#include <string>
#include <vector>

using namespace esphome::light_stick;

static int failures = 0;

static void expect(const std::string &name, const std::string &actual, const std::string &wanted) {
  if (actual == wanted)
    return;
  failures++;
  printf("FAIL %s\n  got    %s\n  wanted %s\n", name.c_str(), actual.c_str(), wanted.c_str());
}

static std::string repeat(const std::string &text, int times) {
  std::string all;
  for (int i = 0; i < times; i++)
    all += text;
  return all;
}

// The frames as they go on air, checksum included.
static std::string sent(Transmission transmission, uint8_t seed = 0x86) {
  std::string all;
  for (Frame frame : transmission.frames) {
    frame.push_back(checksum(frame, seed));
    all += format_frames({frame}) + "| ";
  }
  return all;
}

// "/" marks the pause between two transmissions.
static std::string sent(const std::vector<Transmission> &transmissions) {
  std::string all;
  for (const Transmission &transmission : transmissions)
    all += (all.empty() ? "" : "/ ") + repeat(sent(transmission), transmission.repeats);
  return all;
}

struct Pulses {
  std::string text;
  void mark(uint32_t us) { this->text += "+" + std::to_string(us) + " "; }
  void space(uint32_t us) { this->text += "-" + std::to_string(us) + " "; }
};

int main() {
  // Seed 0x86 is what the Neuro & Evil sticks accept.
  expect("test pulse", sent({{{0xA6, 0x07}}, 1, 0, true}), "A6 07 33 | ");
  expect("other seed", sent({{{0xA6, 0x07}}, 1, 0, true}, 0x96), "A6 07 43 | ");

  // Palette mode.
  CommandBuilder palette;
  const auto palette_blue = [&](Effect effect) {
    return sent(palette.build({0, 0, 1, Protocol::PALETTE, effect, 2}));
  };
  const std::string solid = repeat("00 FF FF FF 01 02 86 | ", 2);
  const std::string fade_out = repeat("00 FF FF FF 06 02 8B | ", 2);
  // Fading in only works from dark.
  const std::string fade_in = repeat("00 FF FF FF 00 02 85 | ", 2) + "/ " + repeat("00 FF FF FF 05 02 8A | ", 2);
  expect("solid", palette_blue(Effect::SOLID), solid);
  expect("fade out", palette_blue(Effect::FADE_OUT), fade_out);
  expect("fade out again", palette_blue(Effect::FADE_OUT), solid + "/ " + fade_out);
  expect("fade in", palette_blue(Effect::FADE_IN), fade_in);
  expect("fade in again", palette_blue(Effect::FADE_IN), fade_in);
  expect("off", sent(palette.build({0, 0, 0, Protocol::PALETTE, Effect::FADE_IN, 2})),
         repeat("00 FF FF FF 00 00 83 | ", 2));
  expect("quick", sent(palette.build({0, 0, 1, Protocol::PALETTE, Effect::SOLID, 6, 1})), solid);
  expect("quick, three times", sent(palette.build({0, 0, 1, Protocol::PALETTE, Effect::SOLID, 10, 3})),
         repeat("00 FF FF FF 01 02 86 | ", 6));

  // RGB mode.
  CommandBuilder rgb;
  const std::string word = repeat("00 3C ", 9);
  const std::string keep_off = repeat("00 FF FF FF 00 AA 2D | ", 2);
  const std::string keep_fade_in = repeat("00 FF FF FF 05 AA 32 | ", 2);
  const auto rgb_blue = [&](Effect effect) { return sent(rgb.build({0, 0, 1, Protocol::RGB, effect, 2})); };
  expect("rgb fade in, new color", rgb_blue(Effect::FADE_IN),
         "D8 " + word + "02 7C | " + keep_off + "/ " + keep_fade_in);
  expect("rgb fade in, same color", rgb_blue(Effect::FADE_IN), keep_off + "/ " + keep_fade_in);
  expect("rgb fade out, same color", rgb_blue(Effect::FADE_OUT), repeat("00 FF FF FF 06 AA 33 | ", 2));
  expect("rgb solid", rgb_blue(Effect::SOLID),
         repeat("D8 " + word + "02 7C | D8 " + word + "01 7B | D8 " + word + "00 7A | ", 2));
  for (const char *phase : {"02 7C", "01 7B", "00 7A", "02 7C"}) {
    expect("rgb quick", sent(rgb.build({0, 0, 1, Protocol::RGB, Effect::SOLID, 6, 1})),
           "D8 " + word + phase + " | ");
  }
  expect("rgb quick, three times", sent(rgb.build({0, 0, 1, Protocol::RGB, Effect::SOLID, 6, 3})),
         "D8 " + word + "01 7B | D8 " + word + "00 7A | D8 " + word + "02 7C | ");

  // Pulses: prefix, then 0 1 d for the bits 1010 0101.
  Pulses pulses;
  const uint32_t wait = encode_frames({{0xA5}}, 250, 5000, pulses);
  expect("pulses", pulses.text,
         "-1000 +2000 -1000 +1000 -500 +500 -250 +250 -500 +500 -250 +250 "
         "-500 +250 -500 +500 -250 +250 -500 +500 ");
  expect("pause after the last bit", std::to_string(wait), "5000");

  // What a receiver gets after the sync word.
  const auto received = [](const Frame &frame, uint32_t shift = 0) {
    struct {
      std::vector<bool> symbols;
      void mark(uint32_t us) { this->symbols.insert(this->symbols.end(), us / 250, true); }
      void space(uint32_t us) { this->symbols.insert(this->symbols.end(), us / 250, false); }
    } air;
    air.space(encode_frames({frame}, 250, 5000, air));
    uint16_t last = 0;
    size_t i = 0;
    while (i < air.symbols.size() && last != SYNC_WORD)
      last = last << 1 | air.symbols[i++];
    std::vector<uint8_t> bytes(FRAME_START_SIZE);
    for (size_t bit = 0; bit < FRAME_START_SIZE * 8; bit++)
      bytes[bit / 8] |= air.symbols.at(i + shift + bit) << (7 - bit % 8);
    return bytes;
  };
  const auto found = [](const std::vector<uint8_t> &bytes) { return is_frame_start(bytes) ? "yes" : "no"; };
  Frame d8(20, 0xFF);
  d8[0] = 0xD8;
  expect("receive shortest", found(received({0xA6, 0x07, 0x33})), "yes");
  expect("receive palette", found(received({0x00, 0xFF, 0xFF, 0xFF, 0x01, 0x02, 0x86})), "yes");
  expect("receive rgb", found(received(d8)), "yes");
  expect("receive shifted", found(received(d8, 1)), "yes");
  // Heard by a CC1101: weak, 2% slow and 2% fast signals.
  expect("receive weak", found({0x24, 0x92, 0x49, 0x36, 0xDB, 0x6D, 0xB6, 0xD9, 0x6D}), "yes");
  expect("receive slow", found({0x3F, 0x4D, 0xA4, 0x92, 0x6D, 0xB4, 0x92, 0x6D, 0xB4}), "yes");
  expect("receive fast", found({0x35, 0x36, 0x92, 0x49, 0xB6, 0xD2, 0x49, 0xB6, 0xD4}), "yes");
  // Remotes that send "1 0 0 0" and "1 1 1 0" for the bits.
  expect("receive other remote", found({0x88, 0x8E, 0x8E, 0x88, 0x8E, 0x88, 0xE8, 0xE8, 0xE8}), "no");
  expect("receive zeros", found(std::vector<uint8_t>(FRAME_START_SIZE, 0x00)), "no");
  expect("receive ones", found(std::vector<uint8_t>(FRAME_START_SIZE, 0xFF)), "no");
  expect("receive too little", found({0x24}), "no");
  std::mt19937 noise(1);
  int hits = 0;
  for (int n = 0; n < 1000000; n++) {
    std::vector<uint8_t> bytes(FRAME_START_SIZE);
    for (uint8_t &byte : bytes)
      byte = noise() >> 24;
    hits += is_frame_start(bytes);
  }
  expect("receive noise", std::to_string(hits), "0");

  // Typed frames.
  std::vector<Frame> frames;
  expect("two frames", parse_frames("0xA6,0x07; da ff", frames) ? format_frames(frames) : "invalid",
         "A6 | 07 | DA FF ");
  expect("half a byte", parse_frames("A6 0", frames) ? "valid" : "invalid", "invalid");
  expect("nothing", parse_frames(" , ", frames) ? "valid" : "invalid", "invalid");

  // What the LED of the board shows.
  StickState state;
  const auto shown = [&state](const std::vector<Transmission> &transmissions) {
    std::string all;
    for (const Transmission &transmission : transmissions) {
      state.apply(transmission.frames);
      char text[24];
      snprintf(text, sizeof(text), "%s%02X%02X%02X%s ", state.on ? "" : "off:", state.red, state.green, state.blue,
               state.pulse ? "+pulse" : "");
      all += text;
    }
    return all;
  };
  CommandBuilder shown_builder;
  const auto show = [&](float red, float green, float blue, Protocol protocol, Effect effect) {
    return shown(shown_builder.build({red, green, blue, protocol, effect, 2}));
  };
  expect("show rgb", show(1, 0.5f, 0, Protocol::RGB, Effect::SOLID), "FF8800 ");
  expect("show rgb flash", show(0, 0.2f, 1, Protocol::RGB, Effect::FAST_FLASH), "0033FF ");
  expect("show pulse", shown({{{{0xA6, 0x07}}, 1, 0, true}}), "0033FF+pulse ");
  expect("show unlock", shown({{{{0xDA, 0xFF, 0xFF, 0xFF, 0x01, 0x00}}, 1, 0, true}}), "0033FF ");
  expect("show rgb fade in", show(1, 0, 0, Protocol::RGB, Effect::FADE_IN), "off:FF0000 FF0000 ");
  expect("show rgb fade out", show(1, 0, 0, Protocol::RGB, Effect::FADE_OUT), "off:FF0000 ");
  expect("show palette", show(0, 0, 0.5f, Protocol::PALETTE, Effect::SOLID), "0000FF ");
  expect("show off", show(0, 0, 0, Protocol::RGB, Effect::SOLID), "off:000000 ");
  expect("show short frames", shown({{{{0xD8, 0x01}, {0x00}, {0xA6}}, 1, 0, true}}), "off:000000 ");

  // USB commands.
  const auto command = [](const std::string &line) {
    Command c;
    const char *const problem = parse_command(line, c);
    if (problem != nullptr)
      return std::string(problem);
    char text[80];
    snprintf(text, sizeof(text), "%d %u %.2f %.2f %.2f ", static_cast<int>(c.type), static_cast<unsigned>(c.number),
             c.red, c.green, c.blue);
    return text + c.text;
  };
  expect("status", command("status"), "0 0 0.00 0.00 0.00 ");
  expect("color", command("color ff8000"), "1 0 1.00 0.50 0.00 ");
  expect("off", command("off"), "1 0 0.00 0.00 0.00 ");
  expect("follow", command("follow 00FF00"), "2 0 0.00 1.00 0.00 ");
  expect("mode", command("mode rgb"), "3 1 0.00 0.00 0.00 ");
  expect("effect", command("effect fade_out"), "4 5 0.00 0.00 0.00 ");
  expect("seed", command("seed 96"), "8 150 0.00 0.00 0.00 ");
  expect("repeats", command("repeats 10"), "9 10 0.00 0.00 0.00 ");
  expect("bit time", command("bit_time 250"), "10 250 0.00 0.00 0.00 ");
  expect("raw", command("raw A6 07, DA"), "11 0 0.00 0.00 0.00 A6 07, DA");
  for (const char *line : {"color", "color ", "color ff800", "color #ff8000", "color ff80000", "color 0x8000"})
    expect(line, command(line), "expected a color such as ff8000");
  for (const char *line : {"repeats 0", "repeats 11", "repeats -1", "repeats 99999999999"})
    expect(line, command(line), "expected 1 to 10");
  for (const char *line : {"", " ", "Color ff8000", "off now", "statuss", "\xff\x01"})
    expect(line, command(line), "unknown command");

  const auto lines = [](const std::string &bytes) {
    LineReader reader;
    std::string all;
    for (char c : bytes) {
      if (reader.feed(c))
        all += "[" + reader.line() + "]";
    }
    return all;
  };
  expect("lines", lines("off\r\n\n\rpulse\nsta"), "[off][pulse]");
  expect("longest line", lines(std::string(200, 'a') + "\n"), "[" + std::string(200, 'a') + "]");
  expect("too long line", lines(std::string(5000, 'a') + "\noff\n"), "[off]");

  if (failures == 0)
    puts("all tests passed");
  return failures != 0;
}
