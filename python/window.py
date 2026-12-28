# SPDX-License-Identifier: MIT
"""The window of light_stick.py."""

from __future__ import annotations

import json
import os
import queue
import random
import sys
import tkinter as tk
from pathlib import Path
from tkinter import colorchooser, ttk
from typing import Any

from lava_lamp import LavaLampState
from light_stick import LAMP_URLS, Controller, LampFollower, check_url, port_names, to_hex

AUTO_PORT = "Automatic"
PRESETS = ["ff0000", "ff8000", "ffff00", "00ff00", "00ffff", "0000ff", "8000ff", "ff0080", "ffffff"]
RAVE_MS = 1000
EFFECTS = {
    "Solid": "solid",
    "Slow flash": "slow_flash",
    "Medium flash": "medium_flash",
    "Fast flash": "fast_flash",
    "Fade in": "fade_in",
    "Fade out": "fade_out",
}
MODES = {"4096 colors": "rgb", "16 colors": "palette"}
SEEDS = {"0x86": "86", "0x96": "96"}
DEFAULTS = {
    "color": "ff0080",
    "brightness": 100,
    "effect": "Solid",
    "mode": "4096 colors",
    "seed": "0x86",
    "follow": False,
    "url": LAMP_URLS[0],
}


def settings_path() -> Path:
    if sys.platform == "win32":
        base = Path(os.environ["APPDATA"])
    elif sys.platform == "darwin":
        base = Path.home() / "Library" / "Application Support"
    else:
        base = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config")
    return base / "light-stick" / "settings.json"


def load_settings(path: Path) -> dict[str, Any]:
    """Settings that are missing or make no sense get their default."""
    try:
        saved = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        saved = {}
    if not isinstance(saved, dict):
        saved = {}
    settings = {
        name: saved[name] if type(saved.get(name)) is type(default) else default
        for name, default in DEFAULTS.items()
    }
    for name, choices in (("effect", EFFECTS), ("mode", MODES), ("seed", SEEDS)):
        if settings[name] not in choices:
            settings[name] = DEFAULTS[name]
    if len(settings["color"]) != 6 or set(settings["color"]) - set("0123456789abcdef"):
        settings["color"] = DEFAULTS["color"]
    settings["brightness"] = min(100, max(5, settings["brightness"]))
    return settings


class Window:
    def __init__(self, root: tk.Tk, controller: Controller, path: Path) -> None:
        self.root = root
        self.controller = controller
        self.path = path
        self.saved = load_settings(path)
        self.color: str = self.saved["color"]
        self.on = False  # whether a picked color is being shown
        self.follower: LampFollower | None = None
        self.lamp_color: tuple[int, int, int] | None = None
        self.rave_color: str | None = None
        self.rave_timer: str | None = None
        # (follower, state or problem), from the thread of the follower.
        self.lamp_news: queue.Queue[tuple[LampFollower, LavaLampState | str]] = queue.Queue()

        self.port = tk.StringVar(value=controller._port or AUTO_PORT)
        self.brightness = tk.IntVar(value=self.saved["brightness"])
        self.effect = tk.StringVar(value=self.saved["effect"])
        self.mode = tk.StringVar(value=self.saved["mode"])
        self.seed = tk.StringVar(value=self.saved["seed"])
        self.rave = tk.BooleanVar()
        self.follow = tk.BooleanVar(value=self.saved["follow"])
        self.url = tk.StringVar(value=self.saved["url"])
        self.used_url = self.saved["url"]
        self.status = tk.StringVar()
        self.lamp_status = tk.StringVar()

        self.build()
        controller.set("seed", SEEDS[self.seed.get()])
        controller.set("mode", MODES[self.mode.get()])
        controller.set("effect", EFFECTS[self.effect.get()])
        self.show_swatch()
        self.update_follower()
        self.poll()
        root.protocol("WM_DELETE_WINDOW", self.close)

    def build(self) -> None:
        self.root.title("Light Sticks")
        self.root.resizable(False, False)
        if self.root.tk.call("tk", "windowingsystem") == "x11":
            ttk.Style(self.root).theme_use("clam")  # the default looks very old
        frame = ttk.Frame(self.root, padding=14)
        frame.grid()
        frame.columnconfigure(1, weight=1)
        row = 0

        def label(text: str) -> None:
            ttk.Label(frame, text=text).grid(row=row, column=0, sticky="w", padx=(0, 12), pady=4)

        def choice(variable: tk.StringVar, values: list[str], changed: Any) -> ttk.Combobox:
            box = ttk.Combobox(frame, textvariable=variable, values=values, state="readonly", width=34)
            box.grid(row=row, column=1, sticky="ew", pady=4)
            box.bind("<<ComboboxSelected>>", lambda _event: changed())
            return box

        label("Bridge")
        self.port_box = choice(self.port, [AUTO_PORT], self.port_changed)
        self.port_box.configure(postcommand=self.list_ports)
        row += 1
        ttk.Label(frame, textvariable=self.status, wraplength=330).grid(
            row=row, column=1, sticky="w", pady=(0, 8)
        )
        row += 1

        label("Color")
        # Labels, because buttons cannot have a color of their own on macOS.
        self.swatch = tk.Label(frame, height=2, cursor="hand2")
        self.swatch.bind("<Button-1>", lambda _event: self.pick_color())
        self.swatch.grid(row=row, column=1, sticky="ew", pady=4)
        row += 1
        presets = ttk.Frame(frame)
        presets.grid(row=row, column=1, sticky="ew", pady=(0, 4))
        for i, preset in enumerate(PRESETS):
            presets.columnconfigure(i, weight=1)
            button = tk.Label(presets, background=f"#{preset}", width=2, height=2, cursor="hand2")
            button.bind("<Button-1>", lambda _event, preset=preset: self.use_color(preset))
            button.grid(row=0, column=i, sticky="ew", padx=1)
        row += 1

        label("Brightness")
        ttk.Scale(
            frame, from_=5, to=100, variable=self.brightness, command=lambda _value: self.send_color(changing=True)
        ).grid(row=row, column=1, sticky="ew", pady=4)
        row += 1
        label("Effect")
        choice(self.effect, list(EFFECTS), lambda: self.controller.set("effect", EFFECTS[self.effect.get()]))
        row += 1
        label("Color mode")
        choice(self.mode, list(MODES), lambda: self.controller.set("mode", MODES[self.mode.get()]))
        row += 1
        label("Rave")
        ttk.Checkbutton(
            frame, text="Random color every second", variable=self.rave, command=self.rave_changed
        ).grid(row=row, column=1, sticky="w", pady=4)
        row += 1

        ttk.Separator(frame).grid(row=row, column=0, columnspan=2, sticky="ew", pady=10)
        row += 1
        ttk.Checkbutton(
            frame, text="Follow the lava lamp", variable=self.follow, command=self.follow_changed
        ).grid(row=row, column=0, columnspan=2, sticky="w", pady=4)
        row += 1
        label("Lamp API")
        url_box = ttk.Combobox(frame, textvariable=self.url, values=LAMP_URLS, width=34)
        url_box.grid(row=row, column=1, sticky="ew", pady=4)
        for event in ("<<ComboboxSelected>>", "<Return>", "<FocusOut>"):
            url_box.bind(event, lambda _event: self.url_changed())
        row += 1
        ttk.Label(frame, textvariable=self.lamp_status, wraplength=330).grid(
            row=row, column=1, sticky="w"
        )
        row += 1

        ttk.Separator(frame).grid(row=row, column=0, columnspan=2, sticky="ew", pady=10)
        row += 1
        label("Checksum seed")
        choice(self.seed, list(SEEDS), lambda: self.controller.set("seed", SEEDS[self.seed.get()]))
        row += 1
        buttons = ttk.Frame(frame)
        buttons.grid(row=row, column=0, columnspan=2, sticky="ew", pady=(10, 0))
        for i, (text, command) in enumerate(
            [
                ("Off", self.turn_off),
                ("Test pulse", lambda: self.controller.send_once("pulse")),
                ("Resend", lambda: self.controller.send_once("resend")),
                ("Unlock buttons", lambda: self.controller.send_once("unlock")),
            ]
        ):
            buttons.columnconfigure(i, weight=1)
            ttk.Button(buttons, text=text, command=command).grid(row=0, column=i, sticky="ew", padx=2)

    # What the user does

    def list_ports(self) -> None:
        self.port_box.configure(values=[AUTO_PORT, *port_names()])

    def port_changed(self) -> None:
        port = self.port.get()
        self.controller.set_port(None if port == AUTO_PORT else port)

    def pick_color(self) -> None:
        _rgb, picked = colorchooser.askcolor(f"#{self.color}", title="Light stick color", parent=self.root)
        if picked:
            self.use_color(picked.removeprefix("#").lower())

    def use_color(self, color: str) -> None:
        self.stop_shows()
        self.color = color
        self.on = True
        self.show_swatch()
        self.send_color()

    def turn_off(self) -> None:
        self.stop_shows()
        self.on = False
        self.show_swatch()
        self.controller.set_color("000000")

    def follow_changed(self) -> None:
        if self.follow.get():
            self.stop_rave()
        self.update_follower()
        # Back to the picked color, or keep the last one if none was picked.
        self.show_swatch()
        self.send_color()

    def rave_changed(self) -> None:
        if self.rave.get():
            self.stop_shows()
            self.rave.set(True)
            self.next_rave_color()
        else:
            self.stop_rave()
            self.show_swatch()
            self.send_color()

    def url_changed(self) -> None:
        try:
            url = check_url(self.url.get())
        except ValueError as err:
            self.lamp_status.set(str(err))
            return
        self.url.set(url)
        if url != self.used_url:
            self.used_url = url
            self.lamp_status.set("")
            self.update_follower()

    # What follows from it

    def stop_shows(self) -> None:
        self.stop_rave()
        self.follow.set(False)
        self.update_follower()

    def stop_rave(self) -> None:
        self.rave.set(False)
        self.rave_color = None
        if self.rave_timer is not None:
            self.root.after_cancel(self.rave_timer)
            self.rave_timer = None

    def next_rave_color(self) -> None:
        self.rave_timer = self.root.after(RAVE_MS, self.next_rave_color)
        # The presets are easy to tell apart, also with 16 colors.
        self.rave_color = random.choice([color for color in PRESETS if color != self.rave_color])
        self.show_swatch()
        self.send_color()

    def update_follower(self) -> None:
        """Starts or stops reading the lamp, also after a new address."""
        if self.follower is not None:
            self.follower.stop()
            self.follower = None
        self.lamp_color = None
        if not self.follow.get():
            self.lamp_status.set("")
            return
        self.lamp_status.set("Connecting")
        news = self.lamp_news
        follower = LampFollower(
            self.used_url,
            lambda state: news.put((follower, state)),
            lambda problem: news.put((follower, problem)),
        )
        self.follower = follower
        follower.start()

    def send_color(self, *, changing: bool = False) -> None:
        brightness = self.brightness.get() / 100
        if self.rave_color is not None:
            rgb = tuple(bytes.fromhex(self.rave_color))
            self.controller.set_color(to_hex(rgb, brightness), changing=True)
        elif self.lamp_color is not None:
            self.controller.set_color(to_hex(self.lamp_color, brightness), changing=True)
        elif self.on and not self.follow.get():
            rgb = tuple(bytes.fromhex(self.color))
            self.controller.set_color(to_hex(rgb, brightness), changing=changing)

    def show_swatch(self) -> None:
        color, label = self.color, "Choose a color"
        if self.rave_color is not None:
            color, label = self.rave_color, "Rave"
        elif self.lamp_color is not None:
            color, label = to_hex(self.lamp_color), "From the lava lamp"
        red, green, blue = bytes.fromhex(color)
        text = "black" if red * 0.3 + green * 0.59 + blue * 0.11 > 140 else "white"
        self.swatch.configure(
            background=f"#{color}",
            foreground=text,
            text=label,
        )

    def poll(self) -> None:
        self.status.set(self.controller.status)
        changed = False
        while not self.lamp_news.empty():
            follower, news = self.lamp_news.get()
            if follower is not self.follower:
                continue  # from before it was switched off
            if isinstance(news, str):
                self.lamp_status.set(news)
                continue
            self.lamp_color = news.rgb
            self.lamp_status.set(f"{news.hex}" if news.live else f"{news.hex}, the lamp is not live")
            changed = True
        if changed:
            self.show_swatch()
            self.send_color()
        self.root.after(50, self.poll)

    def close(self) -> None:
        settings = {
            "color": self.color,
            "brightness": self.brightness.get(),
            "effect": self.effect.get(),
            "mode": self.mode.get(),
            "seed": self.seed.get(),
            "follow": self.follow.get(),
            "url": self.used_url,
        }
        try:
            self.path.parent.mkdir(parents=True, exist_ok=True)
            self.path.write_text(json.dumps(settings, indent=2), encoding="utf-8")
        except OSError as err:
            print(f"Cannot save the settings: {err}", file=sys.stderr)
        self.stop_rave()
        if self.follower is not None:
            self.follower.stop()
        self.root.destroy()


def open_root() -> tk.Tk:
    # Some other programs set this for the whole computer, to a folder that is no
    # use to Python. Then no window can open.
    tcl = os.environ.get("TCL_LIBRARY")
    if tcl and not (Path(tcl) / "init.tcl").exists():
        del os.environ["TCL_LIBRARY"]
    # The class is the name of the program in Linux taskbars.
    return tk.Tk(className="Light Sticks")


def set_icon(root: tk.Tk) -> None:
    """Windows and Linux use the sizes that fit best, macOS the first one."""
    files = (Path(__file__).parent / "icon").glob("*.png")
    images = [tk.PhotoImage(master=root, file=file) for file in files]
    root.iconphoto(True, *sorted(images, key=lambda image: -image.width()))


def run_window(port: str | None) -> None:
    if sys.platform == "win32":
        import ctypes

        # Without this, Windows shows a blurry window on scaled displays.
        ctypes.windll.shcore.SetProcessDpiAwareness(1)
        # Without this, the taskbar shows the icon of Python.
        ctypes.windll.shell32.SetCurrentProcessExplicitAppUserModelID("light-stick.window")
    controller = Controller(port)
    root = open_root()
    set_icon(root)
    Window(root, controller, settings_path())
    controller.start()
    root.mainloop()
    controller.stop()
