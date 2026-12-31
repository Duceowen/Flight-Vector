"""Flight Vector's own Options window, opened from its line in EDMC's main window (not EDMC's Settings).

Behaves like Beep Beep's Options: one window at a time (a second click brings it forward), owned by EDMC's main window, raised in
front of it when opened, no modal grab (so closing EDMC still closes everything), its size and place remembered, EDMC's theme colours
(dark title bar too), a scrollable page, and every change applying and saving at once: there is no OK button.
"""

from __future__ import annotations

import sys
import tkinter as tk
from typing import Callable, Dict, Optional, Sequence, Tuple

try:
    from theme import theme as _edmc_theme   # EDMC's own module
except Exception:  # outside EDMC (tests)
    _edmc_theme = None

INDICATOR_CHOICES = (
    ("arrow", "Heading arrow"),
    ("markers", "Prograde / retrograde markers"),
    ("both", "Both"),
)
SHAPE_CHOICES = (
    ("dart", "Dart with chevrons"),
    ("chevron", "Elite HUD chevron"),
    ("tube", "Round (tube and cone)"),
    ("flat", "Flat"),
)
MARKER_STYLE_CHOICES = (
    ("holo", "Hologram (matches the dart)"),
    ("hud", "Elite HUD"),
    ("classic", "Classic (circle and ticks)"),
)
PLACEMENT_CHOICES = (
    ("hologram", "On the hologram (follows cockpit sway)"),
    ("fixed", "Fixed where I put it"),
)


def _palette() -> Dict[str, Optional[str]]:
    keys = ("background", "foreground", "activebackground", "activeforeground", "disabledforeground")
    out = {k: None for k in keys}
    current = getattr(_edmc_theme, "current", None) if _edmc_theme is not None else None
    if isinstance(current, dict):
        for k in keys:
            if current.get(k):
                out[k] = current[k]
    return out


class OptionsWindow:
    def __init__(self, prefs: dict, defaults: dict, save: Callable[[], None], preview: Callable[[], None],
                 log: Callable[[str], None] = lambda _m: None):
        self.prefs = prefs
        self.defaults = defaults
        self._save = save
        self._preview = preview
        self._log = log
        self.window: Optional[tk.Toplevel] = None
        self._save_after = None
        self._checks = []          # (canvas, items) of the drawn checkboxes, recoloured by the theme
        self._vars: Dict[str, tk.Variable] = {}

    # ---- opening -------------------------------------------------------------------------------------------------------------------

    def open(self, owner_widget) -> None:
        try:
            if self.window is not None and self.window.winfo_exists():
                self._raise(self.window)
                return
        except tk.TclError:
            pass
        owner = owner_widget.winfo_toplevel()
        win = tk.Toplevel(owner)
        self.window = win
        win.title("Flight Vector Options")
        win.transient(owner)
        self._restore_geometry(win)
        self._build(win)
        self._apply_theme(win)
        win.protocol("WM_DELETE_WINDOW", self.close)
        win.bind("<Configure>", self._on_configure)
        self._raise(win)

    def close(self) -> None:
        win = self.window
        if win is None:
            return
        self._remember_geometry(win)
        self._flush_save()
        self.window = None
        try:
            win.destroy()
        except tk.TclError:
            pass

    def _raise(self, win) -> None:
        """Windows maps a new window behind the focused one: lift it, briefly topmost, a few times while it appears. No grab and no
        forced focus (either one keeps EDMC from closing while this window is open)."""
        owner = win.master

        def attempt(left):
            try:
                if not win.winfo_exists():
                    return
                win.deiconify()
                keep = False
                try:
                    keep = bool(owner.wm_attributes("-topmost"))
                except tk.TclError:
                    pass
                win.wm_attributes("-topmost", True)
                win.lift()
                if not keep:
                    win.wm_attributes("-topmost", False)
                    win.lift()
            except tk.TclError:
                return
            if left > 0:
                win.after(60, lambda: attempt(left - 1))

        attempt(3)

    # ---- geometry ------------------------------------------------------------------------------------------------------------------

    def _restore_geometry(self, win) -> None:
        g = self.prefs.get("options_geometry")
        sw, sh = win.winfo_screenwidth(), win.winfo_screenheight()
        if isinstance(g, (list, tuple)) and len(g) == 4:
            w, h, x, y = (int(v) for v in g)
            if 200 <= w <= sw and 200 <= h <= sh and -50 <= x < sw - 50 and -50 <= y < sh - 50:
                win.geometry("%dx%d+%d+%d" % (w, h, x, y))
                return
        w, h = min(560, sw - 100), min(760, sh - 100)
        win.geometry("%dx%d+%d+%d" % (w, h, (sw - w) // 2, (sh - h) // 2))

    def _remember_geometry(self, win) -> None:
        try:
            if win.winfo_exists() and win.winfo_width() > 100:
                self.prefs["options_geometry"] = [win.winfo_width(), win.winfo_height(), win.winfo_x(), win.winfo_y()]
        except tk.TclError:
            pass

    def _on_configure(self, event) -> None:
        if self.window is not None and event.widget is self.window:
            self._remember_geometry(self.window)
            self._schedule_save()

    # ---- saving --------------------------------------------------------------------------------------------------------------------

    def _set(self, key, value) -> None:
        self.prefs[key] = value
        self._schedule_save()

    def _schedule_save(self) -> None:
        if self.window is None:
            return
        if self._save_after is not None:
            try:
                self.window.after_cancel(self._save_after)
            except tk.TclError:
                pass
        self._save_after = self.window.after(400, self._flush_save)

    def _flush_save(self) -> None:
        self._save_after = None
        try:
            self._save()
        except Exception as exc:
            self._log("options: saving failed: %r" % (exc,))

    # ---- page ----------------------------------------------------------------------------------------------------------------------

    def _build(self, win) -> None:
        win.grid_rowconfigure(0, weight=1)
        win.grid_columnconfigure(0, weight=1)
        canvas = tk.Canvas(win, highlightthickness=0, bd=0)
        bar = tk.Scrollbar(win, command=canvas.yview)
        canvas.configure(yscrollcommand=bar.set)
        canvas.grid(row=0, column=0, sticky="nsew")
        bar.grid(row=0, column=1, sticky="ns")
        footer = tk.Frame(win)
        footer.grid(row=1, column=0, columnspan=2, sticky="ew")
        tk.Label(footer, text="Changes apply and save as you make them.", anchor="w").pack(side=tk.LEFT, padx=8, pady=6)
        tk.Button(footer, text="Close", width=10, command=self.close).pack(side=tk.RIGHT, padx=8, pady=6)
        win.bind("<Escape>", lambda _e: self.close())
        page = tk.Frame(canvas)
        page.columnconfigure(1, weight=1)
        item = canvas.create_window((0, 0), window=page, anchor="nw")
        canvas.bind("<Configure>", lambda e: canvas.itemconfigure(item, width=e.width))
        page.bind("<Configure>", lambda _e: canvas.configure(scrollregion=canvas.bbox("all")))

        def wheel(event):
            try:
                canvas.yview_scroll(int(-event.delta / 120), "units")
            except tk.TclError:
                pass
        win.bind("<MouseWheel>", wheel)

        p, d = self.prefs, self.defaults
        r = 0
        r = self._section(page, r, "Display")
        r = self._check(page, r, "Show Flight Vector", "enabled")
        r, self._vars["indicator"] = self._choice(page, r, "Indicator", INDICATOR_CHOICES, str(p.get("indicator", "arrow")),
                                                  lambda v: self._set("indicator", v))
        r = self._check(page, r, "With the markers, also show the retrograde marker (where you came from)", "retrograde")
        r = self._check(page, r, "Colour by speed change (green speeding up, red slowing down)", "accel_colors")
        r = self._color(page, r, "Colour", "color")
        r = self._slider(page, r, "Opacity (%)", "opacity", 10, 100, scale=0.01)

        r = self._section(page, r, "Arrow placement")
        r, placement = self._choice(page, r, "Placement", PLACEMENT_CHOICES,
                                    "hologram" if p.get("lock_to_cockpit", True) else "fixed",
                                    lambda v: self._set("lock_to_cockpit", v == "hologram"))
        self._vars["placement"] = placement
        self._quiet = False

        def moved(_value):
            if not self._quiet and p.get("lock_to_cockpit", True):   # moved by hand: it sits where it is put
                self._set("lock_to_cockpit", False)
                placement.set(dict(PLACEMENT_CHOICES)["fixed"])
        r = self._slider(page, r, "Left / right (% of the game window)", "arrow_x", 0, 100, step=0.1, after=moved)
        r = self._slider(page, r, "Up / down (% of the game window)", "arrow_y", 0, 100, step=0.1, after=moved)
        r, self._vars["arrow_style"] = self._choice(page, r, "Shape", SHAPE_CHOICES, str(p.get("arrow_style", "dart")),
                                                    lambda v: self._set("arrow_style", v))
        r = self._slider(page, r, "Size (px)", "arrow_size", 40, 400)
        r = self._slider(page, r, "View angle (deg, 0 = from behind)", "arrow_yaw", -180, 180)
        r = self._slider(page, r, "View tilt (deg looking down)", "arrow_tilt", 0, 80)
        r = self._buttons(page, r, [("Show the arrow for 20 s to place it", self._preview),
                                    ("Put it back on the hologram", self._back_to_hologram)])
        r = self._hint(page, r, "With Elite in borderless or windowed mode the arrow shows over it while these sliders move it. "
                                "Moving it by hand switches placement to fixed. "
                                "You can also type a value into the box beside a slider and press Enter.")

        r = self._section(page, r, "Prograde / retrograde markers")
        r, self._vars["marker_style"] = self._choice(page, r, "Style", MARKER_STYLE_CHOICES,
                                                    str(p.get("marker_style", "holo")),
                                                    lambda v: self._set("marker_style", v))
        r = self._slider(page, r, "Marker size (px)", "size", 6, 40)
        r = self._slider(page, r, "Line thickness (px)", "thickness", 1, 6)

        r = self._section(page, r, "Behaviour")
        r = self._slider(page, r, "Hide below this speed (m/s)", "deadzone", 0, 500)
        r = self._slider(page, r, "Smoothing (%)", "smoothing", 0, 100, scale=0.01)
        r = self._check(page, r, "Draw through EDMC Modern Overlay instead (restart EDMC after changing)", "use_modern_overlay")
        r = self._hint(page, r, "Shown only in normal-space flight in your ship (not docked, landed, in supercruise or hyperspace, "
                                "or in an SRV), with Elite in front.")

    def _back_to_hologram(self) -> None:
        self._quiet = True
        try:
            for key in ("arrow_x", "arrow_y", "arrow_size", "arrow_yaw", "arrow_tilt"):
                var = self._vars.get(key)
                if var is not None:
                    var.set(self.defaults[key])
                self.prefs[key] = self.defaults[key]
            self._set("lock_to_cockpit", True)
            self._vars["placement"].set(dict(PLACEMENT_CHOICES)["hologram"])
        finally:
            self._quiet = False

    # ---- widgets -------------------------------------------------------------------------------------------------------------------

    def _section(self, page, row, text) -> int:
        label = tk.Label(page, text=text, anchor="w", font=("TkDefaultFont", 11, "bold"))
        label.grid(row=row, column=0, columnspan=3, padx=6, pady=(14 if row else 4, 2), sticky="w")
        return row + 1

    def _hint(self, page, row, text) -> int:
        label = tk.Label(page, text=text, anchor="w", justify="left", wraplength=440)
        label.grid(row=row, column=0, columnspan=3, padx=(28, 8), pady=(2, 4), sticky="w")
        page.bind("<Configure>", lambda e: label.configure(wraplength=max(200, e.width - 40)), add="+")
        return row + 1

    def _check(self, page, row, text, key) -> int:
        """A drawn checkbox (Tk's own ignores dark themes)."""
        holder = tk.Frame(page)
        holder.grid(row=row, column=0, columnspan=3, padx=6, pady=(6, 2), sticky="w")
        size = 20
        box = tk.Canvas(holder, width=size, height=size, highlightthickness=0, bd=0)
        box.grid(row=0, column=0)
        label = tk.Label(holder, text=text, anchor="w", justify="left")
        label.grid(row=0, column=1, sticky="w", padx=(8, 0))
        rect = box.create_rectangle(3, 3, size - 3, size - 3, width=2)
        tick = box.create_line(size * 0.26, size * 0.52, size * 0.44, size * 0.72, size * 0.76, size * 0.28, width=3,
                               capstyle="round", joinstyle="round")
        self._checks.append((box, rect, tick))
        state = {"on": bool(self.prefs.get(key, self.defaults.get(key)))}

        def redraw():
            box.itemconfigure(tick, state="normal" if state["on"] else "hidden")

        def toggle(_e=None):
            state["on"] = not state["on"]
            redraw()
            self._set(key, state["on"])
            return "break"

        box.bind("<Button-1>", toggle)
        label.bind("<Button-1>", toggle)
        redraw()
        return row + 1

    def _slider(self, page, row, text, key, lo, hi, step=1.0, scale=1.0, after=None) -> int:
        """A slider with a box to type the value into; `scale` turns its number into the stored value (percent sliders for 0..1
        settings). Fine sliders (steps under 1) snap to the nearest whole number when dragged within 0.3 of it, so 50.0 is easy to hit
        and 49.9 / 50.1 take a deliberate nudge or typing."""
        tk.Label(page, text=text, anchor="w", justify="left", wraplength=230).grid(row=row, column=0, padx=6, pady=3, sticky="w")
        stored = float(self.prefs.get(key, self.defaults[key]))
        var = tk.DoubleVar(value=stored / scale)
        tk.Scale(page, from_=lo, to=hi, resolution=step, orient=tk.HORIZONTAL, variable=var, showvalue=False,
                 length=240).grid(row=row, column=1, padx=6, pady=3, sticky="we")
        shown = tk.StringVar()
        box = tk.Entry(page, textvariable=shown, width=7, justify="right")
        box.grid(row=row, column=2, padx=(0, 8), pady=3, sticky="e")
        if scale == 1.0:
            self._vars[key] = var
        is_int = isinstance(self.defaults[key], int) and not isinstance(self.defaults[key], bool)
        decimals = 0 if step >= 1 else (1 if step >= 0.1 else 2)
        snap = 0.3 if step < 1 else 0.0
        state = {"typing": False}

        def fmt(v: float) -> str:
            return "%.*f" % (decimals, v)

        def changed(*_a):
            try:
                v = float(var.get())
            except (tk.TclError, ValueError):
                return
            if snap and not state["typing"]:
                whole = round(v)
                if v != whole and abs(v - whole) <= snap and lo <= whole <= hi:
                    v = float(whole)
                    var.set(v)            # (Tk does not call this again from inside its own trace)
            if self.window is not None and self.window.focus_get() is not box:
                shown.set(fmt(v))
            stored_v = v * scale
            self._set(key, int(round(stored_v)) if is_int else stored_v)
            if after:
                after(stored_v)

        def typed(_e=None):
            try:
                v = float(shown.get().strip().replace(",", "."))
            except ValueError:
                shown.set(fmt(float(var.get())))
                return
            v = max(lo, min(hi, round(v / step) * step if step >= 1 else round(v, decimals)))
            state["typing"] = True
            try:
                var.set(v)
            finally:
                state["typing"] = False
            shown.set(fmt(v))

        box.bind("<Return>", typed)
        box.bind("<KP_Enter>", typed)
        box.bind("<FocusOut>", typed)
        shown.set(fmt(float(var.get())))
        var.trace_add("write", changed)
        return row + 1

    def _choice(self, page, row, text, choices: Sequence[Tuple[str, str]], current, on_pick) -> Tuple[int, tk.StringVar]:
        tk.Label(page, text=text, anchor="w").grid(row=row, column=0, padx=6, pady=3, sticky="w")
        labels = [label for _v, label in choices]
        var = tk.StringVar(value=next((label for v, label in choices if v == current), labels[0]))

        def picked(label):
            var.set(label)
            on_pick(next(v for v, l in choices if l == label))
        menu = tk.OptionMenu(page, var, *labels, command=picked)
        menu.configure(anchor="w", highlightthickness=0)
        menu.grid(row=row, column=1, columnspan=2, padx=(6, 8), pady=3, sticky="we")
        return row + 1, var

    def _color(self, page, row, text, key) -> int:
        tk.Label(page, text=text, anchor="w").grid(row=row, column=0, padx=6, pady=3, sticky="w")
        value = str(self.prefs.get(key, self.defaults[key]))
        swatch = tk.Button(page, text=value, width=10)
        swatch.grid(row=row, column=1, padx=6, pady=3, sticky="w")
        swatch._fv_swatch = value   # keeps its own colour through the theme

        def pick():
            try:
                from tkinter import colorchooser
                chosen = colorchooser.askcolor(initialcolor=swatch._fv_swatch, parent=self.window)
            except Exception:
                return
            if chosen and chosen[1]:
                swatch._fv_swatch = chosen[1]
                swatch.configure(text=chosen[1], background=chosen[1], activebackground=chosen[1])
                self._set(key, chosen[1])
        swatch.configure(command=pick, background=value, activebackground=value)
        return row + 1

    def _buttons(self, page, row, buttons) -> int:
        holder = tk.Frame(page)
        holder.grid(row=row, column=0, columnspan=3, padx=6, pady=(8, 2), sticky="w")
        for i, (text, command) in enumerate(buttons):
            tk.Button(holder, text=text, command=command).grid(row=0, column=i, padx=(0, 6))
        return row + 1

    # ---- theme ---------------------------------------------------------------------------------------------------------------------

    def _apply_theme(self, win) -> None:
        pal = _palette()
        bg, fg = pal["background"], pal["foreground"]
        if bg or fg:
            for w in self._walk(win):
                self._theme_widget(w, pal)
        ink = fg or "black"
        paper = bg or "white"
        for box, rect, tick in self._checks:
            try:
                box.configure(background=paper)
                box.itemconfigure(rect, outline=ink, fill=paper)
                box.itemconfigure(tick, fill=ink)
            except tk.TclError:
                pass
        self._dark_titlebar(win, bg, fg)
        win.after(150, lambda: self._dark_titlebar(win, bg, fg))

    def _walk(self, w):
        yield w
        for child in w.winfo_children():
            yield from self._walk(child)

    @staticmethod
    def _theme_widget(w, pal) -> None:
        bg, fg = pal["background"], pal["foreground"]
        if getattr(w, "_fv_swatch", None):
            return
        try:
            keys = w.keys()
        except Exception:
            return
        opts = {}
        text_like = isinstance(w, (tk.Label, tk.Button, tk.Menubutton, tk.Scale))
        if bg:
            for k in ("background", "highlightbackground"):
                if k in keys:
                    opts[k] = bg
            if isinstance(w, (tk.Scale, tk.Scrollbar)) and "troughcolor" in keys:
                opts["troughcolor"] = bg
            if text_like and pal["activebackground"] and "activebackground" in keys:
                opts["activebackground"] = pal["activebackground"]
        if fg and text_like:
            if "foreground" in keys:
                opts["foreground"] = fg
            if pal["activeforeground"] and "activeforeground" in keys:
                opts["activeforeground"] = pal["activeforeground"]
        try:
            w.configure(**opts)
        except tk.TclError:
            pass
        if isinstance(w, tk.Entry):
            try:
                w.configure(**{k: v for k, v in (("background", bg), ("foreground", fg), ("insertbackground", fg),
                                                    ("highlightbackground", bg), ("highlightcolor", fg)) if v})
            except tk.TclError:
                pass
        if isinstance(w, tk.Menubutton):   # the drop-down's own menu
            try:
                menu = w.nametowidget(w.cget("menu"))
                menu.configure(**{k: v for k, v in (("background", bg), ("foreground", fg),
                                                    ("activebackground", pal["activebackground"]),
                                                    ("activeforeground", pal["activeforeground"])) if v})
            except Exception:
                pass

    @staticmethod
    def _dark_titlebar(win, bg, fg) -> None:
        if sys.platform != "win32" or not bg:
            return
        try:
            import ctypes
            hwnd = ctypes.windll.user32.GetAncestor(win.winfo_id(), 2) or win.winfo_id()
            dark = ctypes.c_int(1)
            ctypes.windll.dwmapi.DwmSetWindowAttribute(hwnd, 20, ctypes.byref(dark), ctypes.sizeof(dark))

            def ref(color):
                r, g, b = win.winfo_rgb(color)
                return ((b >> 8) & 0xFF) << 16 | ((g >> 8) & 0xFF) << 8 | ((r >> 8) & 0xFF)
            for attr, color in ((35, bg), (36, fg)):
                if color:
                    value = ctypes.c_uint(ref(color))
                    ctypes.windll.dwmapi.DwmSetWindowAttribute(hwnd, attr, ctypes.byref(value), ctypes.sizeof(value))
        except Exception:
            pass
