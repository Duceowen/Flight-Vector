"""Deterministic telemetry regressions; no game or named mapping required."""

from __future__ import annotations

import io
import math
import struct
import unittest
import uuid
from unittest.mock import patch

from telemetry import (
    FLAG_PROGRADE_VALID,
    FLAG_RETROGRADE_VALID,
    MAGIC,
    STRUCT_SIZE,
    VERSION,
    TelemetryPublisher,
    TelemetryReader,
)


def packet(sequence=2, frame=1, timestamp=100, speed=120.0,
           flags=FLAG_PROGRADE_VALID, prograde=(0.25, 0.75),
           retrograde=(0.75, 0.25)):
    return struct.pack(
        "<IIIIQQffffffIIQQ", MAGIC, VERSION, STRUCT_SIZE, sequence,
        frame, timestamp, *prograde, *retrograde, speed, 0.0, flags, 0, 0, 0,
    )


class TelemetryTests(unittest.TestCase):
    def setUp(self):
        self.clock = patch("telemetry.time.monotonic", return_value=10.0)
        self.now = self.clock.start()
        self.addCleanup(self.clock.stop)
        self.reader = TelemetryReader(max_age_seconds=0.5)
        self.addCleanup(self.reader.close)
        self.write()

    def write(self, **kwargs):
        if self.reader._map is not None:
            self.reader._map.close()
        self.reader._map = io.BytesIO(packet(**kwargs))

    def test_roundtrip(self):
        frame = self.reader.read()
        self.assertIsNotNone(frame)
        self.assertEqual(frame.speed, 120.0)
        self.assertEqual(frame.prograde_u, 0.25)
        self.assertEqual(frame.age_seconds, 0.0)

    def test_default_grace_covers_the_short_publish_gaps(self):
        # The flight of 2026-12-13 hid the indicator on gaps of about 0.5 s, and some of about 1 s. The default
        # grace has to outlast those; a feed that is actually gone still goes stale.
        reader = TelemetryReader()
        self.addCleanup(reader.close)
        reader._map = io.BytesIO(packet())
        self.assertIsNotNone(reader.read())
        self.now.return_value = 11.0
        self.assertIsNotNone(reader.read())
        self.now.return_value = 11.3
        self.assertIsNone(reader.read())
        self.assertIn("stale telemetry", reader.last_error)

    def test_repeated_reads_do_not_refresh_stale_frame(self):
        self.reader.read()
        for elapsed in (0.1, 0.3, 0.5):
            self.now.return_value = 10.0 + elapsed
            self.assertAlmostEqual(self.reader.read().age_seconds, elapsed)
        self.now.return_value = 10.501
        self.assertIsNone(self.reader.read())
        self.assertIn("stale telemetry", self.reader.last_error)

    def test_new_publication_recovers_after_stall(self):
        self.reader.read()
        self.now.return_value = 11.0
        self.assertIsNone(self.reader.read())
        self.write(sequence=4)
        self.assertEqual(self.reader.read().age_seconds, 0.0)
        self.assertEqual(self.reader.last_error, "")

    def test_sequence_wrap_is_progress(self):
        self.write(sequence=0xFFFFFFFE)
        self.reader.read()
        self.now.return_value = 11.0
        self.write(sequence=0)
        self.assertIsNotNone(self.reader.read())

    def test_publisher_restart_is_progress(self):
        self.reader.read()
        self.now.return_value = 11.0
        self.write(timestamp=200)
        self.assertIsNotNone(self.reader.read())

    def test_odd_sequence_rejected(self):
        self.write(sequence=3)
        self.assertIsNone(self.reader.read())
        self.assertIn("no stable frame", self.reader.last_error)

    def test_bad_contract_rejected(self):
        for offset in (0, 4, 8):
            with self.subTest(offset=offset):
                raw = bytearray(packet())
                struct.pack_into("<I", raw, offset, 0)
                self.reader._map = io.BytesIO(raw)
                self.assertIsNone(self.reader.read())
                self.assertIn("unrecognized", self.reader.last_error)

    def test_invalid_speed_rejected(self):
        for speed in (math.nan, math.inf, -1.0):
            with self.subTest(speed=speed):
                self.write(speed=speed)
                self.assertIsNone(self.reader.read())
                self.assertIn("speed", self.reader.last_error)

    def test_nonfinite_valid_markers_rejected(self):
        for flags, coords in (
            (FLAG_PROGRADE_VALID, {"prograde": (math.nan, 0.5)}),
            (FLAG_RETROGRADE_VALID, {"retrograde": (0.5, math.inf)}),
        ):
            with self.subTest(flags=flags):
                self.write(flags=flags, **coords)
                self.assertIsNone(self.reader.read())
                self.assertIn("coordinates", self.reader.last_error)

    def test_inactive_marker_and_offscreen_coordinates_allowed(self):
        self.write(prograde=(-2.0, 3.0), retrograde=(math.nan, math.nan))
        self.assertIsNotNone(self.reader.read())

    def test_close_clears_progress_history(self):
        self.reader.read()
        self.reader.close()
        self.now.return_value = 11.0
        self.write()
        self.assertIsNotNone(self.reader.read())

    def test_mock_writer_commits_sequence_last_and_wraps(self):
        class RecordingMap(io.BytesIO):
            def __init__(self):
                super().__init__(bytes(4096))
                self.writes = []

            def write(self, data):
                self.writes.append((self.tell(), bytes(data)))
                return super().write(data)

        mapping = RecordingMap()
        with patch("telemetry.mmap.mmap", return_value=mapping):
            publisher = TelemetryPublisher()
        self.addCleanup(publisher.close)
        publisher._stable = 0xFFFFFFFE
        publisher.publish((0.2, 0.3), (0.8, 0.7), 12, 1, 42)
        self.assertEqual(mapping.writes[0], (12, struct.pack("<I", 0xFFFFFFFF)))
        self.assertEqual(struct.unpack_from("<I", mapping.writes[1][1], 12)[0], 0xFFFFFFFF)
        self.assertEqual(mapping.writes[-1], (12, bytes(4)))
        self.reader._map = mapping
        self.assertEqual(self.reader.read().frame, 42)

    @unittest.skipUnless(__import__("sys").platform == "win32", "needs Windows' named shared memory")
    def test_reader_before_publisher_does_not_create_mapping(self):
        name = "Local\\FlightVectorTest_" + uuid.uuid4().hex
        reader = TelemetryReader(name=name)
        self.addCleanup(reader.close)
        self.assertIsNone(reader.read())
        self.assertIn("mapping unavailable", reader.last_error)
        self.assertIsNone(reader._map)
        publisher = TelemetryPublisher(name=name)
        self.addCleanup(publisher.close)
        publisher.publish((0.2, 0.3), (0.8, 0.7), 12, 1, 42)
        self.assertEqual(reader.read().frame, 42)


if __name__ == "__main__":
    unittest.main()
