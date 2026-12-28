# SPDX-License-Identifier: MIT
#
# Runs without a bridge:
#   pip install -r python/requirements.txt
#   python -m unittest discover tests
"""Tests for python/light_stick.py."""

import json
import sys
import threading
import time
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import mock

sys.path.insert(0, str(Path(__file__).parents[1] / "python"))

import light_stick
from light_stick import (
    Controller,
    LampFollower,
    LightStick,
    LightStickError,
    NotConnectedError,
    WaitError,
    check_url,
    to_hex,
)


def wait_for(condition, seconds=5.0):
    deadline = time.monotonic() + seconds
    while not condition():
        if time.monotonic() > deadline:
            raise AssertionError("timed out")
        time.sleep(0.005)


class FakeSerial:
    """A serial port with a board that logs a line before every reply."""

    replies = {}

    dtr = rts = True

    def __init__(self, **_options):
        self.output = b"old log line\r\nLS:error old\r\n"
        self.received = []

    def open(self):
        self.lines_at_open = (self.dtr, self.rts)

    def close(self):
        pass

    @property
    def in_waiting(self):
        return min(3, len(self.output))  # in small pieces

    def reset_input_buffer(self):
        self.output = b"half a log li"

    def write(self, data):
        for line in data.decode().split("\n"):
            if line:
                self.received.append(line)
                reply = self.replies.get(line, "LS:ok")
                self.output += f"ne\r\n[I][light_stick:1]: TX 00\r\n{reply}\r\n".encode()

    def read(self, size):
        data, self.output = self.output[:size], self.output[size:]
        return data


class LightStickTest(unittest.TestCase):
    def stick(self, **replies):
        patches = [
            mock.patch.object(light_stick.serial, "Serial", FakeSerial),
            mock.patch.object(FakeSerial, "replies", replies),
        ]
        for patch in patches:
            patch.start()
            self.addCleanup(patch.stop)
        return LightStick("COM1", timeout=0.2)

    def test_command(self):
        stick = self.stick()
        stick.command("mode rgb", "color ff0000")
        self.assertEqual(stick._serial.received, ["mode rgb", "color ff0000"])
        self.assertEqual(*stick._serial.lines_at_open)  # otherwise the board restarts

    def test_refused(self):
        stick = self.stick(pulse="LS:wait channel busy", x="LS:error unknown command", y="nothing")
        with self.assertRaisesRegex(WaitError, "^channel busy$"):
            stick.command("x", "pulse")
        with self.assertRaisesRegex(LightStickError, "^unknown command$"):
            stick.command("x")
        with self.assertRaisesRegex(NotConnectedError, "does not answer"):
            stick.command("y")


class FakeBridge:
    port = "COM1"

    def __init__(self):
        self.received = []
        self.problem = None
        self.connections = 0

    def connect(self, _port):
        if isinstance(self.problem, NotConnectedError):
            raise self.problem
        self.connections += 1
        return self

    def __enter__(self):
        return self

    def __exit__(self, *_exc):
        pass

    def command(self, *commands):
        if self.problem:
            raise self.problem
        self.received += [command for command in commands if command != "status"]


class ControllerTest(unittest.TestCase):
    def setUp(self):
        self.bridge = FakeBridge()
        self.controller = Controller(connect=self.bridge.connect)
        self.controller.CHECK_SECONDS = 0.02
        self.addCleanup(self.controller.stop)

    def expect(self, *commands):
        wait_for(lambda: self.bridge.received[-len(commands) :] == list(commands))

    def test_sends_changes_only(self):
        self.controller.set("seed", "86")
        self.controller.set("mode", "rgb")
        self.controller.set("effect", "solid")
        self.controller.start()
        self.expect("seed 86")
        time.sleep(0.1)  # nothing is transmitted before there is a color
        self.assertEqual(self.bridge.received, ["seed 86"])
        self.controller.set_color("ff0000")
        self.expect("mode rgb", "effect solid", "color ff0000")
        self.controller.set_color("00ff00", changing=True)
        self.controller.send_once("pulse")
        wait_for(lambda: len(self.bridge.received) == 6)
        self.assertEqual(self.bridge.received[4:], ["follow 00ff00", "pulse"])

    def test_sends_again_after_waiting(self):
        self.controller.set_color("ff0000")
        self.controller.start()
        self.expect("color ff0000")
        self.bridge.problem = WaitError("channel busy")
        wait_for(lambda: self.controller.status == "Waiting: channel busy")
        self.controller.send_once("pulse")
        self.controller.set_color("0000ff")
        time.sleep(0.1)
        self.bridge.problem = None
        self.expect("color ff0000", "color 0000ff")
        self.assertEqual(self.controller.status, "Connected to COM1")

    def test_sends_again_after_reconnecting(self):
        self.controller.set_color("ff0000")
        self.controller.start()
        self.expect("color ff0000")
        self.bridge.problem = NotConnectedError("No bridge found")
        wait_for(lambda: self.controller.status == "No bridge found")
        self.bridge.problem = None
        self.expect("color ff0000", "color ff0000")
        self.assertEqual(self.bridge.connections, 2)

    def test_error_is_not_repeated(self):
        self.controller.start()
        wait_for(lambda: self.controller.status == "Connected to COM1")
        self.bridge.problem = LightStickError("no")
        self.controller.set_color("ff0000")
        wait_for(lambda: self.controller.status == "Error: no")
        self.bridge.problem = None
        time.sleep(0.1)
        self.assertEqual(self.bridge.received, [])


class FakeLamp(BaseHTTPRequestHandler):
    def do_GET(self):
        def state(red):
            return json.dumps(
                {"rgb": [red, 0, 0], "hex": f"#{red:02x}0000", "lastSetUnixMs": red, "live": red < 3}
            )

        self.send_response(200 if self.path in ("/v1/rgb", "/v1/events") else 404)
        self.end_headers()
        if self.path == "/v1/rgb":
            self.wfile.write(state(1).encode())
        elif self.path == "/v1/events":
            for red in (1, 2, 3):
                self.wfile.write(f"data: {state(red)}\n\n".encode())
                self.wfile.flush()
            self.server.done.wait(10)

    def log_message(self, *_args):
        pass


class LampTest(unittest.TestCase):
    def test_follow(self):
        server = ThreadingHTTPServer(("127.0.0.1", 0), FakeLamp)
        server.daemon_threads = True
        server.done = threading.Event()
        threading.Thread(target=server.serve_forever, daemon=True).start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        self.addCleanup(server.done.set)
        states, problems = [], []
        follower = LampFollower(f"127.0.0.1:{server.server_port}".join(("http://", "/")), states.append, problems.append)
        follower.start()
        wait_for(lambda: len(states) == 4)
        self.assertEqual([(state.red, state.live) for state in states], [(1, True), (1, True), (2, True), (3, False)])
        self.assertEqual(problems, [])
        follower.stop()
        follower._thread.join(5)
        self.assertFalse(follower._thread.is_alive())

    def test_wrong_address(self):
        problems = []
        follower = LampFollower("http://127.0.0.1:1", lambda _state: None, problems.append)
        follower.start()
        wait_for(lambda: problems, 10)
        self.assertIn("No answer from the lamp", problems[0])
        follower.stop()
        follower._thread.join(5)
        self.assertFalse(follower._thread.is_alive())

    def test_check_url(self):
        self.assertEqual(check_url(" api.example.com/ "), "https://api.example.com")
        self.assertEqual(check_url("http://localhost:8080"), "http://localhost:8080")
        for url in ("", "ftp://example.com", "https://", "a b", "http://localhost:x"):
            with self.assertRaises(ValueError):
                check_url(url)

    def test_brightness(self):
        self.assertEqual(to_hex((255, 128, 0)), "ff8000")
        self.assertEqual(to_hex((255, 128, 0), 0.5), "804000")


class WindowTest(unittest.TestCase):
    def setUp(self):
        try:
            import tkinter
        except ImportError:
            self.skipTest("Tk is not installed")
        import window

        try:
            self.root = window.open_root()
        except tkinter.TclError as err:
            self.skipTest(f"no window here: {err}")
        self.root.withdraw()
        window.set_icon(self.root)
        folder = TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = Path(folder.name) / "new" / "settings.json"
        self.controller = mock.Mock(status="Connected", _port=None)
        patch = mock.patch.object(window, "LampFollower")
        self.followers = patch.start()
        self.addCleanup(patch.stop)
        self.module = window
        self.window = window.Window(self.root, self.controller, self.path)

    def tearDown(self):
        if hasattr(self, "window"):
            self.window.close()

    def lamp(self, rgb, live=True):
        report = self.followers.call_args[0][1]
        report(light_stick.LavaLampState(rgb, "#" + to_hex(rgb), 0, live))
        self.window.poll()

    def test_color_and_brightness(self):
        self.window.brightness.set(50)
        self.window.send_color(changing=True)
        self.controller.set_color.assert_not_called()  # nothing was switched on yet
        self.window.use_color("ff0000")
        self.controller.set_color.assert_called_with("800000", changing=False)
        self.window.turn_off()
        self.controller.set_color.assert_called_with("000000")

    def test_follow(self):
        self.window.follow.set(True)
        self.window.follow_changed()
        self.assertEqual(self.followers.call_args[0][0], light_stick.DEFAULT_BASE_URL)
        self.lamp((0, 255, 0))
        self.controller.set_color.assert_called_with("00ff00", changing=True)

        # Another address starts a new follower. The old one is ignored.
        old_follower, old_report = self.window.follower, self.followers.call_args[0][1]
        self.followers.return_value = mock.Mock()
        self.window.url.set("test.example.com")
        self.window.url_changed()
        self.assertEqual(self.followers.call_args[0][0], "https://test.example.com")
        self.window.url_changed()
        self.assertEqual(self.followers.call_count, 2)
        old_follower.stop.assert_called_once()
        self.lamp((0, 0, 0), live=False)
        self.controller.set_color.assert_called_with("000000", changing=True)
        self.assertIn("not live", self.window.lamp_status.get())
        old_report(light_stick.LavaLampState((9, 9, 9), "#090909", 0, True))
        self.window.poll()
        self.controller.set_color.assert_called_with("000000", changing=True)

        # Picking a color ends it.
        self.window.use_color("0000ff")
        self.assertFalse(self.window.follow.get())
        self.assertIsNone(self.window.follower)
        self.controller.set_color.assert_called_with("0000ff", changing=False)

    def test_rave(self):
        self.window.follow.set(True)
        self.window.follow_changed()
        self.lamp((1, 2, 3))
        self.controller.set_color.reset_mock()
        with mock.patch.object(self.module, "RAVE_MS", 1):
            self.window.rave.set(True)
            self.window.rave_changed()
            self.assertFalse(self.window.follow.get())
            end = time.monotonic() + 5
            while self.controller.set_color.call_count < 20 and time.monotonic() < end:
                self.root.update()
        calls = self.controller.set_color.call_args_list
        colors = [call.args[0] for call in calls]
        self.assertGreaterEqual(len(colors), 20)
        self.assertTrue(all(call.kwargs["changing"] for call in calls))
        self.assertTrue(all(a != b for a, b in zip(colors, colors[1:])))

        # Every other choice ends it.
        for action in (
            lambda: self.window.use_color("123456"),
            self.window.turn_off,
            lambda: (self.window.follow.set(True), self.window.follow_changed()),
            lambda: (self.window.rave.set(False), self.window.rave_changed()),
        ):
            self.window.rave.set(True)
            self.window.rave_changed()
            self.assertIsNotNone(self.window.rave_timer)
            action()
            self.assertFalse(self.window.rave.get())
            self.assertIsNone(self.window.rave_timer)
            self.assertIsNone(self.window.rave_color)

    def test_settings(self):
        self.window.url.set("https://test.example.com")
        self.window.url_changed()
        self.window.use_color("123456")
        self.window.close()
        del self.window
        saved = self.module.load_settings(self.path)
        self.assertEqual((saved["url"], saved["color"]), ("https://test.example.com", "123456"))
        self.path.write_text('{"color": "red", "brightness": 900, "effect": 5, "mode": "x"}')
        saved = self.module.load_settings(self.path)
        self.assertEqual(saved, {**self.module.DEFAULTS, "brightness": 100})


if __name__ == "__main__":
    unittest.main()
