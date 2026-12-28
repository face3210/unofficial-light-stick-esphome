# SPDX-License-Identifier: MIT
#
# /// script
# requires-python = ">=3.10"
# dependencies = ["httpx>=0.27", "pyserial>=3.5"]
# ///
"""Controls light sticks through a light stick bridge on USB.

    python light_stick.py                 open the window
    python light_stick.py color ff8000    send one command
    python light_stick.py lamp            follow the lava lamp
"""

from __future__ import annotations

import argparse
import asyncio
import errno
import re
import sys
import threading
import time
from collections.abc import Callable
from typing import Any
from urllib.parse import urlsplit

import serial
from serial.tools import list_ports

from lava_lamp import DEFAULT_BASE_URL, LavaLampClient, LavaLampState

LAMP_URLS = [DEFAULT_BASE_URL, "https://test.neurolavalamp.com"]

COMMANDS = """commands:
  color RRGGBB       show a color, such as ff8000
  off                turn the sticks off
  effect NAME        solid, slow_flash, medium_flash, fast_flash, fade_in, fade_out
  mode NAME          rgb (4096 colors) or palette (16 colors)
  pulse              short green flash, to test the connection
  unlock             re-enable the button of the sticks
  resend             send the color and effect again
  follow RRGGBB      like color, for colors that change many times a second
  seed HEX           checksum seed, 86 or 96
  repeats N          how often each command is sent, 1 to 10
  bit_time US        length of a radio symbol, normally 250
  raw HEX            send any frame, such as "00 FF FF FF 01 00"
  status             check that the bridge answers and can send
  lamp [URL]         follow the lava lamp until Ctrl+C
"""

# USB port of the ESP32-S3 and other chips with a built-in USB connection.
BRIDGE_USB_ID = (0x303A, 0x1001)
REPLY = re.compile(r"LS:(ok|wait|error)(?: (.*))?$")


class LightStickError(Exception):
    """The bridge is missing, does not answer or refused a command."""


class NotConnectedError(LightStickError):
    """There is no working connection to a bridge."""


class WaitError(LightStickError):
    """The bridge cannot send at the moment, but will later."""


def port_names() -> list[str]:
    return [port.device for port in sorted(list_ports.comports())]


def find_port() -> str:
    ports = [
        port.device
        for port in sorted(list_ports.comports())
        if (port.vid, port.pid) == BRIDGE_USB_ID
    ]
    if not ports:
        raise NotConnectedError("No bridge found")
    if len(ports) > 1:
        raise NotConnectedError(f"Several boards found, choose one: {', '.join(ports)}")
    return ports[0]


class LightStick:
    """A bridge on a serial port. Use it as a context manager."""

    def __init__(self, port: str | None = None, *, timeout: float = 2.0) -> None:
        self.port = port or find_port()
        self.timeout = timeout
        self._serial = serial.Serial(
            baudrate=115200, timeout=0.1, write_timeout=timeout, exclusive=True
        )
        # The board restarts if DTR and RTS differ. Windows sets both at once from
        # here. Linux and macOS switch both on while opening the port, and would
        # then switch them off one by one.
        if sys.platform == "win32":
            self._serial.dtr = False
            self._serial.rts = False
        self._serial.port = self.port
        try:
            self._serial.open()
        except (OSError, ValueError) as err:
            if getattr(err, "errno", None) == errno.EACCES:
                raise NotConnectedError(
                    f"No permission to open {self.port}. On Linux, add your user to the "
                    "group of the port, often dialout, and log in again."
                ) from err
            raise NotConnectedError(
                f"Cannot open {self.port}. Is another program using it?"
            ) from err
        self._received = b""

    def __enter__(self) -> LightStick:
        return self

    def __exit__(self, *_exc: object) -> None:
        self.close()

    def close(self) -> None:
        self._serial.close()

    def command(self, *commands: str) -> None:
        """Sends commands together, so they cause a single transmission."""
        try:
            self._serial.reset_input_buffer()
            self._received = b""
            # The first line break ends anything unfinished on the other side.
            self._serial.write(("\n" + "\n".join(commands) + "\n").encode())
            replies = [self._read_reply() for _ in commands]
        except OSError as err:
            raise NotConnectedError(f"Lost the connection to {self.port}") from err
        for kind, reason in replies:
            if kind == "wait":
                raise WaitError(reason)
        for kind, reason in replies:
            if kind == "error":
                raise LightStickError(reason)

    def _read_reply(self) -> tuple[str, str]:
        """Skips the log lines that arrive on the same port."""
        deadline = time.monotonic() + self.timeout
        while time.monotonic() < deadline:
            line, found, rest = self._received.partition(b"\n")
            if not found:
                self._received += self._serial.read(max(1, self._serial.in_waiting))
                continue
            self._received = rest
            match = REPLY.search(line.decode("utf-8", "replace").strip())
            if match:
                return match[1], match[2] or ""
        raise NotConnectedError(f"{self.port} does not answer. Is the USB firmware installed?")


class Controller:
    """Keeps a bridge connected and in the wanted state, in a thread.

    Only the newest color is sent, however fast they change. After a pause or a
    reconnect everything is sent again.
    """

    CHECK_SECONDS = 2.0

    def __init__(
        self,
        port: str | None = None,
        *,
        connect: Callable[[str | None], Any] = LightStick,
    ) -> None:
        self.status = "Connecting"
        self._connect = connect
        self._port = port
        self._settings: dict[str, str] = {}
        self._color: str | None = None
        self._once: list[str] = []
        self._lock = threading.Lock()
        self._wake = threading.Event()
        self._stopped = False
        self._thread = threading.Thread(target=self._run, daemon=True)

    def start(self) -> None:
        self._thread.start()

    def stop(self) -> None:
        self._stopped = True
        self._wake.set()
        self._thread.join(timeout=5)

    def set_port(self, port: str | None) -> None:
        self._port = port
        self._wake.set()

    def set(self, name: str, value: str) -> None:
        """Changes "seed", "mode" or "effect"."""
        with self._lock:
            self._settings[name] = value
        self._wake.set()

    def set_color(self, color: str, *, changing: bool = False) -> None:
        """Shows a color, "000000" for off. `changing` if more will follow soon."""
        with self._lock:
            self._color = f"{'follow' if changing else 'color'} {color}"
        self._wake.set()

    def send_once(self, command: str) -> None:
        """Sends a command such as "pulse", or drops it if that is not possible."""
        with self._lock:
            self._once.append(command)
        self._wake.set()

    def _run(self) -> None:
        while not self._stopped:
            port = self._port
            try:
                with self._connect(port) as bridge:
                    self._talk(bridge, port)
            except LightStickError as err:
                self.status = str(err)
                with self._lock:
                    self._once.clear()
                self._wake.clear()
                if port == self._port and not self._stopped:
                    self._wake.wait(self.CHECK_SECONDS)

    def _talk(self, bridge: Any, port: str | None) -> None:
        sent: dict[str, str] = {}
        waiting = True  # until the bridge has said that it can send
        while not self._stopped and port == self._port:
            self._wake.clear()
            changes: dict[str, str] = {}
            commands = ["status"]
            if not waiting:
                changes, once = self._take_changes(sent)
                commands = [*changes.values(), *once] or commands
            try:
                bridge.command(*commands)
            except WaitError as err:
                waiting = True
                sent.clear()
                self.status = f"Waiting: {err}"
                with self._lock:
                    self._once.clear()
            except NotConnectedError:
                raise
            except LightStickError as err:
                sent.update(changes)
                self.status = f"Error: {err}"
            else:
                sent.update(changes)
                self.status = f"Connected to {bridge.port}"
                if waiting:
                    waiting = False
                    continue
            self._wake.wait(self.CHECK_SECONDS)

    def _take_changes(self, sent: dict[str, str]) -> tuple[dict[str, str], list[str]]:
        with self._lock:
            wanted = {}
            for name in ("seed", "mode", "effect"):
                # The bridge sends its color along with a new mode or effect, so
                # those wait until there is a color.
                if name in self._settings and (name == "seed" or self._color):
                    wanted[name] = f"{name} {self._settings[name]}"
            if self._color:
                wanted["color"] = self._color
            once, self._once = self._once, []
        return {k: v for k, v in wanted.items() if sent.get(k) != v}, once


def check_url(url: str) -> str:
    """Completes a typed address, or raises ValueError."""
    url = url.strip()
    if "://" not in url:
        url = f"https://{url}"
    url = url.rstrip("/")
    parts = urlsplit(url)
    if parts.scheme not in ("http", "https") or not parts.hostname or " " in url:
        raise ValueError("Not a valid address")
    _ = parts.port  # raises ValueError if it is not a number
    return url


class LampFollower:
    """Reads the lava lamp in a thread until stop() is called.

    Both callbacks run in that thread.
    """

    RETRY_SECONDS = 5.0

    def __init__(
        self,
        url: str,
        on_state: Callable[[LavaLampState], None],
        on_problem: Callable[[str], None],
    ) -> None:
        self.url = check_url(url)
        self._on_state = on_state
        self._on_problem = on_problem
        self._stopped = False
        self._loop: asyncio.AbstractEventLoop | None = None
        self._task: asyncio.Task[None] | None = None
        self._thread = threading.Thread(target=self._run, daemon=True)

    def start(self) -> None:
        self._thread.start()

    def stop(self) -> None:
        self._stopped = True
        if self._loop is not None and self._task is not None:
            try:
                self._loop.call_soon_threadsafe(self._task.cancel)
            except RuntimeError:
                pass  # already finished

    def _run(self) -> None:
        try:
            asyncio.run(self._follow())
        except asyncio.CancelledError:
            pass

    async def _follow(self) -> None:
        self._loop = asyncio.get_running_loop()
        self._task = asyncio.current_task()
        while not self._stopped:
            try:
                async with LavaLampClient(self.url) as client:
                    try:
                        # stream_states() retries silently, so ask once first to
                        # find out what is wrong.
                        self._report(await client.get_state())
                    except Exception as err:
                        self._on_problem(f"No answer from the lamp: {err or type(err).__name__}")
                    async for state in client.stream_states():
                        self._report(state)
            except Exception as err:
                self._on_problem(f"No answer from the lamp: {err or type(err).__name__}")
                await asyncio.sleep(self.RETRY_SECONDS)

    def _report(self, state: LavaLampState) -> None:
        if not self._stopped:
            self._on_state(state)


def to_hex(rgb: tuple[int, int, int], brightness: float = 1.0) -> str:
    return "".join(f"{round(channel * brightness):02x}" for channel in rgb)


def follow_lamp(port: str | None, url: str) -> None:
    controller = Controller(port)
    controller.set("mode", "rgb")

    def show(state: LavaLampState) -> None:
        print(f"Lamp: {state.hex}{'' if state.live else ' (not live)'}")
        controller.set_color(to_hex(state.rgb), changing=True)

    follower = LampFollower(url, show, print)
    controller.start()
    follower.start()
    status = ""
    try:
        while True:
            if controller.status != status:
                status = controller.status
                print(status)
            time.sleep(0.2)
    except KeyboardInterrupt:
        pass
    finally:
        follower.stop()
        controller.stop()


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Controls light sticks through a bridge on USB. Opens a window without a command.",
        epilog=COMMANDS,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument("--port", help="serial port of the bridge, such as COM5 or /dev/ttyACM0")
    parser.add_argument("command", nargs="*", help="see below")
    args = parser.parse_args()
    if not args.command:
        try:
            from window import run_window
        except ModuleNotFoundError as err:
            if err.name not in ("tkinter", "_tkinter"):
                raise
            print(
                "The window needs Tk. Install python3-tk on Debian and Ubuntu, "
                "python3-tkinter on Fedora, tk on Arch or python-tk with Homebrew.",
                file=sys.stderr,
            )
            return 1

        run_window(args.port)
        return 0
    try:
        if args.command[0] == "lamp":
            follow_lamp(args.port, args.command[1] if len(args.command) > 1 else DEFAULT_BASE_URL)
        else:
            with LightStick(args.port) as stick:
                stick.command(" ".join(args.command))
                print("ok")
    except WaitError as err:
        print(f"Not sent, try again later: {err}", file=sys.stderr)
        return 1
    except (LightStickError, ValueError) as err:
        print(err, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    # window.py imports this file by name.
    sys.modules["light_stick"] = sys.modules["__main__"]
    sys.exit(main())
