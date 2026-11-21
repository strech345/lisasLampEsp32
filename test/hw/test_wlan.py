"""WLAN-Tests: Hotspot per langem Druck starten, Adapter einwählen, Weboberfläche abfragen.

Der Hotspot bleibt danach an und schaltet sich nach der eingestellten Laufzeit
(Standard 10 min ohne Bedienung) von selbst ab. Das Passwort kommt aus
include/secrets.h (WLAN-Profil "lamp" in rig.toml); wurde es in der Lampe
geändert, schlägt die Einwahl fehl.
"""

import json
import sys
import time
import unittest

from testrig.api import RigError

from lamp_rig import LampTest

PROFILE = "lamp"
WEB_READY_MAX_S = 5  # so lange darf die Weboberfläche nach der Einwahl auf sich warten lassen


class WlanTest(LampTest):
    """Reihenfolge über die Namen test_1 … test_5 (unittest sortiert alphabetisch)."""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.ssid, _ = cls.rig.project.wifi_profile(PROFILE)
        cls.joined = None

    @classmethod
    def tearDownClass(cls):
        try:
            cls.rig.wifi_off()
        finally:
            super().tearDownClass()

    def _hotspot_visible(self) -> dict | None:
        return next((n for n in self.rig.wifi_scan() if n["ssid"] == self.ssid), None)

    def _ensure_joined(self):
        if WlanTest.joined is None:
            self.skipTest("Adapter nicht im Hotspot (test_1 fehlgeschlagen)")

    def test_1_hotspot_per_langem_druck(self):
        """2 s halten startet den Hotspot; der Adapter sieht ihn und wählt sich ein."""
        self.ensure_awake()
        if not self._hotspot_visible():
            with self.rig.expect(r"AP aktiv", timeout=8, src=["uart0"]):
                self.rig.press("encoder_sw", 2500)
        net = None
        for _ in range(3):  # Beacons brauchen nach dem Start einen Moment
            net = self._hotspot_visible()
            if net:
                break
        self.assertIsNotNone(net, f"Hotspot '{self.ssid}' im Scan nicht gefunden")
        joined = self.rig.wifi_join(PROFILE)
        self.assertTrue(joined.get("ip", "").startswith("4.3.2."), joined)
        # Befund (21.11.2026): Mit 80 MHz CPU-Takt gingen nach der Einwahl 10–20 s lang Pakete
        # verloren, seit 160 MHz nicht mehr (doc/testrig.md). Wartezeit weiter messen und ausgeben.
        t0 = time.monotonic()
        while True:
            try:
                if self.rig.http("GET", "/ping", timeout=2)[0] == 200:
                    break
            except RigError:
                pass
            self.assertLess(time.monotonic() - t0, WEB_READY_MAX_S, "Weboberfläche nach Einwahl nicht erreichbar")
            time.sleep(1)
        print(f"\n    Weboberfläche {time.monotonic() - t0:.1f} s nach der Einwahl erreichbar", file=sys.stderr)
        WlanTest.joined = joined

    def test_2_ping(self):
        self._ensure_joined()
        status, body = self.rig.http("GET", "/ping")
        self.assertEqual((status, body.strip()), (200, "pong"))

    def test_3_status_als_json(self):
        self._ensure_joined()
        status, body = self.rig.http("GET", "/get_status")
        self.assertEqual(status, 200)
        data = json.loads(body)
        for key in ("systemTime", "clockSynced", "staActive"):
            self.assertIn(key, data)

    def test_4_anfrage_erscheint_im_seriellen_log(self):
        """Die Startseite wird ausgeliefert und die Lampe protokolliert den Aufruf."""
        self._ensure_joined()
        with self.rig.expect(r"handleRoot: /", timeout=5, src=["uart0"]):
            status, _ = self.rig.http("GET", "/", timeout=15)
        self.assertEqual(status, 200)

    def test_5_push_verbindung(self):
        """/events (Server-Sent Events) begrüßt jeden neuen Client mit 'hello'."""
        self._ensure_joined()
        lines = self.rig.sse("/events", seconds=3)
        self.assertIn("event: hello", lines)


if __name__ == "__main__":
    unittest.main()
