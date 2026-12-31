"""When the Flight Vector arrow should show, from Elite's Status.json (EDMC's dashboard_entry).

Shown while flying a ship, a ship-launched fighter or a ship-launched vessel (the Nomad) in normal space: planets and
"low cruise". Hidden in supercruise, during a hyperspace jump, docked, landed, in a ground SRV (Scarab, Scorpion, Rhino), on
foot, as a taxi passenger, and while a full-screen panel (galaxy or system map, FSS, DSS, codex, station services) is open.
Until the first status arrives nothing is known, so it hides.
Bit values: Frontier's Status.json documentation (Flags, Flags2, GuiFocus).

Ground SRVs and the flying ship-launched vessels both set the "in SRV" flag (journals, 2026: the Nomad, SRVType "lander01",
launches with LaunchFighter but docks with DockSRV, its cargo is "SRV" and leaving it is a Disembark with SRV true). So the flag
alone cannot tell them apart: the journal's launch events say which vehicle it is (note_journal).
"""

from __future__ import annotations

from typing import Any, Dict, Optional

DOCKED = 1 << 0
LANDED = 1 << 1
SUPERCRUISE = 1 << 4
IN_MAIN_SHIP = 1 << 24
IN_FIGHTER = 1 << 25
IN_SRV = 1 << 26
FSD_JUMP = 1 << 30

ON_FOOT = 1 << 0          # Flags2
IN_TAXI = 1 << 1          # Flags2

# The ground SRVs, by journal SRVType (and their localised names start "SRV "). Anything else launched is a flying vessel.
GROUND_SRV_TYPES = frozenset({"testbuggy", "combat_multicrew_srv_01", "mev_rhino"})

# GuiFocus values that cover the cockpit: 5 station services, 6 galaxy map, 7 system map, 8 orrery, 9 FSS, 10 SAA, 11 codex.
FULL_SCREEN_FOCUS = frozenset(range(5, 12))


class FlightState:
    def __init__(self) -> None:
        self.flags: Optional[int] = None
        self.flags2 = 0
        self.gui_focus = 0
        # The vehicle being driven or flown, from the journal: "ship", "ground-srv", "flying-vessel" (a fighter or a ship-launched
        # vessel), or "" when not known yet (EDMC started while already out in a vehicle).
        self.vehicle = ""

    def note_journal(self, entry: Dict[str, Any]) -> None:
        """A journal event from EDMC (journal_entry): keeps track of which vehicle the player is in."""
        if not isinstance(entry, dict):
            return
        event = entry.get("event")
        if event == "LaunchSRV":
            if entry.get("PlayerControlled", True) is False:
                return
            kind = str(entry.get("SRVType") or "").lower()
            shown = str(entry.get("SRVType_Localised") or "")
            ground = kind in GROUND_SRV_TYPES or shown.startswith("SRV ")
            self.vehicle = "ground-srv" if ground else "flying-vessel"
        elif event == "LaunchFighter":
            if entry.get("PlayerControlled", True) is False:
                return
            self.vehicle = "flying-vessel"
        elif event in ("DockSRV", "DockFighter", "SRVDestroyed", "FighterDestroyed", "LoadGame", "Died", "Resurrect"):
            self.vehicle = "ship"
        elif event == "Embark":
            # Back aboard from on foot: into the ship, or into the vehicle left on the ground (SRV true; which one is unchanged).
            if not entry.get("SRV") and not entry.get("Taxi") and not entry.get("Multicrew"):
                self.vehicle = "ship"
        elif event == "VehicleSwitch":
            to = str(entry.get("To") or "").lower()
            self.vehicle = "ship" if to == "mothership" else "flying-vessel" if to == "fighter" else self.vehicle

    def update(self, entry: Dict[str, Any]) -> None:
        if not isinstance(entry, dict):
            return
        if "Flags" in entry:
            try:
                self.flags = int(entry.get("Flags") or 0)
                self.flags2 = int(entry.get("Flags2") or 0)
                self.gui_focus = int(entry.get("GuiFocus") or 0)
            except (TypeError, ValueError):
                pass

    def hidden_reason(self) -> str:
        """'' when the arrow may show; otherwise why not (for the plugin's 5 s log line)."""
        f = self.flags
        if f is None:
            return "no-status-yet"
        if f & FSD_JUMP:
            return "hyperspace"
        if f & SUPERCRUISE:
            return "supercruise"
        if f & DOCKED:
            return "docked"
        if f & LANDED:
            return "landed"
        if f & IN_SRV and self.vehicle != "flying-vessel":
            return "in-srv"
        if self.flags2 & ON_FOOT:
            return "on-foot"
        if self.flags2 & IN_TAXI:
            return "in-taxi"
        if not (f & (IN_MAIN_SHIP | IN_FIGHTER)) and not (f & IN_SRV and self.vehicle == "flying-vessel"):
            return "not-flying"
        if self.gui_focus in FULL_SCREEN_FOCUS:
            return "full-screen-panel"
        return ""

    @property
    def visible(self) -> bool:
        return self.hidden_reason() == ""


# How long a speed under the user's threshold has to last before the indicator hides, when it was just clearly moving.
# One bad sample (and the ~0.3 s dips in the 2026-12-13 flight) must not blank it; a real stop still hides.
SLOW_HIDE_GRACE_S = 0.4
FAST_SLOW_HIDE_GRACE_S = 0.8
DEADZONE_HYSTERESIS = 0.6


def is_below_deadzone(speed: float, deadzone: float, was_shown: bool) -> bool:
    """Deadzone with hysteresis: once shown, only treat speed as below deadzone under 0.6 * deadzone."""
    threshold = deadzone * DEADZONE_HYSTERESIS if was_shown else deadzone
    return speed < threshold


def dip_hides(below_for: float, was_clearly_moving: bool, grace: float = SLOW_HIDE_GRACE_S,
              previous_speed: float | None = None) -> bool:
    """True when a speed under the threshold should hide the indicator.

    A ship that was just clearly above the threshold gets `grace` seconds (0.8 s when previous speed > 15 m/s),
    so a brief spin dip or bad sample does not blank it. Already slow, or never shown this flight: hide at once.
    """
    if was_clearly_moving:
        effective_grace = FAST_SLOW_HIDE_GRACE_S if (previous_speed is not None and previous_speed > 15.0) else grace
        return below_for >= effective_grace
    return True
