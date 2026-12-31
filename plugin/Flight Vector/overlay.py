"""Borderless, transparent, click-through Flight Vector overlay.

Uses only ctypes + Win32 GDI. No tkinter window, no external packages.
The window never activates and never receives mouse input.
"""

from __future__ import annotations

import ctypes
import math
import threading
import time
from ctypes import wintypes

from telemetry import (
    FLAG_DOCKED,
    FLAG_MENU,
    FLAG_PROGRADE_VALID,
    FLAG_RETROGRADE_VALID,
    FLAG_SPEED_METRES_PER_SECOND,
)

import arrow_scene
from accel_color import AccelColor
from cockpit_lock import CockpitLock
from flight_state import dip_hides, is_below_deadzone
from modern_overlay import MAX_SMOOTHING_TAU, Smoother

try:  # the native window needs GDI+; if it cannot load, the plugin still runs (Modern Overlay or nothing)
    from native_arrow import NativeArrowWindow, NativeMarkerWindow
except Exception:  # pragma: no cover - Windows only
    NativeArrowWindow = NativeMarkerWindow = None

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

WS_POPUP = 0x80000000
WS_EX_LAYERED = 0x00080000
WS_EX_TRANSPARENT = 0x00000020
WS_EX_NOACTIVATE = 0x08000000
WS_EX_TOOLWINDOW = 0x00000080
WS_EX_TOPMOST = 0x00000008
CS_HREDRAW = 0x0002
CS_VREDRAW = 0x0001
LWA_COLORKEY = 0x0001
LWA_ALPHA = 0x0002
PM_REMOVE = 0x0001
SWP_NOACTIVATE = 0x0010
SWP_SHOWWINDOW = 0x0040  # the window is created hidden (WS_POPUP without WS_VISIBLE): this is what shows it
SWP_NOZORDER = 0x0004
HWND_TOPMOST = ctypes.c_void_p(-1)

WNDPROC = ctypes.WINFUNCTYPE(
    ctypes.c_longlong, wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM
)


class WNDCLASSEXW(ctypes.Structure):
    _fields_ = [
        ("cbSize", wintypes.UINT),
        ("style", wintypes.UINT),
        ("lpfnWndProc", WNDPROC),
        ("cbClsExtra", ctypes.c_int),
        ("cbWndExtra", ctypes.c_int),
        ("hInstance", wintypes.HINSTANCE),
        ("hIcon", wintypes.HICON),
        ("hCursor", wintypes.HANDLE),  # HCURSOR missing in some Python builds
        ("hbrBackground", wintypes.HBRUSH),
        ("lpszMenuName", wintypes.LPCWSTR),
        ("lpszClassName", wintypes.LPCWSTR),
        ("hIconSm", wintypes.HICON),
    ]


class RECT(ctypes.Structure):
    _fields_ = [
        ("left", ctypes.c_long),
        ("top", ctypes.c_long),
        ("right", ctypes.c_long),
        ("bottom", ctypes.c_long),
    ]


class POINT(ctypes.Structure):
    _fields_ = [("x", ctypes.c_long), ("y", ctypes.c_long)]


class MSG(ctypes.Structure):
    _fields_ = [
        ("hwnd", wintypes.HWND),
        ("message", wintypes.UINT),
        ("wParam", wintypes.WPARAM),
        ("lParam", wintypes.LPARAM),
        ("time", wintypes.DWORD),
        ("pt", POINT),
    ]


user32.RegisterClassExW.argtypes = [ctypes.POINTER(WNDCLASSEXW)]
user32.RegisterClassExW.restype = wintypes.ATOM
user32.CreateWindowExW.argtypes = [
    wintypes.DWORD, wintypes.LPCWSTR, wintypes.LPCWSTR, wintypes.DWORD,
    ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
    wintypes.HWND, wintypes.HMENU, wintypes.HINSTANCE, wintypes.LPVOID,
]
user32.CreateWindowExW.restype = wintypes.HWND
user32.SetLayeredWindowAttributes.argtypes = [
    wintypes.HWND, wintypes.COLORREF, wintypes.BYTE, wintypes.DWORD
]
user32.SetLayeredWindowAttributes.restype = wintypes.BOOL
user32.PeekMessageW.argtypes = [
    ctypes.POINTER(MSG), wintypes.HWND, wintypes.UINT, wintypes.UINT, wintypes.UINT
]
user32.PeekMessageW.restype = wintypes.BOOL
user32.EnumWindows.argtypes = [WNDPROC, wintypes.LPARAM]
user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(RECT)]
user32.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(POINT)]
user32.GetForegroundWindow.restype = wintypes.HWND
user32.FindWindowW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR]
user32.FindWindowW.restype = wintypes.HWND
kernel32.GetModuleHandleW.argtypes = [wintypes.LPCWSTR]
kernel32.GetModuleHandleW.restype = wintypes.HINSTANCE
user32.LoadCursorW.argtypes = [wintypes.HINSTANCE, ctypes.c_void_p]
user32.LoadCursorW.restype = wintypes.HANDLE
user32.BeginPaint.argtypes = [wintypes.HWND, wintypes.LPVOID]
user32.BeginPaint.restype = wintypes.HDC
user32.EndPaint.argtypes = [wintypes.HWND, wintypes.LPVOID]
user32.DestroyWindow.argtypes = [wintypes.HWND]
user32.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]
user32.SetWindowPos.argtypes = [
    wintypes.HWND, wintypes.HWND, ctypes.c_int, ctypes.c_int,
    ctypes.c_int, ctypes.c_int, wintypes.UINT,
]
user32.InvalidateRect.argtypes = [wintypes.HWND, wintypes.LPVOID, wintypes.BOOL]
user32.DefWindowProcW.argtypes = [
    wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM
]
user32.DefWindowProcW.restype = ctypes.c_longlong
user32.TranslateMessage.argtypes = [ctypes.POINTER(MSG)]
user32.DispatchMessageW.argtypes = [ctypes.POINTER(MSG)]

gdi32.CreatePen.argtypes = [ctypes.c_int, ctypes.c_uint, wintypes.COLORREF]
gdi32.CreatePen.restype = wintypes.HPEN
gdi32.CreateSolidBrush.argtypes = [wintypes.COLORREF]
gdi32.CreateSolidBrush.restype = wintypes.HBRUSH
gdi32.SelectObject.argtypes = [wintypes.HDC, wintypes.HGDIOBJ]
gdi32.SelectObject.restype = wintypes.HGDIOBJ
gdi32.DeleteObject.argtypes = [wintypes.HGDIOBJ]
gdi32.GetStockObject.argtypes = [ctypes.c_int]
gdi32.GetStockObject.restype = wintypes.HGDIOBJ
gdi32.Ellipse.argtypes = [wintypes.HDC, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int]
gdi32.MoveToEx.argtypes = [wintypes.HDC, ctypes.c_int, ctypes.c_int, ctypes.c_void_p]
gdi32.LineTo.argtypes = [wintypes.HDC, ctypes.c_int, ctypes.c_int]
user32.FillRect.argtypes = [wintypes.HDC, ctypes.c_void_p, wintypes.HBRUSH]


def _colorref(hex_color: str) -> int:
    """Convert '#RRGGBB' to a Win32 COLORREF (0x00BBGGRR)."""
    s = (hex_color or "#FF8800").lstrip("#")
    if len(s) != 6:
        s = "FF8800"
    try:
        r, g, b = int(s[0:2], 16), int(s[2:4], 16), int(s[4:6], 16)
    except ValueError:
        r, g, b = 255, 136, 0
    return (b << 16) | (g << 8) | r


def find_elite_window() -> wintypes.HWND | None:
    """Find the Elite client window by its known title or window class."""
    hwnd = user32.FindWindowW(None, "Elite - Dangerous (CLIENT)")
    if hwnd:
        return hwnd
    hwnd = user32.FindWindowW("FrontierDevelopmentsAppWinClass", None)
    return hwnd or None


def _is_foreground(hwnd) -> bool:
    return user32.GetForegroundWindow() == hwnd


user32.IsIconic.argtypes = [wintypes.HWND]
user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]


def _foreground_title() -> str:
    hwnd = user32.GetForegroundWindow()
    if not hwnd:
        return ""
    buf = ctypes.create_unicode_buffer(128)
    user32.GetWindowTextW(hwnd, buf, 128)
    return buf.value


def indicators(prefs) -> tuple:
    """(heading arrow, prograde marker, retrograde marker) from the settings' indicator choice: "arrow", "markers" or "both"; the
    retrograde marker goes with the markers when its own box is ticked."""
    choice = str(prefs.get("indicator", "arrow"))
    arrow = choice in ("arrow", "both")
    markers = choice in ("markers", "both")
    return arrow, markers, markers and bool(prefs.get("retrograde", True))


class Overlay:
    """Runs its own Win32 thread and message loop. Safe to stop from EDMC."""

    def __init__(self, prefs, get_frame, deadzone_getter, sink=None, log=None, hidden_reason=None):
        self.prefs = prefs
        self.get_frame = get_frame
        self.deadzone_getter = deadzone_getter
        # modern_overlay.ModernOverlaySink: when Modern Overlay is installed the markers go there and this window stays hidden.
        self.sink = sink if (sink is not None and getattr(sink, "available", False)) else None
        self._log = log or (lambda _m: None)
        # flight_state.FlightState.hidden_reason: "" in normal-space flight, otherwise why the arrow is hidden.
        self._hidden_reason = hidden_reason or (lambda: "")
        self._native = None                     # NativeArrowWindow, made on this thread when first needed
        self._native_failed = False
        self._markers = {}                      # "pro" / "retro": NativeMarkerWindow, made on this thread when first needed
        self._view_smooth = Smoother()
        self._cockpit = CockpitLock()          # version 2 telemetry: keeps the arrow on the hologram through the cockpit swing
        # 0.1 s: the cockpit swing is slow, while the packed rotation it is read from wobbles about half a degree frame to frame
        # (about 9 px on a 3440-wide screen), which a shorter time constant passed through as bouncing (flown 2026-12-05).
        self._shift_smooth = Smoother(tau=0.1)
        self._locked_frames = 0
        self._accel = AccelColor()             # the arrow's colour from speeding up / slowing down
        self._accel_frame = None
        self._color = "#FF7100"
        # Placement preview (the settings tab's button): until then the arrow is drawn over the Elite window whatever the game is
        # doing and whichever window is in front, pointing straight ahead when there is no telemetry, so it can be placed.
        self.preview_until = 0.0
        self._stats: dict = {}
        self._stats_at = time.monotonic()
        self._error_at = 0.0
        self._below_since = None            # when the current spell under the speed threshold began
        self._cruise_speed = None           # last speed while the indicator was up and clearly above the threshold
        self._was_shown = False
        self._logged_hide = None            # reason already logged for this hide, so a spell logs once
        self._stop = threading.Event()
        self._thread: threading.Thread | None = None
        self._hwnd = None
        self._state: dict = {}
        self._lock = threading.Lock()
        self._wndproc_ref = WNDPROC(self._wndproc)  # keep alive

    def start(self) -> None:
        if self._thread and self._thread.is_alive():
            return
        self._stop.clear()
        self._thread = threading.Thread(target=self._run, name="FlightVectorOverlay", daemon=True)
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        if self._thread and self._thread.is_alive():
            self._thread.join(timeout=2)

    def _wndproc(self, hwnd, msg, wparam, lparam):
        if msg == 0x000F:  # WM_PAINT
            # PAINTSTRUCT is larger than 64 bytes on x64; overallowing avoids
            # a heap overrun from BeginPaint.
            ps = ctypes.create_string_buffer(128)
            hdc = user32.BeginPaint(hwnd, ps)
            self._draw(hdc)
            user32.EndPaint(hwnd, ps)
            return 0
        if msg == 0x0014:  # WM_ERASEBKGND - nothing to erase
            return 1
        if msg == 0x0002:  # WM_DESTROY
            user32.PostQuitMessage(0)
            return 0
        return user32.DefWindowProcW(hwnd, msg, wparam, lparam)

    def _run(self) -> None:
        hinst = kernel32.GetModuleHandleW(None)
        class_name = "FlightVectorOverlayClass"
        wc = WNDCLASSEXW()
        wc.cbSize = ctypes.sizeof(WNDCLASSEXW)
        wc.style = CS_HREDRAW | CS_VREDRAW
        wc.lpfnWndProc = self._wndproc_ref
        wc.hInstance = hinst
        wc.hCursor = user32.LoadCursorW(None, ctypes.c_void_p(325))  # IDC_ARROW
        wc.hbrBackground = None  # WM_ERASEBKGND is handled in the window proc
        wc.lpszClassName = class_name
        atom = user32.RegisterClassExW(ctypes.byref(wc))
        if not atom:
            return

        hwnd = user32.CreateWindowExW(
            WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
            class_name,
            "Flight Vector",
            WS_POPUP,
            0, 0, 1, 1,
            None, None, hinst, None,
        )
        if not hwnd:
            return
        self._hwnd = hwnd
        # Black pixels are the color key; alpha is the global opacity.
        user32.SetLayeredWindowAttributes(hwnd, 0x000000, 255, LWA_COLORKEY | LWA_ALPHA)

        msg = MSG()
        while not self._stop.is_set():
            while user32.PeekMessageW(ctypes.byref(msg), None, 0, 0, PM_REMOVE):
                user32.TranslateMessage(ctypes.byref(msg))
                user32.DispatchMessageW(ctypes.byref(msg))
            try:
                self._tick()
            except Exception:
                now = time.monotonic()
                if now - self._error_at > 30.0:
                    self._error_at = now
                    import traceback
                    self._log("overlay tick failed: " + traceback.format_exc().replace("\n", " | "))
            time.sleep(0.012)

        if self._native is not None:
            self._native.close()
            self._native = None
        for win in self._markers.values():
            try:
                win.close()
            except Exception:
                pass
        self._markers = {}
        if self._hwnd:
            user32.DestroyWindow(self._hwnd)
        self._hwnd = None

    def _note(self, reason: str, frame) -> None:
        """Count why each tick showed or hid the markers; one log line every 5 s."""
        self._stats[reason] = self._stats.get(reason, 0) + 1
        now = time.monotonic()
        if now - self._stats_at < 5.0:
            return
        parts = " ".join("%s=%d" % kv for kv in sorted(self._stats.items()))
        last = ("last frame=%d speed=%.1f flags=0x%03X pro=(%.3f,%.3f)" % (frame.frame, frame.speed, frame.flags, frame.prograde_u, frame.prograde_v)
                if frame is not None else "last frame=none")
        if self.sink is not None:
            backend = "modern-overlay route=%s sent=%d failed=%d" % (getattr(self.sink, "route", "") or "none-yet", self.sink.sent, self.sink.failed)
        else:
            backend = "native-arrow frames=%d errors=%d" % ((self._native.frames, self._native.errors) if self._native else (0, 0))
        cockpit = getattr(frame, "cockpit", None) if frame is not None else None
        backend += "; cockpit-lock=%s locked-frames=%d %s" % (
            "off" if not self.prefs.get("lock_to_cockpit", True) else ("no-pose (needs the v2 exporter)" if cockpit is None else "on"),
            self._locked_frames, self._cockpit.describe(cockpit))
        self._locked_frames = 0
        self._log("overlay 5s: %s; %s; deadzone=%.0f; backend=%s; foreground=%r" % (
            parts, last, float(self.deadzone_getter()), backend, _foreground_title()))
        self._stats = {}
        self._stats_at = now

    def _preview(self, prefs) -> bool:
        """Draw the arrow for placing it (the settings tab's preview). False when there is no Elite window to draw over."""
        elite = find_elite_window()
        if not elite or user32.IsIconic(elite):
            return False
        cr = RECT()
        if not user32.GetClientRect(elite, ctypes.byref(cr)):
            return False
        pt = POINT(0, 0)
        user32.ClientToScreen(elite, ctypes.byref(pt))
        rect = (pt.x, pt.y, cr.right - cr.left, cr.bottom - cr.top)
        frame = self.get_frame() if prefs.get("enabled", False) else None
        view = getattr(frame, "view_direction", None) if frame is not None else None
        view = view or (0.0, 0.0, 1.0)
        at = (float(prefs.get("arrow_x", 62.5)) / 100.0, float(prefs.get("arrow_y", 73.0)) / 100.0)
        self._color = str(prefs.get("color", "#FF7100"))
        if self.sink is not None:
            self.sink.show(prograde=None, retrograde=None, view=view, speed=0.0, metres=True, width=rect[2], height=rect[3],
                           color=self._color, radius_px=14, thickness_px=2, arrow_at=at,
                           arrow_px=max(20, int(prefs.get("arrow_size", 190))), arrow_view=self._arrow_view(),
                           marker_style=str(self.prefs.get("marker_style", "hud")),
                           smoothing=float(prefs.get("smoothing", 0.6)))
        else:
            user32.ShowWindow(self._hwnd, 0)
            self._show_native(view, rect, at)
        self._note("placement-preview", frame)
        return True

    def _tick(self) -> None:
        hwnd = self._hwnd
        if not hwnd:
            return
        prefs = self.prefs
        if time.monotonic() < self.preview_until and self._preview(prefs):
            return
        frame = self.get_frame() if prefs.get("enabled", False) else None

        show = False
        rect = None
        reason = "disabled" if not prefs.get("enabled", False) else "no-frame"
        if frame is not None:
            reason = "no-elite-window"
            # Modern Overlay decides itself when its window is over the game (as it does for every other plugin), so through it
            # the markers need only the Elite window to exist and not be minimised. Flight Vector's own window keeps the old
            # rule: Elite in front.
            debug_anywhere = bool(prefs.get("debug_ignore_focus", False)) or self.sink is not None
            elite = find_elite_window()
            if debug_anywhere and not elite and self.sink is None:
                rect = (0, 0, user32.GetSystemMetrics(0), user32.GetSystemMetrics(1))
            elif elite and user32.IsIconic(elite):
                reason = "elite-minimised"
            elif elite and not (_is_foreground(elite) or debug_anywhere):
                reason = "elite-not-in-front"
            elif elite and (_is_foreground(elite) or debug_anywhere):
                cr = RECT()
                if user32.GetClientRect(elite, ctypes.byref(cr)):
                    pt = POINT(0, 0)
                    user32.ClientToScreen(elite, ctypes.byref(pt))
                    rect = (pt.x, pt.y, cr.right - cr.left, cr.bottom - cr.top)
            if rect:
                docked = bool(frame.flags & FLAG_DOCKED)
                menu = bool(frame.flags & FLAG_MENU)
                deadzone = float(self.deadzone_getter())
                too_slow = is_below_deadzone(frame.speed, deadzone, self._was_shown)
                now = time.monotonic()
                if too_slow:
                    if self._below_since is None:
                        self._below_since = now
                    was_fast = self._cruise_speed is not None and self._cruise_speed > max(15.0, deadzone)
                    if not dip_hides(now - self._below_since, self._was_shown and was_fast,
                                     previous_speed=self._cruise_speed):
                        too_slow = False
                else:
                    self._below_since = None
                prograde_ok = bool(frame.flags & FLAG_PROGRADE_VALID)
                retro_ok = bool(frame.flags & FLAG_RETROGRADE_VALID)
                want_arrow, want_pro, want_retro = indicators(prefs)
                arrow_ok = want_arrow and getattr(frame, "view_direction", None) is not None
                prograde_ok = prograde_ok and want_pro
                retro_ok = retro_ok and want_retro
                game = self._hidden_reason()
                show = not game and not docked and not menu and not too_slow and (prograde_ok or retro_ok or arrow_ok)
                reason = ("shown" if show else "game-state:" + game if game else "docked-or-menu" if (docked or menu) else
                          "below-deadzone" if too_slow else "no-valid-marker")
                if show and frame.speed > max(15.0, deadzone):
                    self._cruise_speed = float(frame.speed)
                if self._was_shown and not show and self._cruise_speed is not None and self._cruise_speed > deadzone + 15.0:
                    if reason != self._logged_hide:
                        self._logged_hide = reason
                        self._log("hid while moving: reason=%s speed=%.1f deadzone=%.0f previous=%.1f" % (
                            reason, float(frame.speed), deadzone, self._cruise_speed))
                if show:
                    self._logged_hide = None
        if not (frame is not None and rect):
            # No frame, or no window to draw on: still say so once if we had been showing a real speed.
            if self._was_shown and not show and self._cruise_speed is not None and reason != self._logged_hide:
                self._logged_hide = reason
                self._log("hid while moving: reason=%s speed=%s deadzone=%.0f previous=%.1f" % (
                    reason, "none" if frame is None else "%.1f" % float(frame.speed),
                    float(self.deadzone_getter()), self._cruise_speed))
        self._was_shown = show
        self._note(reason, frame)
        self._color = self._arrow_color(frame if show else None)
        # Keep the hologram lock following the cockpit while the arrow is hidden (Elite in the background, a menu, below the deadzone),
        # so it does not have to start again from wherever the camera happens to be when the arrow comes back.
        cockpit = getattr(frame, "cockpit", None) if frame is not None else None
        if not show and cockpit is not None and prefs.get("lock_to_cockpit", True):
            self._cockpit.update(cockpit, time.monotonic())
            self._pose_at = time.monotonic()

        if self.sink is not None:
            user32.ShowWindow(hwnd, 0)  # SW_HIDE: Modern Overlay draws
            if show and rect:
                want_arrow, want_pro, want_retro = indicators(prefs)
                pro = ((frame.prograde_u, frame.prograde_v)
                       if want_pro and frame.flags & FLAG_PROGRADE_VALID else None)
                retro = ((frame.retrograde_u, frame.retrograde_v)
                         if want_retro and frame.flags & FLAG_RETROGRADE_VALID else None)
                view, arrow_at = self._arrow_inputs(frame)
                if not want_arrow:
                    view = None
                self.sink.show(prograde=pro, retrograde=retro, view=view, speed=frame.speed,
                               metres=bool(frame.flags & FLAG_SPEED_METRES_PER_SECOND),
                               width=rect[2], height=rect[3], color=self._color,
                               radius_px=max(4, int(prefs.get("size", 14))), thickness_px=max(1, int(prefs.get("thickness", 2))),
                               arrow_at=arrow_at, arrow_px=max(20, int(prefs.get("arrow_size", 190))),
                               arrow_view=self._arrow_view(),
                           marker_style=str(self.prefs.get("marker_style", "hud")),
                               smoothing=float(prefs.get("smoothing", 0.6)))
            else:
                self.sink.hide()
            return

        # Flight Vector's own arrow window.
        want_arrow, want_pro, want_retro = indicators(prefs)
        view, arrow_at = self._arrow_inputs(frame) if (show and rect and want_arrow) else (None, None)
        if view is not None:
            self._show_native(view, rect, arrow_at)
        else:
            self._view_smooth.reset()
            if self._native is not None:
                self._native.hide()
        # The prograde / retrograde markers, each in its own small window (the old full-screen colour-keyed window never showed).
        user32.ShowWindow(hwnd, 0)  # SW_HIDE
        pro_at = (frame.prograde_u, frame.prograde_v) if (show and rect and want_pro and frame.flags & FLAG_PROGRADE_VALID) else None
        retro_at = (frame.retrograde_u, frame.retrograde_v) if (show and rect and want_retro and frame.flags & FLAG_RETROGRADE_VALID) else None
        self._show_marker("pro", pro_at, rect, retro=False)
        self._show_marker("retro", retro_at, rect, retro=True)

    def _show_marker(self, key, at, rect, retro) -> None:
        win = self._markers.get(key)
        if at is None or rect is None or NativeMarkerWindow is None:
            if win is not None:
                win.hide()
            return
        x, y, w, h = rect
        if not (0.0 <= at[0] <= 1.0 and 0.0 <= at[1] <= 1.0):   # off the game's view
            if win is not None:
                win.hide()
            return
        if win is None:
            try:
                win = self._markers[key] = NativeMarkerWindow(self._log)
            except Exception as exc:
                self._log("marker window unavailable: %r" % (exc,))
                return
        prefs = self.prefs
        win.show_marker(x + w * at[0], y + h * at[1], max(4, int(prefs.get("size", 14))), max(1, int(prefs.get("thickness", 2))),
                        # The player's colour, easing to the slowing-down colour while braking. Colour only; opacity is unchanged.
                        retro, self._marker_color(), float(prefs.get("opacity", 0.6)),
                        str(prefs.get("marker_style", "hud")))

    def _arrow_inputs(self, frame):
        """(direction (right, up, forward) or None, (x, y) fractions of the game window): locked to the cockpit when the telemetry
        carries the cockpit pose and the setting is on, otherwise the camera-frame direction at the configured spot."""
        prefs = self.prefs
        ax = float(prefs.get("arrow_x", 62.5)) / 100.0
        ay = float(prefs.get("arrow_y", 73.0)) / 100.0
        view = getattr(frame, "view_direction", None)
        cockpit = getattr(frame, "cockpit", None)
        now = time.monotonic()
        if cockpit is None and prefs.get("lock_to_cockpit", True) and now - getattr(self, "_pose_at", 0.0) < 0.5:
            # A frame or two without the cockpit pose (the exporter lost the ship for a moment): hold the lock where it was rather
            # than starting it again, which made the arrow jump.
            du, dv = getattr(self, "_last_shift", (0.0, 0.0))
            return view, (ax + du, ay + dv)
        if cockpit is None:
            self._cockpit.reset()
            self._shift_smooth.reset()
            self._last_shift = (0.0, 0.0)
            return view, (ax, ay)
        if not prefs.get("lock_to_cockpit", True):
            # Fixed where the player put it: no following the hologram, but the direction is still the ship's (read through its
            # fixed rest axes), so the arrow does not swing with the cockpit sway either.
            self._shift_smooth.reset()
            self._last_shift = (0.0, 0.0)
            ship = getattr(frame, "ship_direction", None)
            if ship is not None and self._cockpit.update(cockpit, now):
                view = self._cockpit.direction(ship) or view
            return view, (ax, ay)
        self._pose_at = now
        good = self._cockpit.update(cockpit, now)
        ship = getattr(frame, "ship_direction", None)
        if ship is not None:
            view = self._cockpit.direction(ship) or view
        shift = self._cockpit.shift(cockpit, ax, ay, float(prefs.get("cockpit_depth", 0.9))) if good else None
        if shift is not None:
            self._last_shift = self._shift_smooth.update(shift, now)
            self._locked_frames += 1
        # A refused frame keeps the last good shift rather than snapping the arrow back to its rest spot.
        du, dv = getattr(self, "_last_shift", (0.0, 0.0))
        return view, (ax + du, ay + dv)

    def _marker_color(self) -> str:
        """The prograde and retrograde markers' colour: the player's colour while holding speed or speeding up, easing to the
        slowing-down colour while braking. Only the colour changes. Hysteresis (on at -4 m/s^2, off above -2 m/s^2) and a
        0.3 s blend either way keep it from flickering at the threshold."""
        from accel_color import parse_hex, to_hex
        prefs = self.prefs
        base = str(prefs.get("color", "#FF7100"))
        now = time.monotonic()
        st = getattr(self, "_marker_tint", None)
        if st is None or now - st["at"] > 1.0:
            st = self._marker_tint = {"at": now, "t": 0.0, "braking": False}
        dt = max(0.0, now - st["at"])
        st["at"] = now
        if not prefs.get("accel_colors", True):
            st["braking"] = False
            st["t"] = 0.0
            return base
        accel_obj = getattr(self, "_accel", None)
        a = float(getattr(accel_obj, "accel", 0.0) or 0.0)
        if st["braking"]:
            if a > -2.0:
                st["braking"] = False
        elif a <= -4.0:
            st["braking"] = True
        step = dt / 0.3
        st["t"] = min(1.0, st["t"] + step) if st["braking"] else max(0.0, st["t"] - step)
        t = st["t"]
        if t <= 0.0:
            return base
        k = t * t * (3.0 - 2.0 * t)
        b = parse_hex(base)
        d = parse_hex(str(prefs.get("accel_color_down", "#FF3030")), (255.0, 48.0, 48.0))
        rgb = [b[i] + (d[i] - b[i]) * k for i in range(3)]
        # Blending green to red directly dips in brightness; keep the brightest channel at the endpoints' level.
        peak = max(rgb)
        want = max(b) + (max(d) - max(b)) * k
        if 0.0 < peak < want:
            rgb = [c * want / peak for c in rgb]
        return to_hex(tuple(rgb))

    def _arrow_color(self, frame) -> str:
        """The arrow's colour: the base colour, easing to green while speeding up and red while slowing down (accel_color.py).
        Only a new telemetry frame is folded in, so ticks that re-read the same frame do not read as zero acceleration."""
        prefs = self.prefs
        base = str(prefs.get("color", "#FF7100"))
        if frame is None or not prefs.get("accel_colors", True):
            self._accel.reset()
            self._accel_frame = None
            return base
        if frame.frame != self._accel_frame:
            self._accel_frame = frame.frame
            return self._accel.update(float(frame.speed), time.monotonic(), base,
                                      str(prefs.get("accel_color_up", "#30E040")), str(prefs.get("accel_color_down", "#FF3030")))
        return self._color

    def _arrow_view(self) -> "arrow_scene.View":
        return arrow_scene.View(float(self.prefs.get("arrow_yaw", -10.0)), float(self.prefs.get("arrow_tilt", 25.0)),
                                style=str(self.prefs.get("arrow_style", "chevron")))

    def _show_native(self, view, rect, arrow_at) -> None:
        if self._native is None:
            if self._native_failed or NativeArrowWindow is None:
                return
            try:
                self._native = NativeArrowWindow(self._log)
            except Exception as exc:
                self._native_failed = True
                self._log("native arrow unavailable: %r" % (exc,))
                return
        prefs = self.prefs
        now = time.monotonic()
        self._view_smooth.tau = max(0.0, min(1.0, float(prefs.get("smoothing", 0.6)))) * MAX_SMOOTHING_TAU
        v = self._view_smooth.update(tuple(view), now)
        n = math.sqrt(sum(c * c for c in v)) or 1.0
        x, y, w, h = rect
        cx = x + w * arrow_at[0]
        cy = y + h * arrow_at[1]
        if not self._native.show(tuple(c / n for c in v), int(round(cx)), int(round(cy)),
                                 max(20, int(prefs.get("arrow_size", 190))), self._arrow_view(),
                                 self._color, float(prefs.get("opacity", 0.6))):
            self._native_failed = True
            self._native = None

    def _draw(self, hdc) -> None:
        with self._lock:
            state = dict(self._state)
        if not state.get("show"):
            return
        frame = state["frame"]
        w, h = state["w"], state["h"]
        prefs = self.prefs
        color = _colorref(self._color or prefs.get("color", "#FF7100"))
        radius = max(4, int(prefs.get("size", 14)))
        thickness = max(1, int(prefs.get("thickness", 2)))
        _arrow, show_pro, show_retro = indicators(prefs)

        pen = gdi32.CreatePen(0, thickness, color)  # PS_SOLID
        old_pen = gdi32.SelectObject(hdc, pen)

        # Clear to color key (black) so the window is fully transparent there.
        brush = gdi32.CreateSolidBrush(0x000000)
        old_brush = gdi32.SelectObject(hdc, brush)
        user32.FillRect(hdc, None, brush)
        gdi32.SelectObject(hdc, old_brush)
        gdi32.DeleteObject(brush)

        # Hollow circles: the DC's default brush is white, which filled them.
        hollow = gdi32.GetStockObject(5)   # NULL_BRUSH
        old_fill = gdi32.SelectObject(hdc, hollow)
        if show_pro and frame.flags & FLAG_PROGRADE_VALID:
            self._reticle(hdc, frame.prograde_u * w, frame.prograde_v * h, radius, retro=False)
        if show_retro and frame.flags & FLAG_RETROGRADE_VALID:
            self._reticle(hdc, frame.retrograde_u * w, frame.retrograde_v * h, radius, retro=True)
        gdi32.SelectObject(hdc, old_fill)

        gdi32.SelectObject(hdc, old_pen)
        gdi32.DeleteObject(pen)

    def _reticle(self, hdc, x: float, y: float, r: int, retro: bool) -> None:
        cx, cy = int(x), int(y)
        gdi32.Ellipse(hdc, cx - r, cy - r, cx + r, cy + r)
        for angle in (90, 210, 330):
            a = math.radians(angle)
            inner = r + 3
            outer = r + 10
            gdi32.MoveToEx(hdc, int(cx + inner * math.cos(a)), int(cy - inner * math.sin(a)), None)
            gdi32.LineTo(hdc, int(cx + outer * math.cos(a)), int(cy - outer * math.sin(a)))
        if retro:
            d = max(2, r - 3)
            gdi32.MoveToEx(hdc, cx - d, cy - d, None)
            gdi32.LineTo(hdc, cx + d, cy + d)
            gdi32.MoveToEx(hdc, cx + d, cy - d, None)
            gdi32.LineTo(hdc, cx - d, cy + d)
