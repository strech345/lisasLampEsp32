"""Gemeinsame Basis der Hardware-Tests für Lizas Lampe (esp-testrig).

Die Tests laufen gegen die echte Lampe: Ein ESP32-C6 (Test-Adapter) drückt den
Drehknopf, liest Status-LED und serielles Log mit und wählt sich in den Hotspot
ein. Verdrahtung und Einrichtung: doc/testrig.md, Signalnamen: rig.toml.

Start:  rig test                (alle)      rig test test_wlan   (ein Modul)
"""

from __future__ import annotations

import time
import unittest

from testrig.api import Rig

LED = "status_led"  # Signalname der blauen Status-LED in rig.toml


class LampTest(unittest.TestCase):
    """Basisklasse: verbindet sich mit dem Adapter und startet das Mitlesen.

    Ist der Adapter nicht verbunden, werden alle Tests der Klasse übersprungen.
    """

    rig: Rig

    @classmethod
    def setUpClass(cls):
        cls.rig = Rig()
        if not cls.rig.connected():
            cls.rig.close()
            raise unittest.SkipTest("Test-Adapter nicht verbunden (rig status)")
        cls.rig.up()  # UART der Lampe öffnen, Status-LED und RDS-Strom überwachen

    @classmethod
    def tearDownClass(cls):
        cls.rig.release()  # keine Leitung zur Lampe bleibt gezogen
        cls.rig.close()

    # -- Hilfen ---------------------------------------------------------------

    def lamp_awake(self, window: float = 6.5) -> bool:
        """Ist die Lampe wach? Erkennbar an Blinken der Status-LED (Pause höchstens
        4 s) oder an einer Zeile im seriellen Log innerhalb von ``window`` Sekunden."""
        led_pin = self.rig.project.signal(LED).pin
        now = time.time()
        for e in reversed(self.rig.log(src=["evt", "uart0"], limit=2000)):
            if e.ts < now - window:
                break
            if e.src == "uart0" or e.text.startswith(f"pin {led_pin} "):
                return True
        seq = self.rig.mark("Lampe wach?")
        try:
            self.rig.wait(rf"^pin {led_pin} ", after=seq, timeout=window, src=["evt"])
            return True
        except TimeoutError:
            return any(e.src == "uart0" for e in self.rig.log(after=seq, src=["uart0"]))

    def ensure_awake(self) -> None:
        """Weckt die Lampe bei Bedarf mit einem kurzen Druck (wird beim Aufwachen
        ignoriert) oder überspringt den Test."""
        if self.lamp_awake():
            return
        seq = self.rig.mark("Lampe wecken")
        self.rig.press("encoder_sw", 150)
        try:
            self.rig.wait(r"Encoder: Ruhepegel", after=seq, timeout=10, src=["uart0"])
        except TimeoutError:
            self.skipTest("Lampe schläft und lässt sich nicht wecken")
        time.sleep(1.0)
