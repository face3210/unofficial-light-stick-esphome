# Unofficial Light Stick ESPHome Bridge

Control the light sticks from **Neuro & Evil: The Live Concert** at home.
An ESP32 and a CC1101 radio send the same color or effect to every compatible
stick in range. There's no need to open or pair the sticks.

[Wire the radio](#wiring) once, then choose how to control it.

- **[Home Assistant](#home-assistant)** — Use your dashboard and automations
  over Wi-Fi. After setup, the ESP32 only needs USB power.
- **[Standalone USB with Python](#standalone-usb-with-python)** — Plug the
  ESP32 into your computer and use the desktop app. No Home Assistant or
  Wi-Fi setup required.

Both options install ESPHome firmware on the ESP32. Other sticks that use the
same protocol may work. This is an unofficial fan project.

## What you'll need

- An ESP32 development board with USB. The **ESP32-S3 N16R8** was tested
  on hardware. For a budget build, try a **classic ESP32-WROOM-32 DevKit**
  with 4 MB flash and onboard USB-to-serial. The classic and C3 examples
  passed ESPHome validation but haven't been tested on hardware.
- A 433 MHz CC1101 module with an antenna and seven jumper wires.
- A USB data cable and a compatible light stick with batteries.

Use ESPHome 2026.12.1 or newer. You'll need internet access for the first
install.

## Wiring

Read the chip name on the metal module or the product listing. Use the same
column for USB and Home Assistant. **ESP32-WROOM-32** is the classic ESP32.
**ESP32-S3-WROOM-1** is an S3. If your board isn't listed, check
[other boards and pins](#other-boards-and-pins) first.

Unplug the ESP32 and attach the antenna to the CC1101. **Connect VCC to 3V3
only. Using 5V can damage the radio.**

The pin numbers below are for the common blue 8-pin module with **E07-M1101D**
printed on the back and **1**, **2**, **7** and **8** at the corners of the pin
header. On any other module, [ignore the numbers](#other-cc1101-modules) and
match the pin names.

| Pin | CC1101 | ESP32-S3 | Classic ESP32 | ESP32-C3 |
| --- | --- | --- | --- | --- |
| 1 | GND | GND | GND | GND |
| 2 | VCC | 3V3 | 3V3 | 3V3 |
| 3 | GDO0 | GPIO15 | GPIO22 | GPIO10 |
| 4 | CSN | GPIO7 | GPIO21 | GPIO7 |
| 5 | SCK | GPIO4 | GPIO18 | GPIO4 |
| 6 | MOSI (SI) | GPIO5 | GPIO23 | GPIO5 |
| 7 | MISO (SO) | GPIO6 | GPIO19 | GPIO6 |
| 8 | GDO2 | Leave disconnected | Leave disconnected | Leave disconnected |

Odd numbers are in the row at the edge of the board. With the antenna pointing
up:

```text
Chip side          Pin side (mirrored)

 2  4  6  8         8  6  4  2
 1  3  5  7         7  5  3  1
----------- edge   ----------- edge
```

Don't use the S3 wiring on a classic ESP32 or C3. GPIO6 and GPIO7 on the
classic ESP32 and GPIO15 on the C3 are normally connected to flash memory.

### Other CC1101 modules

Some modules use a different pin order, and on some of them power and ground
are swapped. Don't go by the color of the board. Follow the names printed on
the module, or the seller's pinout if there are none. If you can't find either,
don't connect it, since swapped power can destroy the radio.

### Transmit power

The default transmit power is set to -9.9 dBm. Actual radiated power depends
on your hardware and antenna. Check your local radio regulations before
transmitting at 433.92 MHz.

## Home Assistant

You'll need a running Home Assistant instance and 2.4 GHz Wi-Fi.

1. [Install ESPHome Device Builder](https://esphome.io/install/) and open its
   web interface. In **Create device → New Device Setup**, name the device
   **Lightstick Bridge**, select your chip (**ESP32** for a classic board,
   **ESP32-S3** or **ESP32-C3**) and enter your Wi-Fi details.
   Skip the first install for now. [ESPHome's getting started guide](https://esphome.io/install/getting-started/)
   covers the wizard.
2. Click **Edit** on the device. Keep the generated settings and paste these
   lines at the end, with `packages:` flush left. If you already have a
   `packages:` section, add just the indented line under it.

   ```yaml
   packages:
     light_stick: github://face3210/unofficial-light-stick-esphome/packages/light-stick.yaml@main
   ```

   **ESP32-S3** users can go straight to step 3, or add the optional
   [board LED](#board-led) first. For a classic ESP32 or C3, add
   the matching block below at the top level. If you have `substitutions:`
   already, merge the pin lines into it.

   **Classic ESP32**

   ```yaml
   substitutions:
     pin_sck: GPIO18
     pin_mosi: GPIO23
     pin_miso: GPIO19
     pin_csn: GPIO21
     pin_gdo0: GPIO22
   ```

   **ESP32-C3**

   ```yaml
   substitutions:
     pin_gdo0: GPIO10
   ```

3. Connect the ESP32 to your computer with the USB data cable. In Chrome or
   Edge, click **Save → Install**, choose the USB option for this computer
   and select the board's serial port. Wait for **Online** in Device Builder.
4. In Home Assistant, go to **Settings → Devices & services** and add the
   discovered **Lightstick Bridge**. If prompted for an encryption key, copy
   the `key` under `api` → `encryption` in Device Builder. If discovery fails,
   select **Add integration → ESPHome** and enter the IP from the device logs.
5. Turn on a stick and press **Test pulse** on the bridge's device page. Look
   for a brief green flash, then turn on **Light Sticks** and pick a color.

[Installation or test trouble?](#troubleshooting)

## Standalone USB with Python

Keep the ESP32 plugged into your computer. You only need to flash it once.
The app has been tested on Windows, with less testing on macOS and Linux.

### One-time setup

1. Install [Python](https://www.python.org/downloads/) 3.12 or newer with
   Tkinter for the window, and [Git](https://git-scm.com/downloads) so ESPHome
   can fetch the radio package.
2. On GitHub, select **Code → Download ZIP**. Extract it and open a terminal in
   the folder containing the YAML files and the `python` folder.
3. Install the [ESPHome command-line tool](https://esphome.io/install/#command-line-only)
   and the app's dependencies in the same Python environment. If your system
   uses `python3`, substitute it for `python` throughout. If your system manages
   Python packages, [create and activate a virtual environment](https://docs.python.org/3/library/venv.html)
   first.

   ```sh
   python -m pip install "esphome>=2026.12.1" -r python/requirements.txt
   ```

4. Connect the board with a USB data cable. Pick **one** command from the
   table below. Check your flash size and USB port before running it.

| Board | USB firmware command |
| --- | --- |
| [ESP32-S3 N16R8, 16 MB](lightstick-usb.yaml) | `python -m esphome run lightstick-usb.yaml --no-logs` |
| [Classic ESP32 DevKit, 4 MB](lightstick-usb-esp32.yaml) | `python -m esphome run lightstick-usb-esp32.yaml --no-logs` |
| [ESP32-C3, 4 MB](lightstick-usb-c3.yaml) | `python -m esphome run lightstick-usb-c3.yaml --no-logs` |

- **Different flash size?** Edit `flash_size` in the matching file first.
  For example, an S3 N8R2 needs `flash_size: 8MB`. An oversized setting can
  prevent booting.
- **Classic ESP32** uses its onboard USB-to-serial adapter (UART0) as-is.
- **S3 and C3** examples use native USB. On a dual-port board use **USB** or
  **OTG**. If your USB socket goes through a USB-to-serial chip instead
  (such as the CP210x on a C3-DevKitM-1), add this to the selected file
  before flashing.

  ```yaml
  logger:
    hardware_uart: UART0
  ```

Select the board's serial port if prompted. Remember its name for the app.
`--no-logs` leaves the port free after installation.

### Run the app

Run this from the same folder and Python environment each time you want to
open the app.

```sh
python python/light_stick.py
```

For a USB-to-serial adapter (CP210x, CH340, etc.), select its port under
**Bridge** (for example, `COM5` or `/dev/ttyUSB0`). **Automatic** only looks
for Espressif's built-in
USB Serial/JTAG port. From the command line you can also specify the port
with `python python/light_stick.py --port COM5`.

Once you see **Connected to** and a port name, turn on a stick and press
**Test pulse**. Look for a brief green flash, then pick a color or try
**Effect → Slow flash**. See [troubleshooting](#troubleshooting) if the stick stays dark.

**Rave** switches to a random color every second until you pick a color.

The optional **Follow the lava lamp** setting syncs the sticks to the
[lava lamp API](https://api.neurolavalamp.com/v1/rgb) over the internet.
Choose or enter an address under **Lamp API**. Pick a color to stop following.

**On Linux**, you may need `python3-tk` for the window and membership in the
serial port's group, usually `dialout` (`uucp` on Arch). Log out and back in
after changing groups.

## Troubleshooting

- **No serial port?** Check the cable supports data. For USB-to-serial boards,
  check whether your computer needs a driver for the adapter.
- **Stuck at Connecting?** Hold **BOOT**, tap **RESET** (or **EN**), then
  release **BOOT** and retry. Tap **RESET** after flashing if needed.
- **App can't connect?** Close any serial monitor or ESPHome log window.
  Check the [USB firmware and port settings](#one-time-setup), then select
  the matching port under **Bridge**.
- **No green flash?** If the stick has been off for a while, it may take time
  to wake up. Turn it on with its button and press **Test pulse** again.
  Check the batteries, antenna and wiring, especially GDO0. If your bridge
  has the [board LED](#board-led) set up and it flashes green, the ESP32 is
  sending the command to the radio.

## Board LED

Many ESP32-S3 boards have an RGB LED. It can show the color the bridge is
sending, as a quick check without a stick. It doesn't show flashing or fading,
and it can't tell whether the radio or the sticks work.

The two ESP32-S3 example files already include it. For a Home Assistant bridge
made in Device Builder, add this line under `packages:`.

```yaml
  onboard_led: github://face3210/unofficial-light-stick-esphome/packages/onboard-led.yaml@main
```

The LED's pin depends on the board. The default is GPIO48. To change it, edit
`pin_led` in the example file. In your own config, add it at the top level, or
merge it into your `substitutions:`.

```yaml
substitutions:
  pin_led: GPIO38
```

**To turn the LED off**, use the **Board LED** switch in Home Assistant. For
the USB version, set `led_status: "off"` in the same place and install the
firmware again.

| Board | LED |
| --- | --- |
| Most ESP32-S3 boards, Espressif DevKitC-1 v1.0 | GPIO48 |
| Espressif ESP32-S3-DevKitC-1 v1.1 | GPIO38 |
| Espressif ESP32-C3-DevKitM-1 | GPIO8 |
| Most C3 SuperMini boards | Single-color LED, can't show colors |
| Most classic ESP32 boards | No RGB LED |

If it stays dark on an S3, try the other pin. Some boards also have two solder
pads marked **RGB** that have to be bridged before the LED works.

## Stick behavior

- **Fade in** works from dark. The bridge briefly turns the sticks off first,
  so it won't smoothly blend one color into another.
- **Fade out** worked in some tests and did nothing in others. Use the off command
  if you need the sticks to go dark.

## Other boards and pins

Both options need five free GPIOs and
[hardware RMT](https://esphome.io/components/remote_transmitter/) for pulse
timing. The S2 and C6 have RMT but are untested here. The C2 and C61 lack it.

`esp32dev` targets the original ESP32 only. For another board, start with
the closest example, set [`variant` and `flash_size`](https://esphome.io/components/esp32/)
to match the chip and remove any mismatched `board:` line. Check the board's
pinout for flash, boot and USB pins. Use the `substitutions:` keys shown in
[Home Assistant](#home-assistant) to match your wiring.

## More setup options

### Home Assistant from the command line

If you prefer the ESPHome CLI, copy [lightstick-bridge.yaml](lightstick-bridge.yaml)
into your ESPHome config directory. It targets the 16 MB S3. For the classic
ESP32 or C3, replace its `esp32:` block with the `esp32:` and `substitutions:`
blocks from the [matching USB file](#one-time-setup). Keep the Home Assistant
`packages:` block, but remove its `onboard_led` line
and the LED settings under `substitutions:`. Fill in the four values from
[secrets.yaml.example](secrets.yaml.example) in `secrets.yaml` alongside it.
Connect the board over USB, run `esphome run lightstick-bridge.yaml` from that
directory and continue at step 4 of [Home Assistant](#home-assistant).

### Python commands

Close the app first so the command line can use the serial port. Each line
below is a separate example.

```sh
python python/light_stick.py color ff8000
python python/light_stick.py effect slow_flash
python python/light_stick.py off
python python/light_stick.py lamp
```

`python python/light_stick.py --help` lists all commands. Other programs can
send the same commands to the serial port, one per line. The answer is `LS:ok`,
`LS:wait` with a reason if nothing can be sent at the moment, or `LS:error`
with a reason. Everything else on the port is log output.

### Add USB control to a Home Assistant bridge

Include the following in your device configuration with `logger:` enabled,
then reinstall. Changes made over USB won't update Home Assistant.

```yaml
light_stick:
  usb_commands: true
```

## Home Assistant controls

| Entity | What it does |
| --- | --- |
| Light Sticks | Color, brightness, on and off |
| Effect | Solid, three flash speeds, fade in, fade out |
| Protocol | `D8 RGB` (default) supports 4096 colors and brightness control. `00 palette` uses the nearest of 16 colors at full brightness. |
| Test pulse | Short green flash |
| Board LED | Turns the [board LED](#board-led) on or off, if you added it |
| Unlock stick buttons | Re-enables the stick's own button if it is locked |
| Resend light state | Sends the current color and effect again |
| Checksum seed | `0x86` (default) or `0x96` |
| Bit time, Repeats | Radio timing and how often each command is repeated |
| Last frames sent | The last bytes sent, for debugging. Disabled by default, so enable it on the device page if you need it |

- The radio is one-way. Home Assistant shows what was last sent, not what the
  sticks are doing, so after a fade out the light still shows as on.
- D8 has no fade command. In D8 mode the bridge sets the color with D8 and then
  fades with a 00 command, so a new color shows briefly before it fades in.

## Raw Frames

The `esphome.lightstick_bridge_send_frames` action sends any frame. The first
part is the name of your device. Separate frames with commas. This one turns
every stick solid red:

```yaml
action: esphome.lightstick_bridge_send_frames
data:
  frames: "00 FF FF FF 01 00"
  add_checksum: true
  repeat: 6
  gap_ms: 20
```

## Using The Component Directly

The package is only YAML around the `light_stick` component. To choose the
entities yourself, copy the parts you want from
[packages/light-stick.yaml](packages/light-stick.yaml) and the radio settings
from [packages/radio.yaml](packages/radio.yaml), or start with this example:

```yaml
external_components:
  - source: github://face3210/unofficial-light-stick-esphome@main
    components: [light_stick]

# spi:, cc1101: and remote_transmitter: as in packages/radio.yaml

light_stick:
  id: light_stick_hub
  transmitter_id: light_stick_transmitter
  cc1101_id: light_stick_radio
  checksum_seed: 0x86
  bit_time: 250us
  repeats: 6

light:
  - platform: light_stick
    name: Light Sticks
```

Lambdas can call `set_protocol()`, `set_effect()`, `test_pulse()`,
`unlock_buttons()`, `resend()` and `send_frames()` on the hub.

## Repository Layout

```text
components/light_stick/    The ESPHome component
packages/radio.yaml        Shared radio and pin settings
packages/light-stick.yaml  Radio setup and Home Assistant entities
packages/usb.yaml          Radio setup and USB commands, for including
packages/onboard-led.yaml  Optional: shows the color on the board's RGB LED
lightstick-bridge.yaml     Example config for Home Assistant
lightstick-usb.yaml        USB on ESP32-S3 (16 MB)
lightstick-usb-esp32.yaml  USB on classic ESP32 (4 MB)
lightstick-usb-c3.yaml     USB on ESP32-C3 (4 MB)
python/                    Program that controls a bridge over USB
tests/                     Tests that run on a PC
```

## Credits And License

The protocol was documented by
[Lightstick Lab](https://github.com/AcosX/Lightstick-Lab).

[MIT](LICENSE)
