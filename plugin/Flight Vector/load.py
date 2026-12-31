"""Flight Vector - EDMC plugin entry point.

Reads ED-UP's inertial telemetry from named shared memory and draws a
transparent, click-through prograde/retrograde overlay over Elite's client.
"""

from __future__ import annotations

import json
import os
import threading
import time

try:
    from .telemetry import TelemetryReader
    from .overlay import Overlay
    from .flight_state import FlightState
    from .planet_up import PlanetUpProbe
except ImportError:
    from telemetry import TelemetryReader
    from overlay import Overlay
    from flight_state import FlightState
    from planet_up import PlanetUpProbe

PLUGIN_NAME = "Flight Vector"
VERSION = "0.2.0"
DEFAULTS = {
    "enabled": True,
    "retrograde": True,
    # Elite's default HUD orange.
    "color": "#FF7100",
    "size": 14,
    "thickness": 2,
    "opacity": 0.6,
    "deadzone": 10.0,
    # Off: Flight Vector draws the arrow in its own window. On: through EDMC Modern Overlay, if that is installed.
    "use_modern_overlay": False,
    "show_marker": False,
    # What is drawn: "arrow" (the 3D heading arrow), "markers" (prograde and retrograde markers where the ship is actually going, and
    # where it came from, on the game's view), or "both". Replaces show_arrow / show_marker.
    "indicator": "arrow",
    # The 3D heading arrow, centred by percent of the game window over the own-ship hologram (measured on a 3440x1440
    # cockpit, 2026-12-05), seen from behind the ship (yaw 0: straight ahead points up the screen, into the distance;
    # -90 would be from the ship's right) and looking down by the tilt. Needs ED-UP's view direction (flag bit 9).
    "show_arrow": True,
    "arrow_x": 62.5,
    "arrow_y": 73.0,
    "arrow_size": 190,
    "arrow_yaw": -10.0,
    "arrow_tilt": 35.0,
    # "dart": a faceted dart with chevrons trailing behind it (holo.py), the default since 2026-12-31.
    "arrow_style": "dart",      # "tube": a round shaft and cone ; "chevron": the Elite HUD chevron; "flat": the flat arrow
    # "holo": tapered blades through a broken ring, matching the dart;
    # "hud": the Elite HUD markers (broken-ring prograde, ring with an X and diagonal ticks for retrograde);
    # "classic": the earlier circle with three ticks / circle with an X.
    "marker_style": "holo",
    # Experimental: log an estimate of the planet's "up" while near a planet (for a possible attitude indicator). Off by default.
    "log_planet_up": False,    # "tube": a round shaft and cone; "flat": the flat arrow
    # Keep the arrow on the hologram as the game swings the camera about the cockpit (needs ED-UP's version 2 exporter), with the
    # hologram taken to be this far from the eye (metres).
    "lock_to_cockpit": True,
    "cockpit_depth": 0.9,
    # The arrow eases from the base colour to green while speeding up and red while slowing down.
    "accel_colors": True,
    "accel_color_up": "#30E040",
    "accel_color_down": "#FF3030",
    # 0 = raw, 1 = heaviest (0.5 s time constant).
    "smoothing": 0.6,
    "prefs_version": 9,
    "options_geometry": [],   # the Options window's [width, height, x, y]
}

# Settings each version changed the meaning or default of: saved values from before it are dropped, not kept.
_RESET_IN = {
    2: ("retrograde", "color", "use_modern_overlay", "show_marker", "arrow_x", "arrow_y", "arrow_size",
        "arrow_tilt", "smoothing"),
    3: ("arrow_yaw", "arrow_tilt"),   # v2 viewed from the ship's right, so forward pointed left
    4: ("arrow_tilt",),               # the flat arrow reads best from a lower view
    5: ("opacity", "arrow_size"),     # lighter, and nearer (larger)
    6: ("arrow_size", "arrow_y", "arrow_yaw"),   # back to the earlier size, up a little, turned a little left onto the hologram
    7: ("arrow_style",),   # the Elite HUD chevron becomes the default arrow; tube and flat stay available in the options
    8: ("arrow_style",),   # back to the tube arrow as the default (the chevron stays selectable)
    9: ("arrow_style", "marker_style", "arrow_tilt"),   # the dart and its markers; straight ahead reads best from a little higher
}

_reader: TelemetryReader | None = None
_overlay: Overlay | None = None
_prefs: dict = dict(DEFAULTS)
_state = {"docked": False, "menu": False}
_stop = threading.Event()
_poll_thread: threading.Thread | None = None
_latest = {"frame": None, "at": 0.0}
_lock = threading.Lock()
_plugin_dir = ""
_logger = None
_prefs_vars = None
_flight = FlightState()   # from EDMC's Status.json updates: shown only in normal-space flight
_planet = PlanetUpProbe(lambda message: _log(message))   # logging only: the planet's "up" for a possible attitude ball
_planet_lock = threading.Lock()
_planet_last = {"frame": None}


def _log(message: str) -> None:
    if _logger:
        try:
            _logger(message)
        except Exception:
            pass


def _config_path() -> str:
    return os.path.join(_plugin_dir or os.path.dirname(__file__), "flight_vector.json")


def _load_prefs() -> None:
    global _prefs
    _prefs = dict(DEFAULTS)
    try:
        with open(_config_path(), "r", encoding="utf-8") as handle:
            saved = json.load(handle)
        version = int(saved.get("prefs_version", 1))
        for since, keys in _RESET_IN.items():
            if version < since:
                for key in keys:
                    saved.pop(key, None)
        if "indicator" not in saved:   # from the older separate boxes
            arrow = bool(saved.get("show_arrow", True))
            markers = bool(saved.get("show_marker", False))
            saved["indicator"] = "both" if arrow and markers else "markers" if markers else "arrow"
        saved["prefs_version"] = DEFAULTS["prefs_version"]
        for key in DEFAULTS:
            if key in saved:
                _prefs[key] = type(DEFAULTS[key])(saved[key])
    except Exception:
        pass


def _save_prefs() -> None:
    try:
        with open(_config_path(), "w", encoding="utf-8") as handle:
            json.dump(_prefs, handle, indent=2)
    except Exception:
        pass


def _poll() -> None:
    assert _reader is not None
    while not _stop.is_set():
        frame = _reader.read()
        now = time.monotonic()
        if frame is not None:
            with _lock:
                _latest["frame"] = frame
                _latest["at"] = now - frame.age_seconds
            if frame.frame != _planet_last["frame"]:
                _planet_last["frame"] = frame.frame
                try:
                    with _planet_lock:
                        _planet.note_frame(frame)
                except Exception:
                    pass
        else:
            with _lock:
                if now - _latest["at"] > 1.5:
                    _latest["frame"] = None
        _stop.wait(1.0 / 90.0)


def _current_frame():
    with _lock:
        frame = _latest["frame"]
        at = _latest["at"]
    # 1.25 s, not 0.5. A rejected camera used to publish nothing for about half a second (and sometimes a full second);
    # the overlay counted that as no-frame and hid. The DLL now repeats the last frame, and this grace covers one gap
    # the repeat does not.
    if frame is None or time.monotonic() - at > 1.25:
        return None
    return frame


def plugin_start3(plugin_dir: str) -> str:
    global _reader, _overlay, _plugin_dir, _poll_thread, _logger
    _plugin_dir = plugin_dir
    _stop.clear()
    _load_prefs()

    try:
        import logging

        # EDMC only routes a plugin's records under its own logger tree: "<appname>.<plugin folder name>".
        try:
            from config import appname  # type: ignore
        except Exception:
            appname = "EDMarketConnector"
        _logger = logging.getLogger(f"{appname}.{os.path.basename(os.path.dirname(os.path.abspath(__file__)))}").info
    except Exception:
        _logger = None

    _reader = TelemetryReader()
    _poll_thread = threading.Thread(target=_poll, name="FlightVectorPoll", daemon=True)
    _poll_thread.start()

    sink = None
    if _prefs.get("use_modern_overlay", False):
        try:
            try:
                from .modern_overlay import ModernOverlaySink
            except ImportError:
                from modern_overlay import ModernOverlaySink

            sink = ModernOverlaySink(plugin_dir, _log)
        except Exception as exc:
            _log(f"Modern Overlay backend unavailable: {exc!r}")
    _overlay = Overlay(
        _prefs,
        _current_frame,
        lambda: float(_prefs.get("deadzone", 10.0)),
        sink,
        _log,
        _flight.hidden_reason,
    )
    _overlay.start()
    _log(f"{PLUGIN_NAME} {VERSION} started; telemetry mapping: {_reader.name}")
    return PLUGIN_NAME


def plugin_app(parent):
    """A line in EDMC's main window: "Flight Vector", which opens its settings when clicked."""
    try:
        import tkinter as tk

        frame = tk.Frame(parent)
        label = tk.Label(frame, text=PLUGIN_NAME + "  \u2699", foreground="#888888", cursor="hand2")
        label.pack(side=tk.LEFT)
        label.bind("<Button-1>", lambda _e: _open_settings(parent))
        frame.bind("<Button-1>", lambda _e: _open_settings(parent))
        try:
            from theme import theme as _theme   # EDMC's theming, so the line matches its colours
            _theme.register(label)
        except Exception:
            pass
        return frame
    except Exception:
        return None


_options = None


def _open_settings(widget) -> None:
    """Flight Vector's own Options window (options_window.py), like Beep Beep's: not EDMC's Settings."""
    global _options
    try:
        if _options is None:
            try:
                from .options_window import OptionsWindow
            except ImportError:
                from options_window import OptionsWindow
            _options = OptionsWindow(_prefs, DEFAULTS, _save_prefs, _preview, _log)
        _options.open(widget)
    except Exception as exc:
        _log("could not open the options window: %r" % (exc,))


# The settings that move or reshape the arrow apply while the slider moves (with the preview button, the arrow can be placed by eye).


def _preview(seconds: float = 20.0) -> None:
    if _overlay is not None:
        import time as _time
        _overlay.preview_until = _time.monotonic() + seconds


def prefs_changed(cmdr, is_beta) -> None:
    """EDMC's Settings closed: Flight Vector keeps its options in its own window (click its line in EDMC's main window)."""
    _save_prefs()


def journal_entry(cmdr, is_beta, system, station, entry, state) -> None:
    """Journal events from EDMC: which vehicle is being flown (the Nomad and other ship-launched vessels set the same "in SRV"
    status flag as ground SRVs; see flight_state.py)."""
    before = _flight.hidden_reason()
    _flight.note_journal(entry)
    after = _flight.hidden_reason()
    if after != before:
        _log(f"flight state: {after or 'flying'} (after {entry.get('event')})")


def dashboard_entry(cmdr, is_beta, entry: dict) -> None:
    """Status.json from EDMC: decides whether the ship is in normal-space flight (see flight_state.py)."""
    before = _flight.hidden_reason()
    _flight.update(entry)
    if _prefs.get("log_planet_up", False):
        try:
            with _planet_lock:
                _planet.note_status(entry)
        except Exception:
            pass
    after = _flight.hidden_reason()
    if after != before:
        _log(f"flight state: {after or 'flying'}")


def plugin_stop() -> None:
    global _overlay, _reader, _poll_thread
    _stop.set()
    if _overlay is not None:
        _overlay.stop()
        _overlay = None
    if _poll_thread is not None and _poll_thread.is_alive():
        _poll_thread.join(timeout=1)
        _poll_thread = None
    if _reader is not None:
        _reader.close()
        _reader = None
