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

    def test_a_brief_dip_under_the_threshold_does_not_hide(self):
        # Flight 2026-12-13: 1 tick, and 27 ticks (~0.3 s), of below-deadzone while the last speed was still ~300 m/s.
        self.assertFalse(fs.dip_hides(0.0, True))
        self.assertFalse(fs.dip_hides(0.3, True))
        self.assertTrue(fs.dip_hides(0.4, True))
        self.assertTrue(fs.dip_hides(1.4, True))          # a real second under the threshold still hides
        self.assertTrue(fs.dip_hides(0.0, False))         # spooling up from a stop hides at once

    def test_deadzone_hysteresis_and_fast_grace(self):
        # Hidden -> needs >= deadzone (2.0) to show; once shown -> stays shown down to 0.6 * deadzone (1.2).
        self.assertTrue(fs.is_below_deadzone(1.8, 2.0, False))
        self.assertFalse(fs.is_below_deadzone(2.0, 2.0, False))
        self.assertFalse(fs.is_below_deadzone(1.5, 2.0, True))
        self.assertFalse(fs.is_below_deadzone(1.2, 2.0, True))
        self.assertTrue(fs.is_below_deadzone(1.19, 2.0, True))
        # When previous speed > 15 m/s, grace stretches from 0.4 s to 0.8 s.
        self.assertFalse(fs.dip_hides(0.5, True, previous_speed=20.0))
        self.assertFalse(fs.dip_hides(0.79, True, previous_speed=20.0))
        self.assertTrue(fs.dip_hides(0.8, True, previous_speed=20.0))
        self.assertTrue(fs.dip_hides(0.4, True, previous_speed=10.0))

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


class VehicleTests(unittest.TestCase):
    """From real journals: the Nomad launches with LaunchFighter, docks with DockSRV (SRVType lander01) and sets "in SRV"."""

    def test_nomad_shows_although_flagged_as_srv(self):
        s = state(fs.IN_SRV)
        self.assertEqual(s.hidden_reason(), "in-srv")          # nothing known yet: as before
        s.note_journal({"event": "LaunchFighter", "Loadout": "galactic", "ID": 49, "PlayerControlled": True})
        self.assertTrue(s.visible)
        s.note_journal({"event": "Disembark", "SRV": True})     # out on foot and back in
        s.note_journal({"event": "Embark", "SRV": True})
        self.assertTrue(s.visible)
        s.note_journal({"event": "DockSRV", "SRVType": "lander01", "SRVType_Localised": "Nomad", "ID": 49})
        self.assertEqual(s.hidden_reason(), "in-srv")

    def test_fighters_show(self):
        s = state(fs.IN_FIGHTER)
        s.note_journal({"event": "LaunchFighter", "Loadout": "one", "ID": 3, "PlayerControlled": True})
        self.assertTrue(s.visible)

    def test_ground_srvs_hide(self):
        for kind, shown in (("testbuggy", "SRV Scarab"), ("combat_multicrew_srv_01", "SRV Scorpion"), ("mev_rhino", "SRV Rhino")):
            s = state(fs.IN_SRV)
            s.note_journal({"event": "LaunchSRV", "SRVType": kind, "SRVType_Localised": shown, "PlayerControlled": True})
            self.assertEqual(s.hidden_reason(), "in-srv", kind)

    def test_other_launched_vessels_show(self):
        s = state(fs.IN_SRV)
        s.note_journal({"event": "LaunchSRV", "SRVType": "lander01", "SRVType_Localised": "Nomad", "PlayerControlled": True})
        self.assertTrue(s.visible)

    def test_a_crew_launch_changes_nothing(self):
        s = state(fs.IN_SRV)
        s.note_journal({"event": "LaunchFighter", "Loadout": "one", "ID": 3, "PlayerControlled": False})
        self.assertEqual(s.hidden_reason(), "in-srv")


if __name__ == "__main__":
    unittest.main()
