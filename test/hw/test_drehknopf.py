"""Drehknopf über den Adapter bedienen und die Reaktion im seriellen Log prüfen.

Die Tests stellen den Ausgangszustand so weit wie möglich wieder her:
Drehen wird zurückgedreht, ein gestarteter Gute-Nacht-Modus wieder beendet.
"""

import re
import time
import unittest

from lamp_rig import LampTest, tearDownModule  # noqa: F401 — Lampe danach vollständig zurücksetzen

ROTATED = r"Rotary encoder rotated by (-?\d+), changing brightness from (\d+) to (-?\d+)"


class DrehknopfTest(LampTest):

    def setUp(self):
        self.ensure_awake()
        # Kurz Ruhe lassen: Direkt nach einem Zustandswechsel (z. B. Gerät trennt sich vom Hotspot →
        # Hotspot-Animation) gingen schnelle Drehimpulse (2 ms je Flanke) gelegentlich verloren.
        time.sleep(1.0)

    def _turn(self, detents: int):
        """Eine Raste drehen → (gemeldete Richtung, Helligkeit vorher, Helligkeit nachher roh)."""
        with self.rig.expect(ROTATED, timeout=3, src=["uart0"]) as ex:
            self.rig.turn(detents)
        value, before, after = map(int, re.search(ROTATED, ex.entry.text).groups())
        return value, before, after

    def test_drehen_aendert_helligkeit(self):
        """Eine Raste nach rechts = eine Stufe heller, zurückdrehen stellt die Helligkeit wieder her."""
        value, before, _ = self._turn(+1)
        self.assertEqual(value, 1, "Drehrichtung vertauscht → in rig.toml [encoders.knob] invert = true setzen")
        if before == 7:
            # schon maximal: erst runter, dann wieder hoch
            value, b2, a2 = self._turn(-1)
            self.assertEqual((value, b2, a2), (-1, 7, 6))
            self._turn(+1)
        else:
            value, b2, a2 = self._turn(-1)
            self.assertEqual((value, b2, a2), (-1, before + 1, before))

    def test_kurzer_druck(self):
        """Kurzer Druck wird erkannt (Wirkung je nach Zustand, siehe doc/bedienung.md)."""
        seq = self.rig.mark("kurzer Druck")
        with self.rig.expect(r"ShortClick Event!", timeout=3, src=["uart0"]):
            self.rig.press("encoder_sw", 150)
        # Gute Nacht gestartet? → mit zweitem Druck wieder beenden
        try:
            self.rig.wait(r"activate good night", after=seq, timeout=1.5, src=["uart0"])
        except TimeoutError:
            return
        with self.rig.expect(r"stop good night", timeout=3, src=["uart0"]):
            self.rig.press("encoder_sw", 150)


if __name__ == "__main__":
    unittest.main()
