"""Flight Vector's own window for the 3D heading arrow: no other EDMC plugin needed.

A small window over the arrow's spot only (not the whole screen): popup, topmost, click-through, never activated, and a
per-pixel-alpha layered window. Each frame the arrow (arrow_scene.build) is drawn anti-aliased with GDI+ into a 32-bit
premultiplied DIB and handed to UpdateLayeredWindow, so the edges are smooth and the game shows through everywhere
else. (The first window, a full-screen colour-keyed one painted on WM_PAINT, never showed anything; this one keeps no
paint state at all.) Windows only; call everything from one thread, which must also pump messages (pump()).
"""

from __future__ import annotations

import ctypes
import math
import time
from ctypes import wintypes
from typing import Callable, Optional, Sequence, Tuple

import arrow_scene
import holo
import hud_style

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
gdiplus = ctypes.WinDLL("gdiplus", use_last_error=True)

WS_POPUP = 0x80000000
WS_EX_LAYERED = 0x00080000
WS_EX_TRANSPARENT = 0x00000020
WS_EX_TOPMOST = 0x00000008
WS_EX_TOOLWINDOW = 0x00000080
WS_EX_NOACTIVATE = 0x08000000
SW_HIDE = 0
SW_SHOWNOACTIVATE = 4
SWP_NOSIZE = 0x0001
SWP_NOMOVE = 0x0002
SWP_NOACTIVATE = 0x0010
HWND_TOPMOST = wintypes.HWND(-1)
ULW_ALPHA = 0x00000002
AC_SRC_OVER = 0x00
AC_SRC_ALPHA = 0x01
PM_REMOVE = 0x0001
DIB_RGB_COLORS = 0
PIXEL_FORMAT_32BPP_PARGB = 0x000E200B
SMOOTHING_ANTIALIAS = 4
UNIT_PIXEL = 2
LINE_CAP_ROUND = 2
LINE_JOIN_ROUND = 2
KEYLINE = (12, 6, 0)          # the dark outline drawn under the HUD lines, so they read over bright backgrounds
FILL_MODE_ALTERNATE = 0
FILL_MODE_WINDING = 1

LRESULT = ctypes.c_ssize_t
WNDPROC = ctypes.WINFUNCTYPE(LRESULT, wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM)


class WNDCLASSEXW(ctypes.Structure):
    _fields_ = [("cbSize", wintypes.UINT), ("style", wintypes.UINT), ("lpfnWndProc", WNDPROC),
                ("cbClsExtra", ctypes.c_int), ("cbWndExtra", ctypes.c_int), ("hInstance", wintypes.HINSTANCE),
                ("hIcon", wintypes.HANDLE), ("hCursor", wintypes.HANDLE), ("hbrBackground", wintypes.HANDLE),
                ("lpszMenuName", wintypes.LPCWSTR), ("lpszClassName", wintypes.LPCWSTR), ("hIconSm", wintypes.HANDLE)]


class POINT(ctypes.Structure):
    _fields_ = [("x", ctypes.c_long), ("y", ctypes.c_long)]


class SIZE(ctypes.Structure):
    _fields_ = [("cx", ctypes.c_long), ("cy", ctypes.c_long)]


class BLENDFUNCTION(ctypes.Structure):
    _fields_ = [("BlendOp", ctypes.c_ubyte), ("BlendFlags", ctypes.c_ubyte),
                ("SourceConstantAlpha", ctypes.c_ubyte), ("AlphaFormat", ctypes.c_ubyte)]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", wintypes.DWORD), ("biWidth", ctypes.c_long), ("biHeight", ctypes.c_long),
                ("biPlanes", wintypes.WORD), ("biBitCount", wintypes.WORD), ("biCompression", wintypes.DWORD),
                ("biSizeImage", wintypes.DWORD), ("biXPelsPerMeter", ctypes.c_long), ("biYPelsPerMeter", ctypes.c_long),
                ("biClrUsed", wintypes.DWORD), ("biClrImportant", wintypes.DWORD)]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER), ("bmiColors", wintypes.DWORD * 1)]


class MSG(ctypes.Structure):
    _fields_ = [("hwnd", wintypes.HWND), ("message", wintypes.UINT), ("wParam", wintypes.WPARAM),
                ("lParam", wintypes.LPARAM), ("time", wintypes.DWORD), ("pt", POINT)]


class GdiplusStartupInput(ctypes.Structure):
    _fields_ = [("GdiplusVersion", ctypes.c_uint32), ("DebugEventCallback", ctypes.c_void_p),
                ("SuppressBackgroundThread", wintypes.BOOL), ("SuppressExternalCodecs", wintypes.BOOL)]


class PointF(ctypes.Structure):
    _fields_ = [("X", ctypes.c_float), ("Y", ctypes.c_float)]


def _sig(fn, restype, *argtypes):
    fn.restype = restype
    fn.argtypes = list(argtypes)


_sig(user32.RegisterClassExW, wintypes.ATOM, ctypes.POINTER(WNDCLASSEXW))
_sig(user32.CreateWindowExW, wintypes.HWND, wintypes.DWORD, wintypes.LPCWSTR, wintypes.LPCWSTR, wintypes.DWORD,
     ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wintypes.HWND, wintypes.HMENU, wintypes.HINSTANCE,
     wintypes.LPVOID)
_sig(user32.DefWindowProcW, LRESULT, wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM)
_sig(user32.DestroyWindow, wintypes.BOOL, wintypes.HWND)
_sig(user32.ShowWindow, wintypes.BOOL, wintypes.HWND, ctypes.c_int)
_sig(user32.IsWindowVisible, wintypes.BOOL, wintypes.HWND)
_sig(user32.SetWindowPos, wintypes.BOOL, wintypes.HWND, wintypes.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int,
     ctypes.c_int, wintypes.UINT)
_sig(user32.UpdateLayeredWindow, wintypes.BOOL, wintypes.HWND, wintypes.HDC, ctypes.POINTER(POINT),
     ctypes.POINTER(SIZE), wintypes.HDC, ctypes.POINTER(POINT), wintypes.COLORREF, ctypes.POINTER(BLENDFUNCTION),
     wintypes.DWORD)
_sig(user32.GetDC, wintypes.HDC, wintypes.HWND)
_sig(user32.ReleaseDC, ctypes.c_int, wintypes.HWND, wintypes.HDC)
_sig(user32.PeekMessageW, wintypes.BOOL, ctypes.POINTER(MSG), wintypes.HWND, wintypes.UINT, wintypes.UINT, wintypes.UINT)
_sig(user32.TranslateMessage, wintypes.BOOL, ctypes.POINTER(MSG))
_sig(user32.DispatchMessageW, LRESULT, ctypes.POINTER(MSG))
_sig(kernel32.GetModuleHandleW, wintypes.HMODULE, wintypes.LPCWSTR)
_sig(gdi32.CreateCompatibleDC, wintypes.HDC, wintypes.HDC)
_sig(gdi32.DeleteDC, wintypes.BOOL, wintypes.HDC)
_sig(gdi32.CreateDIBSection, wintypes.HBITMAP, wintypes.HDC, ctypes.POINTER(BITMAPINFO), wintypes.UINT,
     ctypes.POINTER(ctypes.c_void_p), wintypes.HANDLE, wintypes.DWORD)
_sig(gdi32.SelectObject, wintypes.HGDIOBJ, wintypes.HDC, wintypes.HGDIOBJ)
_sig(gdi32.DeleteObject, wintypes.BOOL, wintypes.HGDIOBJ)

_GP = ctypes.c_int  # GDI+ Status
_sig(gdiplus.GdiplusStartup, _GP, ctypes.POINTER(ctypes.c_size_t), ctypes.POINTER(GdiplusStartupInput), ctypes.c_void_p)
_sig(gdiplus.GdipCreateBitmapFromScan0, _GP, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_void_p,
     ctypes.POINTER(ctypes.c_void_p))
_sig(gdiplus.GdipGetImageGraphicsContext, _GP, ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p))
_sig(gdiplus.GdipSetSmoothingMode, _GP, ctypes.c_void_p, ctypes.c_int)
_sig(gdiplus.GdipGraphicsClear, _GP, ctypes.c_void_p, ctypes.c_uint32)
_sig(gdiplus.GdipCreatePen1, _GP, ctypes.c_uint32, ctypes.c_float, ctypes.c_int, ctypes.POINTER(ctypes.c_void_p))
_sig(gdiplus.GdipSetPenStartCap, _GP, ctypes.c_void_p, ctypes.c_int)
_sig(gdiplus.GdipSetPenEndCap, _GP, ctypes.c_void_p, ctypes.c_int)
_sig(gdiplus.GdipSetPenLineJoin, _GP, ctypes.c_void_p, ctypes.c_int)
_sig(gdiplus.GdipDeletePen, _GP, ctypes.c_void_p)
_sig(gdiplus.GdipSetPenWidth, _GP, ctypes.c_void_p, ctypes.c_float)
_sig(gdiplus.GdipSetPenColor, _GP, ctypes.c_void_p, ctypes.c_uint32)
_sig(gdiplus.GdipCreateSolidFill, _GP, ctypes.c_uint32, ctypes.POINTER(ctypes.c_void_p))
_sig(gdiplus.GdipDeleteBrush, _GP, ctypes.c_void_p)
_sig(gdiplus.GdipSetSolidFillColor, _GP, ctypes.c_void_p, ctypes.c_uint32)
_sig(gdiplus.GdipDrawLines, _GP, ctypes.c_void_p, ctypes.c_void_p, ctypes.POINTER(PointF), ctypes.c_int)
_sig(gdiplus.GdipDrawPolygon, _GP, ctypes.c_void_p, ctypes.c_void_p, ctypes.POINTER(PointF), ctypes.c_int)
_sig(gdiplus.GdipFillPolygon, _GP, ctypes.c_void_p, ctypes.c_void_p, ctypes.POINTER(PointF), ctypes.c_int, ctypes.c_int)
_sig(gdiplus.GdipFlush, _GP, ctypes.c_void_p, ctypes.c_int)
_sig(gdiplus.GdipDrawEllipse, _GP, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_float, ctypes.c_float, ctypes.c_float, ctypes.c_float)
_sig(gdiplus.GdipDrawLine, _GP, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_float, ctypes.c_float, ctypes.c_float, ctypes.c_float)
_sig(gdiplus.GdipDrawArc, _GP, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_float, ctypes.c_float, ctypes.c_float, ctypes.c_float,
     ctypes.c_float, ctypes.c_float)
_sig(gdiplus.GdipFillEllipse, _GP, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_float, ctypes.c_float, ctypes.c_float, ctypes.c_float)
_sig(gdiplus.GdipCreatePath, _GP, ctypes.c_int, ctypes.POINTER(ctypes.c_void_p))
_sig(gdiplus.GdipDeletePath, _GP, ctypes.c_void_p)
_sig(gdiplus.GdipStartPathFigure, _GP, ctypes.c_void_p)
_sig(gdiplus.GdipAddPathPolygon, _GP, ctypes.c_void_p, ctypes.POINTER(PointF), ctypes.c_int)
_sig(gdiplus.GdipAddPathLine2, _GP, ctypes.c_void_p, ctypes.POINTER(PointF), ctypes.c_int)
_sig(gdiplus.GdipDrawPath, _GP, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p)
_sig(gdiplus.GdipFillPath, _GP, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p)
_sig(gdiplus.GdipDeleteGraphics, _GP, ctypes.c_void_p)
_sig(gdiplus.GdipDisposeImage, _GP, ctypes.c_void_p)


def _rgb(hex_color: str) -> Tuple[int, int, int]:
    s = (hex_color or "").lstrip("#")
    try:
        return int(s[0:2], 16), int(s[2:4], 16), int(s[4:6], 16)
    except (ValueError, IndexError):
        return 255, 113, 0


def _argb(r: float, g: float, b: float, a: float) -> int:
    c = lambda v: max(0, min(255, int(round(v))))
    return (c(a) << 24) | (c(r) << 16) | (c(g) << 8) | c(b)


def _points(pts: Sequence[Tuple[float, float]]):
    arr = (PointF * len(pts))()
    for i, (x, y) in enumerate(pts):
        arr[i].X, arr[i].Y = float(x), float(y)
    return arr


def _tone(rgb, tone: float) -> Tuple[float, float, float]:
    """holo's tones: 0 the dark keyline, 1 the player's colour, 2 white."""
    if tone <= 1.0:
        return tuple(k + max(0.0, tone) * (c - k) for k, c in zip(KEYLINE, rgb))  # type: ignore[return-value]
    return tuple(c + min(1.0, tone - 1.0) * (255.0 - c) for c in rgb)  # type: ignore[return-value]


def paint(g, steps, rgb) -> None:
    """Paint holo's steps. Each step is one path, so its polygons never darken or brighten where they touch."""
    pen, brush = ctypes.c_void_p(), ctypes.c_void_p()
    gdiplus.GdipCreatePen1(0, 1.0, UNIT_PIXEL, ctypes.byref(pen))
    gdiplus.GdipSetPenStartCap(pen, LINE_CAP_ROUND)
    gdiplus.GdipSetPenEndCap(pen, LINE_CAP_ROUND)
    gdiplus.GdipSetPenLineJoin(pen, LINE_JOIN_ROUND)
    gdiplus.GdipCreateSolidFill(0, ctypes.byref(brush))
    try:
        for kind, polys, width, tone, alpha in steps:
            path = ctypes.c_void_p()
            if not polys or gdiplus.GdipCreatePath(FILL_MODE_WINDING, ctypes.byref(path)) != 0:
                continue
            for poly in polys:
                if kind == "open":
                    gdiplus.GdipStartPathFigure(path)
                    gdiplus.GdipAddPathLine2(path, _points(poly), len(poly))
                else:
                    gdiplus.GdipAddPathPolygon(path, _points(poly), len(poly))
            colour = _argb(*_tone(rgb, tone), 255.0 * alpha)
            if kind == "fill":
                gdiplus.GdipSetSolidFillColor(brush, colour)
                gdiplus.GdipFillPath(g, brush, path)
            else:
                gdiplus.GdipSetPenColor(pen, colour)
                gdiplus.GdipSetPenWidth(pen, width)
                gdiplus.GdipDrawPath(g, pen, path)
            gdiplus.GdipDeletePath(path)
    finally:
        gdiplus.GdipDeletePen(pen)
        gdiplus.GdipDeleteBrush(brush)


class NativeArrowWindow:
    CLASS_NAME = "FlightVectorArrowWindow"

    def __init__(self, log: Optional[Callable[[str], None]] = None):
        self._log = log or (lambda _m: None)
        self._token = ctypes.c_size_t(0)
        self._hwnd = None
        self._wndproc = WNDPROC(self._proc)           # kept alive for the window's lifetime
        self._size = 0
        self._memdc = None
        self._dib = None
        self._old = None
        self._bits = ctypes.c_void_p()
        self._bitmap = ctypes.c_void_p()
        self._graphics = ctypes.c_void_p()
        self._visible = False
        self._topmost_at = 0.0
        self.frames = 0
        self.errors = 0
        self._broad = None                            # which way the dart's broad side faced last frame, and when
        self._broad_at = 0.0
        self._drawn = None                            # what a marker's canvas holds: it is only redrawn when that changes

    # -- lifetime --------------------------------------------------------------------------------------------------
    def _proc(self, hwnd, msg, wparam, lparam):
        return user32.DefWindowProcW(hwnd, msg, wparam, lparam)

    def _ensure_window(self) -> bool:
        if self._hwnd:
            return True
        if not self._token.value:
            si = GdiplusStartupInput(1, None, False, False)
            status = gdiplus.GdiplusStartup(ctypes.byref(self._token), ctypes.byref(si), None)
            if status != 0:
                self._log("native arrow: GdiplusStartup failed, status %d" % status)
                return False
        hinst = kernel32.GetModuleHandleW(None)
        wc = WNDCLASSEXW()
        wc.cbSize = ctypes.sizeof(WNDCLASSEXW)
        wc.lpfnWndProc = self._wndproc
        wc.hInstance = hinst
        wc.lpszClassName = self.CLASS_NAME
        user32.RegisterClassExW(ctypes.byref(wc))      # a second registration (plugin reload) fails harmlessly
        self._hwnd = user32.CreateWindowExW(
            WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            self.CLASS_NAME, "Flight Vector arrow", WS_POPUP, 0, 0, 1, 1, None, None, hinst, None)
        if not self._hwnd:
            self._log("native arrow: CreateWindowExW failed, error %d" % ctypes.get_last_error())
            return False
        self._log("native arrow: window created")
        return True

    def _ensure_canvas(self, size: int) -> bool:
        if size == self._size and self._graphics.value:
            return True
        self._free_canvas()
        bmi = BITMAPINFO()
        h = bmi.bmiHeader
        h.biSize = ctypes.sizeof(BITMAPINFOHEADER)
        h.biWidth, h.biHeight = size, -size               # top-down
        h.biPlanes, h.biBitCount, h.biCompression = 1, 32, 0
        self._memdc = gdi32.CreateCompatibleDC(None)
        self._dib = gdi32.CreateDIBSection(self._memdc, ctypes.byref(bmi), DIB_RGB_COLORS, ctypes.byref(self._bits), None, 0)
        if not self._memdc or not self._dib or not self._bits.value:
            self._log("native arrow: CreateDIBSection failed")
            self._free_canvas()
            return False
        self._old = gdi32.SelectObject(self._memdc, self._dib)
        status = gdiplus.GdipCreateBitmapFromScan0(size, size, size * 4, PIXEL_FORMAT_32BPP_PARGB, self._bits,
                                                   ctypes.byref(self._bitmap))
        if status == 0:
            status = gdiplus.GdipGetImageGraphicsContext(self._bitmap, ctypes.byref(self._graphics))
        if status != 0:
            self._log("native arrow: GDI+ canvas failed, status %d" % status)
            self._free_canvas()
            return False
        gdiplus.GdipSetSmoothingMode(self._graphics, SMOOTHING_ANTIALIAS)
        self._size = size
        return True

    def _free_canvas(self) -> None:
        if self._graphics.value:
            gdiplus.GdipDeleteGraphics(self._graphics)
            self._graphics = ctypes.c_void_p()
        if self._bitmap.value:
            gdiplus.GdipDisposeImage(self._bitmap)
            self._bitmap = ctypes.c_void_p()
        if self._memdc and self._old:
            gdi32.SelectObject(self._memdc, self._old)
        if self._dib:
            gdi32.DeleteObject(self._dib)
        if self._memdc:
            gdi32.DeleteDC(self._memdc)
        self._memdc = self._dib = self._old = None
        self._drawn = None
        self._bits = ctypes.c_void_p()
        self._size = 0

    def close(self) -> None:
        self._free_canvas()
        if self._hwnd:
            user32.DestroyWindow(self._hwnd)
            self._hwnd = None

    def pump(self) -> None:
        msg = MSG()
        while user32.PeekMessageW(ctypes.byref(msg), None, 0, 0, PM_REMOVE):
            user32.TranslateMessage(ctypes.byref(msg))
            user32.DispatchMessageW(ctypes.byref(msg))

    @property
    def visible(self) -> bool:
        return bool(self._hwnd) and bool(user32.IsWindowVisible(self._hwnd))

    # -- drawing ---------------------------------------------------------------------------------------------------
    def _draw(self, scene: arrow_scene.ArrowScene, length: float, color: str, opacity: float) -> None:
        if getattr(scene, "hud", False):
            self._draw_chevron(scene, length, color, opacity)
            return
        g = self._graphics
        r, gr, b = _rgb(color)
        # Body alpha: the slider, lifted so a low setting still shows the body; it sits on the opaque dark backing.
        a = 255.0 * (0.45 + 0.55 * max(0.0, min(1.0, float(opacity))))
        gdiplus.GdipGraphicsClear(g, 0)
        # The shaft, thicker when nearer the viewer.
        if len(scene.shaft) >= 2:
            pen = ctypes.c_void_p()
            gdiplus.GdipCreatePen1(_argb(r, gr, b, a), max(2.0, 0.07 * length * scene.shaft_width), UNIT_PIXEL, ctypes.byref(pen))
            gdiplus.GdipSetPenStartCap(pen, LINE_CAP_ROUND)
            gdiplus.GdipSetPenEndCap(pen, LINE_CAP_ROUND)
            shaft = _points(scene.shaft)
            gdiplus.GdipDrawLines(g, pen, shaft, len(scene.shaft))
            gdiplus.GdipDeletePen(pen)
        # Dark backing: the silhouette filled dark and outlined a little wider, fully opaque, so the translucent body sits on
        # dark rather than on the game scene.
        if len(scene.outline) >= 3:
            hull = _points(scene.outline)
            darkfill = ctypes.c_void_p()
            gdiplus.GdipCreateSolidFill(_argb(*KEYLINE, 255.0), ctypes.byref(darkfill))
            gdiplus.GdipFillPolygon(g, darkfill, hull, len(scene.outline), FILL_MODE_ALTERNATE)
            gdiplus.GdipDeleteBrush(darkfill)
            darkpen = ctypes.c_void_p()
            gdiplus.GdipCreatePen1(_argb(*KEYLINE, 255.0), 4.0, UNIT_PIXEL, ctypes.byref(darkpen))
            gdiplus.GdipSetPenLineJoin(darkpen, LINE_JOIN_ROUND)
            gdiplus.GdipDrawLines(g, darkpen, hull, len(scene.outline))
            gdiplus.GdipDeletePen(darkpen)
        # The faces far to near, each shaded by its light; only the top (or bottom) face gets the bright edge. One brush, recoloured.
        edge = ctypes.c_void_p()
        gdiplus.GdipCreatePen1(_argb(min(255, r + 40), min(255, gr + 40), min(255, b + 40), a), max(1.0, 0.01 * length),
                               UNIT_PIXEL, ctypes.byref(edge))
        gdiplus.GdipSetPenLineJoin(edge, LINE_JOIN_ROUND)
        brush = ctypes.c_void_p()
        gdiplus.GdipCreateSolidFill(_argb(r, gr, b, a), ctypes.byref(brush))
        # Facets of a round surface are also stroked in their own colour: anti-aliased neighbours otherwise leave faint seams.
        seam = ctypes.c_void_p()
        gdiplus.GdipCreatePen1(_argb(r, gr, b, a), 1.3, UNIT_PIXEL, ctypes.byref(seam))
        gdiplus.GdipSetPenLineJoin(seam, LINE_JOIN_ROUND)
        for face in scene.faces:
            k = 0.35 + 0.65 * face.shade
            gl = max(0.0, min(1.0, getattr(face, "gloss", 0.0)))
            fr, fg, fb = (r * k * (1 - gl) + 255 * gl, gr * k * (1 - gl) + 255 * gl, b * k * (1 - gl) + 255 * gl)
            colour = _argb(fr, fg, fb, a)
            gdiplus.GdipSetSolidFillColor(brush, colour)
            pts = _points(face.points)
            gdiplus.GdipFillPolygon(g, brush, pts, len(face.points), FILL_MODE_ALTERNATE)
            if face.edge:
                gdiplus.GdipDrawPolygon(g, edge, pts, len(face.points))
            else:
                pass   # no seam strokes: they read as busy inner lines when the body is partly transparent
        gdiplus.GdipDeletePen(seam)
        gdiplus.GdipDeleteBrush(brush)
        gdiplus.GdipDeletePen(edge)
        # Crisp outline in the full colour, fully opaque.
        if len(scene.outline) >= 3:
            rim = ctypes.c_void_p()
            gdiplus.GdipCreatePen1(_argb(r, gr, b, 255.0), 2.0, UNIT_PIXEL, ctypes.byref(rim))
            gdiplus.GdipSetPenLineJoin(rim, LINE_JOIN_ROUND)
            hull = _points(scene.outline)
            gdiplus.GdipDrawLines(g, rim, hull, len(scene.outline))
            gdiplus.GdipDeletePen(rim)
        gdiplus.GdipFlush(g, 1)


    def _draw_chevron(self, scene: arrow_scene.ArrowScene, length: float, color: str, opacity: float = 1.0) -> None:
        """The Elite HUD chevron as a solid 3D dart: every face is first laid down dark and a little larger (a dark backing and
        halo that follows the real outline, notches included), then the faces are filled opaque in the arrow's colour, shaded
        with a high floor, and edged in the full colour. Every body pixel is fully opaque in the window; the only translucency
        is the user's opacity, applied once when the window is presented, so the scene behind cannot show through and make it
        pulse."""
        g = self._graphics
        r, gr, b = _rgb(color)
        gdiplus.GdipGraphicsClear(g, 0)
        w = max(2.5, hud_style.hud_arrow_width(length) + 0.5)
        dark_pen = ctypes.c_void_p()
        gdiplus.GdipCreatePen1(_argb(*KEYLINE, 255.0), 2.0 * w + 2.0, UNIT_PIXEL, ctypes.byref(dark_pen))
        gdiplus.GdipSetPenLineJoin(dark_pen, LINE_JOIN_ROUND)
        dark = ctypes.c_void_p()
        gdiplus.GdipCreateSolidFill(_argb(*KEYLINE, 255.0), ctypes.byref(dark))
        for face in scene.faces:
            pts = _points(face.points)
            gdiplus.GdipFillPolygon(g, dark, pts, len(face.points), FILL_MODE_ALTERNATE)
            gdiplus.GdipDrawPolygon(g, dark_pen, pts, len(face.points))
        gdiplus.GdipDeletePen(dark_pen)
        gdiplus.GdipDeleteBrush(dark)
        brush = ctypes.c_void_p()
        gdiplus.GdipCreateSolidFill(_argb(r, gr, b, 255.0), ctypes.byref(brush))
        seam = ctypes.c_void_p()
        gdiplus.GdipCreatePen1(_argb(r, gr, b, 255.0), 1.2, UNIT_PIXEL, ctypes.byref(seam))
        gdiplus.GdipSetPenLineJoin(seam, LINE_JOIN_ROUND)
        for face in scene.faces:
            k = 0.55 + 0.45 * face.shade
            colour = _argb(r * k, gr * k, b * k, 255.0 * (0.45 + 0.55 * max(0.0, min(1.0, float(opacity)))))
            gdiplus.GdipSetSolidFillColor(brush, colour)
            gdiplus.GdipSetPenColor(seam, colour)
            pts = _points(face.points)
            gdiplus.GdipFillPolygon(g, brush, pts, len(face.points), FILL_MODE_ALTERNATE)
            gdiplus.GdipDrawPolygon(g, seam, pts, len(face.points))
        gdiplus.GdipDeletePen(seam)
        gdiplus.GdipDeleteBrush(brush)
        # A crisp rim in the full colour around every face edge that is on the outside is not separable cheaply; instead the
        # full-colour edge is drawn on the wing and fin faces only where it reads: the echo line.
        if len(scene.echo) >= 2:
            thin = ctypes.c_void_p()
            gdiplus.GdipCreatePen1(_argb(min(255, r + 70), min(255, gr + 70), min(255, b + 70), 255.0),
                                   max(1.5, w * 0.7), UNIT_PIXEL, ctypes.byref(thin))
            gdiplus.GdipSetPenStartCap(thin, LINE_CAP_ROUND)
            gdiplus.GdipSetPenEndCap(thin, LINE_CAP_ROUND)
            gdiplus.GdipSetPenLineJoin(thin, LINE_JOIN_ROUND)
            echo = _points(scene.echo)
            gdiplus.GdipDrawLines(g, thin, echo, len(scene.echo))
            gdiplus.GdipDeletePen(thin)
        gdiplus.GdipFlush(g, 1)

    def show(self, direction: Sequence[float], centre_x: int, centre_y: int, length_px: int, view: arrow_scene.View,
             color: str, opacity: float) -> bool:
        """Draw the arrow centred at screen (centre_x, centre_y), length_px long. False if the window cannot be used."""
        if not self._ensure_window():
            return False
        size = max(32, int(length_px * 2.2)) | 1
        if not self._ensure_canvas(size):
            return False
        half = size / 2.0
        if view.style == "dart":
            now = time.monotonic()
            dt = now - self._broad_at
            ease = 1.0 if dt > 0.5 else 1.0 - math.exp(-dt / 0.15)
            steps, self._broad = arrow_scene.dart_steps(direction, half, half, float(length_px), view, opacity, self._broad, ease)
            self._broad_at = now
            gdiplus.GdipGraphicsClear(self._graphics, 0)
            paint(self._graphics, steps, _rgb(color))
            gdiplus.GdipFlush(self._graphics, 1)
        else:
            self._draw(arrow_scene.build(direction, half, half, float(length_px), view), float(length_px), color, opacity)
        return self._present(size, centre_x, centre_y, opacity)

    def _present(self, size: int, centre_x: float, centre_y: float, opacity: float) -> bool:
        """Hand the drawn canvas (size x size) to the window, centred at the screen point."""
        half = size / 2.0
        screen = user32.GetDC(None)
        # Snap the window to whole pixels so the drawn marker never lands at a different sub-pixel offset from frame to
        # frame: with int() the truncation also flipped differently either side of zero.
        dst = POINT(int(math.floor(centre_x - half + 0.5)), int(math.floor(centre_y - half + 0.5)))
        sz = SIZE(size, size)
        src = POINT(0, 0)
        # Always 255: the opacity slider is applied to the body pixels only, while outlines and cores stay fully opaque,
        # so a low opacity no longer lets the changing game scene dim and brighten the whole marker (2026-12-31).
        blend = BLENDFUNCTION(AC_SRC_OVER, 0, 255, AC_SRC_ALPHA)
        ok = user32.UpdateLayeredWindow(self._hwnd, screen, ctypes.byref(dst), ctypes.byref(sz), self._memdc,
                                        ctypes.byref(src), 0, ctypes.byref(blend), ULW_ALPHA)
        user32.ReleaseDC(None, screen)
        if not ok:
            self.errors += 1
            if self.errors in (1, 100, 10000):
                self._log("native arrow: UpdateLayeredWindow failed, error %d (%d so far)" % (ctypes.get_last_error(), self.errors))
            return True
        if not self._visible:
            user32.ShowWindow(self._hwnd, SW_SHOWNOACTIVATE)
            self._visible = True
        now = time.monotonic()
        if now - self._topmost_at > 0.5:          # stay above the game when it is re-activated
            self._topmost_at = now
            user32.SetWindowPos(self._hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE)
        self.frames += 1
        return True

    def hide(self) -> None:
        if self._hwnd and self._visible:
            user32.ShowWindow(self._hwnd, SW_HIDE)
            self._visible = False


class NativeMarkerWindow(NativeArrowWindow):
    """One prograde or retrograde marker in its own small window, drawn the same way as the arrow (the full-screen colour-keyed
    window the markers used before never showed anything)."""
    CLASS_NAME = "FlightVectorMarkerWindow"

    def show_marker(self, centre_x: float, centre_y: float, radius: int, thickness: int, retro: bool, color: str,
                    opacity: float, style: str = "hud") -> bool:
        if not self._ensure_window():
            return False
        hud = style != "classic"
        if style == "holo":
            reach = holo.marker_reach(radius)
        elif hud:
            reach = hud_style.marker_extent(radius, retro) + hud_style.hud_line_width(radius, thickness) + 4
        else:
            reach = radius + 14 + thickness
        size = (int(2 * reach) + 2) | 1
        if not self._ensure_canvas(size):
            return False
        wanted = (radius, thickness, retro, color, opacity, style)
        if wanted == self._drawn:
            return self._present(size, centre_x, centre_y, opacity)
        self._drawn = wanted
        g = self._graphics
        r, gr, b = _rgb(color)
        gdiplus.GdipGraphicsClear(g, 0)
        c = size / 2.0
        if style == "holo":
            paint(g, holo.marker_steps(c, float(radius), float(thickness), retro, opacity), (r, gr, b))
        elif hud:
            self._draw_hud_marker(g, c, float(radius), float(thickness), retro, (r, gr, b), opacity)
        else:
            self._draw_classic_marker(g, c, radius, thickness, retro, (r, gr, b), opacity)
        gdiplus.GdipFlush(g, 1)
        return self._present(size, centre_x, centre_y, opacity)

    @staticmethod
    def _draw_classic_marker(g, c: float, radius: int, thickness: int, retro: bool, rgb, opacity: float = 1.0) -> None:
        """The original marker: a circle, three ticks at the top, lower left and lower right for prograde, an X for retrograde."""
        body_a = 255.0 * max(0.05, min(1.0, float(opacity)))
        width = float(max(1, thickness))
        key = ctypes.c_void_p()
        gdiplus.GdipCreatePen1(_argb(*KEYLINE, 255.0), width + 2.0, UNIT_PIXEL, ctypes.byref(key))
        gdiplus.GdipSetPenStartCap(key, LINE_CAP_ROUND)
        gdiplus.GdipSetPenEndCap(key, LINE_CAP_ROUND)
        gdiplus.GdipDrawEllipse(g, key, c - radius, c - radius, 2.0 * radius, 2.0 * radius)
        if retro:
            d = radius * 0.7071
            gdiplus.GdipDrawLine(g, key, c - d, c - d, c + d, c + d)
            gdiplus.GdipDrawLine(g, key, c + d, c - d, c - d, c + d)
        else:
            import math
            for angle in (90.0, 210.0, 330.0):
                a_ = math.radians(angle)
                x0, y0 = c + (radius + 3) * math.cos(a_), c - (radius + 3) * math.sin(a_)
                x1, y1 = c + (radius + 11) * math.cos(a_), c - (radius + 11) * math.sin(a_)
                gdiplus.GdipDrawLine(g, key, x0, y0, x1, y1)
        gdiplus.GdipDeletePen(key)
        pen = ctypes.c_void_p()
        gdiplus.GdipCreatePen1(_argb(rgb[0], rgb[1], rgb[2], body_a), width, UNIT_PIXEL, ctypes.byref(pen))
        gdiplus.GdipSetPenStartCap(pen, LINE_CAP_ROUND)
        gdiplus.GdipSetPenEndCap(pen, LINE_CAP_ROUND)
        gdiplus.GdipDrawEllipse(g, pen, c - radius, c - radius, 2.0 * radius, 2.0 * radius)
        if retro:   # a cross inside: where the ship came from
            d = radius * 0.7071
            gdiplus.GdipDrawLine(g, pen, c - d, c - d, c + d, c + d)
            gdiplus.GdipDrawLine(g, pen, c + d, c - d, c - d, c + d)
        else:       # three ticks outside, like an aircraft's flight-path marker: top, lower left, lower right
            import math
            for angle in (90.0, 210.0, 330.0):
                a = math.radians(angle)
                x0, y0 = c + (radius + 3) * math.cos(a), c - (radius + 3) * math.sin(a)
                x1, y1 = c + (radius + 11) * math.cos(a), c - (radius + 11) * math.sin(a)
                gdiplus.GdipDrawLine(g, pen, x0, y0, x1, y1)
        gdiplus.GdipDeletePen(pen)
        core = ctypes.c_void_p()
        gdiplus.GdipCreatePen1(_argb(rgb[0], rgb[1], rgb[2], 255.0), max(1.2, width * 0.4), UNIT_PIXEL, ctypes.byref(core))
        gdiplus.GdipSetPenStartCap(core, LINE_CAP_ROUND)
        gdiplus.GdipSetPenEndCap(core, LINE_CAP_ROUND)
        gdiplus.GdipDrawEllipse(g, core, c - radius, c - radius, 2.0 * radius, 2.0 * radius)
        if retro:
            d = radius * 0.7071
            gdiplus.GdipDrawLine(g, core, c - d, c - d, c + d, c + d)
            gdiplus.GdipDrawLine(g, core, c + d, c - d, c - d, c + d)
        else:
            for angle in (90.0, 210.0, 330.0):
                a_ = math.radians(angle)
                x0, y0 = c + (radius + 3) * math.cos(a_), c - (radius + 3) * math.sin(a_)
                x1, y1 = c + (radius + 11) * math.cos(a_), c - (radius + 11) * math.sin(a_)
                gdiplus.GdipDrawLine(g, core, x0, y0, x1, y1)
        gdiplus.GdipDeletePen(core)

    @staticmethod
    def _draw_hud_marker(g, c: float, radius: float, thickness: float, retro: bool, rgb, opacity: float = 1.0) -> None:
        """The Elite HUD marker (hud_style.marker_geometry): dark keyline underneath, then the lines in the player's colour."""
        w = hud_style.hud_line_width(radius, thickness)
        geo = hud_style.marker_geometry(c, c, radius, retro, w)

        def stroke(pen) -> None:
            if geo["circle"]:
                gdiplus.GdipDrawEllipse(g, pen, c - radius, c - radius, 2.0 * radius, 2.0 * radius)
            for a0, a1 in geo["arcs"]:
                # GDI+ angles run clockwise from the right; the geometry's run counter-clockwise (y up).
                gdiplus.GdipDrawArc(g, pen, c - radius, c - radius, 2.0 * radius, 2.0 * radius, -a1, a1 - a0)
            for (x0, y0), (x1, y1) in geo["lines"]:
                gdiplus.GdipDrawLine(g, pen, x0, y0, x1, y1)

        key = ctypes.c_void_p()
        gdiplus.GdipCreatePen1(_argb(*KEYLINE, 255.0), w + 2.0, UNIT_PIXEL, ctypes.byref(key))
        gdiplus.GdipSetPenStartCap(key, LINE_CAP_ROUND)
        gdiplus.GdipSetPenEndCap(key, LINE_CAP_ROUND)
        stroke(key)
        gdiplus.GdipDeletePen(key)
        pen = ctypes.c_void_p()
        gdiplus.GdipCreatePen1(_argb(rgb[0], rgb[1], rgb[2], 255.0 * max(0.05, min(1.0, float(opacity)))), w, UNIT_PIXEL, ctypes.byref(pen))
        gdiplus.GdipSetPenStartCap(pen, LINE_CAP_ROUND)
        gdiplus.GdipSetPenEndCap(pen, LINE_CAP_ROUND)
        stroke(pen)
        gdiplus.GdipDeletePen(pen)
        if geo["dot"] > 0:
            d = geo["dot"]
            brush = ctypes.c_void_p()
            gdiplus.GdipCreateSolidFill(_argb(*KEYLINE, 255.0), ctypes.byref(brush))
            gdiplus.GdipFillEllipse(g, brush, c - d - 1.0, c - d - 1.0, 2.0 * d + 2.0, 2.0 * d + 2.0)
            gdiplus.GdipSetSolidFillColor(brush, _argb(rgb[0], rgb[1], rgb[2], 255.0))
            gdiplus.GdipFillEllipse(g, brush, c - d, c - d, 2.0 * d, 2.0 * d)
            gdiplus.GdipDeleteBrush(brush)
        # Thin crisp core in the full colour, fully opaque, so the marker stays steady at low opacity.
        core = ctypes.c_void_p()
        gdiplus.GdipCreatePen1(_argb(rgb[0], rgb[1], rgb[2], 255.0), max(1.2, w * 0.4), UNIT_PIXEL, ctypes.byref(core))
        gdiplus.GdipSetPenStartCap(core, LINE_CAP_ROUND)
        gdiplus.GdipSetPenEndCap(core, LINE_CAP_ROUND)
        stroke(core)
        gdiplus.GdipDeletePen(core)
