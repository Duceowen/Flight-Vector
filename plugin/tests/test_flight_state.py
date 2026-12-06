import unittest

import flight_state as fs


def state(flags, flags2=0, gui=0):
    s = fs.FlightState()
    s.update({"event": "Status", "Flags": flags, "Flags2": flags2, "GuiFocus": gui})
    return s


class FlightStateTests(unittest.TestCase):
    def test_normal_space_in_ship_shows(self):
        self.assertTrue(state(fs.IN_MAIN_SHIP).visible)
        self.assertTrue(state(fs.IN_FIGHTER).visible)

    def test_hidden_cases(self):
        cases = {
            "supercruise": state(fs.IN_MAIN_SHIP | fs.SUPERCRUISE),
            "hyperspace": state(fs.IN_MAIN_SHIP | fs.FSD_JUMP | fs.SUPERCRUISE),
            "docked": state(fs.IN_MAIN_SHIP | fs.DOCKED),
            "landed": state(fs.IN_MAIN_SHIP | fs.LANDED),
            "in-srv": state(fs.IN_SRV),
            "on-foot": state(0, fs.ON_FOOT),
            "in-taxi": state(fs.IN_MAIN_SHIP, fs.IN_TAXI),
            "full-screen-panel": state(fs.IN_MAIN_SHIP, gui=6),
        }
        for reason, s in cases.items():
            self.assertFalse(s.visible, reason)
            self.assertEqual(s.hidden_reason(), reason)

    def test_cockpit_panels_do_not_hide(self):
        for gui in (0, 1, 2, 3, 4):
            self.assertTrue(state(fs.IN_MAIN_SHIP, gui=gui).visible, gui)

    def test_unknown_until_first_status(self):
        s = fs.FlightState()
        self.assertEqual(s.hidden_reason(), "no-status-yet")
        s.update({"event": "Status"})          # a status with no Flags (game at the menu) keeps it unknown
        self.assertFalse(s.visible)

    def test_bad_entries_ignored(self):
        s = state(fs.IN_MAIN_SHIP)
        s.update(None)
        s.update({"Flags": "garbage"})
        self.assertTrue(s.visible)


if __name__ == "__main__":
    unittest.main()
