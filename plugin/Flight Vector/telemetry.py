"""Named-shared-memory telemetry reader for the Flight Vector overlay.

This module is dependency-free. It mirrors shared/vector_telemetry.h exactly.
"""

from __future__ import annotations

import ctypes
import math
import mmap
import struct
import time
from dataclasses import dataclass

MAPPING_NAME = r"Local\ED_InertialVector_SHM"
MAPPING_SIZE = 4096
MAGIC = 0x31495645  # 'EIV1'
VERSION = 1
STRUCT_SIZE = 80
# Version 2 (ED-UP's flight-vector-v2 exporter, 2026-12-05) appends the cockpit pose after version 1's 80 bytes: 176 in all.
VERSION_2 = 2
STRUCT_SIZE_2 = 176
STRUCT_SIZE_2Q = 192           # version 2 with the ship's rotation (the standalone exporter, 2026-12-06)

FLAG_PROGRADE_VALID = 1 << 0
FLAG_RETROGRADE_VALID = 1 << 1
FLAG_VELOCITY_VALID = 1 << 2
FLAG_CAMERA_VALID = 1 << 3
FLAG_DOCKED = 1 << 4
FLAG_MENU = 1 << 5
FLAG_GAME_FOCUSED = 1 << 6
FLAG_DEBUG_FRAME = 1 << 7
FLAG_SPEED_METRES_PER_SECOND = 1 << 8
# reserved0/reserved1 hold the direction of travel in the camera's axes: floats right, up, forward, 0 at offset 64.
FLAG_VIEW_DIRECTION_VALID = 1 << 9
# Version 2: the camera's axes, eye and projection in the ship's frame (offsets 96..175).
FLAG_SHIP_POSE_VALID = 1 << 10
# Version 2: the direction of travel in the ship's frame (offset 80).
FLAG_SHIP_DIRECTION_VALID = 1 << 11
FLAG_SHIP_QUAT_VALID = 1 << 12


@dataclass
class CockpitPose:
    """The camera in the ship's frame (version 2): unit axes, the eye in metres from the cockpit rig's root, and the projection: a point
    (x, y, z) in camera axes lands at NDC (fx x / z + cx, fy y / z + cy), y up."""
    right: tuple
    up: tuple
    forward: tuple
    eye: tuple
    fx: float
    fy: float
    cx: float
    cy: float


def parse_ship_quat(raw: bytes, flags: int):
    """The ship's rotation (x, y, z, w), ship -> world, from a 192-byte version 2 frame; None when absent or not a unit quaternion."""
    if len(raw) < STRUCT_SIZE_2Q or not flags & FLAG_SHIP_QUAT_VALID:
        return None
    q = struct.unpack_from("<4f", raw, 176)
    if not all(map(math.isfinite, q)):
        return None
    n = math.sqrt(sum(c * c for c in q))
    return tuple(c / n for c in q) if 0.9 < n < 1.1 else None


def parse_cockpit(raw: bytes, flags: int):
    """(ship_direction or None, CockpitPose or None) from a version 2 frame's bytes."""
    ship_dir = None
    pose = None
    if len(raw) >= STRUCT_SIZE_2:
        if flags & FLAG_SHIP_DIRECTION_VALID:
            d = struct.unpack_from("<3f", raw, 80)
            n = math.sqrt(sum(c * c for c in d)) if all(map(math.isfinite, d)) else 0.0
            if 0.9 < n < 1.1:
                ship_dir = tuple(c / n for c in d)
        if flags & FLAG_SHIP_POSE_VALID:
            r = struct.unpack_from("<3f", raw, 96)
            u = struct.unpack_from("<3f", raw, 112)
            f = struct.unpack_from("<3f", raw, 128)
            e = struct.unpack_from("<3f", raw, 144)
            fx, fy, cx, cy = struct.unpack_from("<4f", raw, 160)
            values = r + u + f + e + (fx, fy, cx, cy)
            if all(map(math.isfinite, values)) and fx > 0 and fy > 0:
                pose = CockpitPose(r, u, f, e, fx, fy, cx, cy)
    return ship_dir, pose


class VectorTelemetryStruct(ctypes.Structure):
    _fields_ = [
        ("magic", ctypes.c_uint32),
        ("version", ctypes.c_uint32),
        ("size", ctypes.c_uint32),
        ("sequence", ctypes.c_uint32),
        ("frame", ctypes.c_uint64),
        ("timestamp_us", ctypes.c_uint64),
        ("prograde_u", ctypes.c_float),
        ("prograde_v", ctypes.c_float),
        ("retrograde_u", ctypes.c_float),
        ("retrograde_v", ctypes.c_float),
        ("speed", ctypes.c_float),
        ("pad0", ctypes.c_float),
        ("flags", ctypes.c_uint32),
        ("pad1", ctypes.c_uint32),
        ("reserved0", ctypes.c_uint64),
        ("reserved1", ctypes.c_uint64),
    ]


assert ctypes.sizeof(VectorTelemetryStruct) == STRUCT_SIZE, "telemetry layout drift"


@dataclass
class TelemetryFrame:
    frame: int
    timestamp_us: int
    prograde_u: float
    prograde_v: float
    retrograde_u: float
    retrograde_v: float
    speed: float
    flags: int
    age_seconds: float
    # (right, up, forward) unit vector of travel in the camera's axes, or None when the publisher did not set it.
    view_direction: tuple[float, float, float] | None = None
    # Version 2: the direction of travel in the ship's frame, and the camera's pose in it.
    ship_direction: tuple[float, float, float] | None = None
    cockpit: CockpitPose | None = None
    # The 192-byte frame: the ship's rotation, ship -> world, as (x, y, z, w).
    ship_quat: tuple[float, float, float, float] | None = None

    @property
    def prograde_valid(self) -> bool:
        return bool(self.flags & FLAG_PROGRADE_VALID)

    @property
    def retrograde_valid(self) -> bool:
        return bool(self.flags & FLAG_RETROGRADE_VALID)

    @property
    def docked(self) -> bool:
        return bool(self.flags & FLAG_DOCKED)

    @property
    def menu(self) -> bool:
        return bool(self.flags & FLAG_MENU)

    @property
    def speed_metres_per_second(self) -> bool:
        return bool(self.flags & FLAG_SPEED_METRES_PER_SECOND)


class _ReadOnlyMapping:
    """Open an existing Windows section; unlike mmap(-1), never create one."""

    def __init__(self, name: str):
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.OpenFileMappingW.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_wchar_p]
        kernel.OpenFileMappingW.restype = ctypes.c_void_p
        kernel.MapViewOfFile.argtypes = [
            ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32,
            ctypes.c_uint32, ctypes.c_size_t,
        ]
        kernel.MapViewOfFile.restype = ctypes.c_void_p
        kernel.UnmapViewOfFile.argtypes = [ctypes.c_void_p]
        kernel.UnmapViewOfFile.restype = ctypes.c_int
        kernel.CloseHandle.argtypes = [ctypes.c_void_p]
        kernel.CloseHandle.restype = ctypes.c_int
        self._kernel = kernel
        self._handle = kernel.OpenFileMappingW(0x0004, False, name)  # FILE_MAP_READ
        if not self._handle:
            raise ctypes.WinError(ctypes.get_last_error())
        self._view = kernel.MapViewOfFile(self._handle, 0x0004, 0, 0, MAPPING_SIZE)
        if not self._view:
            error = ctypes.get_last_error()
            kernel.CloseHandle(self._handle)
            self._handle = None
            raise ctypes.WinError(error)
        self._offset = 0

    def seek(self, offset: int) -> None:
        if not self._view or not 0 <= offset <= MAPPING_SIZE:
            raise ValueError("invalid mapping position or closed mapping")
        self._offset = offset

    def read(self, size: int) -> bytes:
        if not self._view:
            raise ValueError("closed mapping")
        size = min(size, MAPPING_SIZE - self._offset)
        data = ctypes.string_at(self._view + self._offset, size)
        self._offset += size
        return data

    def close(self) -> None:
        if self._view:
            self._kernel.UnmapViewOfFile(self._view)
            self._view = None
        if self._handle:
            self._kernel.CloseHandle(self._handle)
            self._handle = None


class TelemetryReader:
    """Opens the named mapping lazily and returns stable snapshots."""

    def __init__(self, name: str = MAPPING_NAME, max_age_seconds: float = 1.25):
        self.name = name
        self.max_age_seconds = max_age_seconds
        self._map: _ReadOnlyMapping | None = None
        self._struct = VectorTelemetryStruct()
        self._struct_size = ctypes.sizeof(VectorTelemetryStruct)
        self._last_error = ""
        self._last_identity: tuple[int, int, int] | None = None
        self._last_update = 0.0

    @property
    def last_error(self) -> str:
        return self._last_error

    def open(self) -> bool:
        if self._map is not None:
            return True
        try:
            self._map = _ReadOnlyMapping(self.name)
            return True
        except (OSError, ValueError) as exc:
            self._last_error = f"mapping unavailable: {exc}"
            self._map = None
            return False

    def close(self) -> None:
        if self._map is not None:
            try:
                self._map.close()
            except Exception:
                pass
            self._map = None
        self._last_identity = None
        self._last_update = 0.0

    def read(self) -> TelemetryFrame | None:
        if not self.open():
            return None
        # Sequence retry: odd means the writer is mid-update; mismatched
        # before/after values mean we raced a wrap.
        for _ in range(4):
            try:
                self._map.seek(0)
                raw = self._map.read(STRUCT_SIZE_2Q)  # enough for every version; shorter frames leave the rest unused
                if len(raw) < self._struct_size:
                    self._last_error = "short mapping read"
                    return None
                first = struct.unpack_from("<I", raw, 12)[0]
                if first & 1:
                    continue
                ctypes.memmove(ctypes.byref(self._struct), raw, self._struct_size)
                self._map.seek(12)
                again = self._map.read(4)
                if len(again) != 4:
                    return None
                second = struct.unpack_from("<I", again, 0)[0]
                if second != first or second & 1:
                    continue
            except (OSError, ValueError) as exc:
                self._last_error = f"read failed: {exc}"
                self.close()
                return None

            t = self._struct
            if (t.magic != MAGIC or (t.version, t.size) not in ((VERSION, STRUCT_SIZE), (VERSION_2, STRUCT_SIZE_2), (VERSION_2, STRUCT_SIZE_2Q))
                    or len(raw) < t.size):
                self._last_error = f"unrecognized frame magic/version/size: {t.magic:08X}/{t.version}/{t.size}"
                return None

            # Compare progress, not the publisher's clock epoch. Reading the
            # same mapping again is not evidence that the publisher is alive.
            now = time.monotonic()
            identity = (second, int(t.frame), int(t.timestamp_us))
            if identity != self._last_identity:
                self._last_identity = identity
                self._last_update = now
            age = now - self._last_update
            if age > self.max_age_seconds:
                self._last_error = f"stale telemetry: no publisher progress for {age:.3f}s"
                return None

            if not math.isfinite(t.speed) or t.speed < 0:
                self._last_error = "invalid telemetry speed"
                return None
            for flag, u, v in (
                (FLAG_PROGRADE_VALID, t.prograde_u, t.prograde_v),
                (FLAG_RETROGRADE_VALID, t.retrograde_u, t.retrograde_v),
            ):
                if t.flags & flag and not (math.isfinite(u) and math.isfinite(v)):
                    self._last_error = "invalid telemetry marker coordinates"
                    return None

            view = None
            if t.flags & FLAG_VIEW_DIRECTION_VALID:
                vx, vy, vz = struct.unpack_from("<3f", raw, 64)
                norm = math.sqrt(vx * vx + vy * vy + vz * vz) if all(map(math.isfinite, (vx, vy, vz))) else 0.0
                if 0.9 < norm < 1.1:
                    view = (vx / norm, vy / norm, vz / norm)

            ship_dir, cockpit = parse_cockpit(raw, int(t.flags)) if t.version == VERSION_2 else (None, None)
            ship_quat = parse_ship_quat(raw, int(t.flags)) if t.version == VERSION_2 and t.size >= STRUCT_SIZE_2Q else None
            self._last_error = ""
            return TelemetryFrame(
                frame=int(t.frame),
                timestamp_us=int(t.timestamp_us),
                prograde_u=float(t.prograde_u),
                prograde_v=float(t.prograde_v),
                retrograde_u=float(t.retrograde_u),
                retrograde_v=float(t.retrograde_v),
                speed=float(t.speed),
                flags=int(t.flags),
                age_seconds=age,
                view_direction=view,
                ship_direction=ship_dir,
                cockpit=cockpit,
                ship_quat=ship_quat,
            )

        self._last_error = "no stable frame (writer continuously active)"
        return None


class TelemetryPublisher:
    """Test/mock publisher. Also useful as a reference implementation."""

    def __init__(self, name: str = MAPPING_NAME):
        self.name = name
        self._map = mmap.mmap(-1, MAPPING_SIZE, tagname=name)
        self._stable = 0

    def publish(
        self,
        prograde: tuple[float, float],
        retrograde: tuple[float, float],
        speed: float,
        flags: int,
        frame: int,
        view_direction: tuple[float, float, float] | None = None,
    ) -> None:
        now_us = int(time.monotonic() * 1_000_000)
        self._stable = (self._stable + 2) & 0xFFFFFFFF
        active = (self._stable - 1) & 0xFFFFFFFF
        # Mark the writer active with an odd sequence before touching payload.
        self._map.seek(12)
        self._map.write(struct.pack("<I", active))
        buf = struct.pack(
            "<IIIIQQffffffII4f",
            MAGIC,
            VERSION,
            STRUCT_SIZE,
            active,
            frame,
            now_us,
            float(prograde[0]),
            float(prograde[1]),
            float(retrograde[0]),
            float(retrograde[1]),
            float(speed),
            0.0,
            int(flags) | (FLAG_VIEW_DIRECTION_VALID if view_direction is not None else 0),
            0,
            *((float(view_direction[0]), float(view_direction[1]), float(view_direction[2]), 0.0)
              if view_direction is not None else (0.0, 0.0, 0.0, 0.0)),
        )
        assert len(buf) == STRUCT_SIZE, len(buf)
        self._map.seek(0)
        self._map.write(buf)
        self._map.seek(12)
        self._map.write(struct.pack("<I", self._stable))  # publish last

    def close(self) -> None:
        self._map.close()
