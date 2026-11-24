"""Passive Prüfung der Verkabelung: der Adapter liest nur, an der Lampe ändert sich nichts."""

import time
import unittest

from lamp_rig import LED, LampTest, tearDownModule  # noqa: F401 — Lampe danach vollständig zurücksetzen

EINGAENGE = ["encoder_sw", "encoder_clk", "encoder_dt", "boot"]  # Ruhezustand: HIGH


class VerkabelungTest(LampTest):

    def test_adapter_antwortet(self):
        result, _ = self.rig.cmd("ping")
        self.assertTrue(result.startswith("pong testrig"), result)

    def test_eingaenge_in_ruhelage(self):
        """Taster und Drehgeber (in der Rastung) liegen über die Pull-ups der Lampe HIGH."""
        for name in EINGAENGE:
            with self.subTest(signal=name):
                self.assertEqual(self.rig.level(name), 1, f"{name} ist LOW – Leitung oder Lampe prüfen")

    def test_eingaenge_verbunden(self):
        """Durchgangstest: Mit Pull-down des Adapters bleibt eine verbundene Leitung HIGH,
        eine offene fällt auf LOW."""
        for name in EINGAENGE:
            pin = self.rig.project.signal(name).pin
            with self.subTest(signal=name):
                try:
                    self.rig.cmd(f"mode {pin} pd")
                    self.assertEqual(int(self.rig.cmd(f"get {pin}")[0]), 1, f"{name} (C6 GPIO{pin}) scheint offen")
                finally:
                    self.rig.cmd(f"mode {pin} z")

    def test_status_led_blinkt(self):
        """Die Status-LED blinkt, solange die Lampe wach ist (doc/bedienung.md)."""
        self.ensure_awake()
        seq = self.rig.mark("Status-LED beobachten")
        self.rig.wait(rf"^pin {self.rig.project.signal(LED).pin} ", after=seq, timeout=7, src=["evt"])

    def test_serielles_log_kommt_an(self):
        """Die Lampe meldet jede Minute den WLAN-Zustand ("WiFi: …") über GPIO21."""
        self.ensure_awake()
        # Kam in der letzten Minute schon etwas, reicht das als Beleg; sonst warten
        if any(e.ts > time.time() - 65 for e in self.rig.log(src=["uart0"], limit=200)):
            return
        self.rig.wait(r"^WiFi: ", timeout=65, src=["uart0"])


if __name__ == "__main__":
    unittest.main()
