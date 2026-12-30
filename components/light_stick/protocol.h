// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// The light stick radio protocol. Nothing in here depends on ESPHome, so
// tests/ can build it on a PC.

namespace esphome::light_stick {

using Frame = std::vector<uint8_t>;

enum class Protocol : uint8_t {
  PALETTE = 0,  // 00 commands, 16 fixed colors
  RGB = 1,      // D8 commands, 4 bits per color channel
};

enum class Effect : uint8_t {
  SOLID = 0,
  SLOW_FLASH = 1,
  MEDIUM_FLASH = 2,
  FAST_FLASH = 3,
  FADE_IN = 4,
  FADE_OUT = 5,
};

struct LightRequest {
  float red;
  float green;
  float blue;
  Protocol protocol;
  Effect effect;
  uint8_t repeats;
  // For a color that keeps changing: how many D8 frames to send, or twice as
  // many of the shorter 00 frames. 0 for a normal, full command.
  uint8_t quick = 0;
};

struct Transmission {
  std::vector<Frame> frames;
  uint32_t repeats;
  uint32_t gap_us;
  bool add_checksum;
};

/// Reads hex bytes, with frames separated by commas: "A6 07" or "0xA6,0x07".
/// Returns false if the text is not valid or holds no frame.
bool parse_frames(const std::string &text, std::vector<Frame> &frames);

/// Hex text of the frames, cut off at about 240 characters.
std::string format_frames(const std::vector<Frame> &frames);

/// What a stick shows after the frames it was sent.
struct StickState {
  uint8_t red{0};
  uint8_t green{0};
  uint8_t blue{0};
  bool on{false};
  bool pulse{false};  // a short green flash, after which the rest applies again

  /// Reads the frames, without checksum. Leaves out flashing and fading, and
  /// frames that do not change the color.
  void apply(const std::vector<Frame> &frames);
};

/// The checksum is the seed plus the sum of the frame bytes, modulo 256.
uint8_t checksum(const Frame &frame, uint8_t seed);

/// Writes the pulses of all frames to `out`, which needs mark(us) and
/// space(us). Returns the pause that has to follow the last pulse.
///
/// On air: prefix 11111111 0000 1111 0, then "0 1 d" for every data bit d,
/// most significant bit first, each symbol lasting one bit time.
template<typename Sink>
uint32_t encode_frames(const std::vector<Frame> &frames, uint32_t bit_time, uint32_t gap_us, Sink &out) {
  uint32_t low = 1000;  // lead-in while the radio settles in TX
  bool first = true;
  for (const Frame &frame : frames) {
    out.space(low + (first ? 0 : gap_us));
    first = false;
    out.mark(8 * bit_time);
    out.space(4 * bit_time);
    out.mark(4 * bit_time);
    low = bit_time;
    for (uint8_t byte : frame) {
      for (int bit = 7; bit >= 0; bit--) {
        const bool one = (byte >> bit) & 1;
        out.space(low + bit_time);
        out.mark(one ? 2 * bit_time : bit_time);
        low = one ? 0 : bit_time;
      }
    }
  }
  return low + gap_us;
}

/// The first 16 symbols of every frame, usable as the sync word of a receiver.
static constexpr uint16_t SYNC_WORD = 0xFF0F;
/// Symbols after the sync word that even the shortest command fills, in bytes.
static constexpr size_t FRAME_START_SIZE = 9;

/// True if the received symbols after SYNC_WORD, most significant bit first,
/// look like the start of a frame: "0 1 d" for every data bit d. Tolerates a
/// few reception errors.
bool is_frame_start(const std::vector<uint8_t> &symbols);

/// Turns the wanted light state into commands. Remembers what the sticks were
/// sent last, because fades depend on it.
class CommandBuilder {
 public:
  /// One transmission, or two that need a pause of a few 100 ms between them.
  std::vector<Transmission> build(const LightRequest &request);
  /// Forgets the last commands, so the next build sends everything again.
  void forget();

 protected:
  std::vector<Transmission> build_palette_(const LightRequest &request, bool on, bool fade);
  std::vector<Transmission> build_rgb_(const LightRequest &request, bool on, bool fade);
  /// Appends what the sticks need before a fade, or nothing.
  void prepare_fade_(std::vector<Frame> &frames, const LightRequest &request, uint8_t color);
  Frame rgb_frame_(uint16_t word, uint8_t phase) const;

  int last_state_{-1};      // last 00 state byte, -1 unknown
  int32_t last_word_{-1};   // last D8 control word, -1 unknown
  uint8_t next_phase_{2};   // phase of the next single D8 frame: 2, 1, 0, 2, ...
};

}  // namespace esphome::light_stick
