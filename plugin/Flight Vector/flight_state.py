"""When the Flight Vector arrow should show, from Elite's Status.json (EDMC's dashboard_entry).

Shown only while flying a ship (or fighter) in normal space: planets and "low cruise". Hidden in supercruise, during a
hyperspace jump, docked, landed, in an SRV, on foot, as a taxi passenger, and while a full-screen panel (galaxy or
system map, FSS, DSS, codex, station services) is open. Until the first status arrives nothing is known, so it hides.
Bit values: Frontier's Status.json documentation (Flags, Flags2, GuiFocus).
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

# GuiFocus values that cover the cockpit: 5 station services, 6 galaxy map, 7 system map, 8 orrery, 9 FSS, 10 SAA, 11 codex.
FULL_SCREEN_FOCUS = frozenset(range(5, 12))


class FlightState:
    def __init__(self) -> None:
        self.flags: Optional[int] = None
        self.flags2 = 0
        self.gui_focus = 0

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
        if f & IN_SRV:
            return "in-srv"
        if self.flags2 & ON_FOOT:
            return "on-foot"
        if self.flags2 & IN_TAXI:
            return "in-taxi"
        if not (f & (IN_MAIN_SHIP | IN_FIGHTER)):
            return "not-flying"
        if self.gui_focus in FULL_SCREEN_FOCUS:
            return "full-screen-panel"
        return ""

    @property
    def visible(self) -> bool:
        return self.hidden_reason() == ""
