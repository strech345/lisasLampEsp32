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
# Obergrenzen für die Einwahl (gemessen 21.11.2026 bei 160 MHz: Einwahl 1,4–2,4 s, Weboberfläche
# danach 0,1–0,5 s; mit 80 MHz lag Letzteres bei 10–20 s, siehe doc/testrig.md)
JOIN_MAX_S = 4.0       # Anmeldung + DHCP, bis der Adapter eine IP hat
WEB_READY_MAX_S = 2.0  # danach, bis /ping antwortet
JOIN_REPEAT = 3        # so oft misst test_6


class WlanTest(LampTest):
    """Reihenfolge über die Namen test_1 … test_6 (unittest sortiert alphabetisch)."""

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

    def _join_and_wait_web(self) -> tuple[float, float]:
        """Einwählen und warten, bis /ping antwortet → (Sekunden Einwahl, Sekunden bis Web).
        Bricht ab, sobald eine Obergrenze überschritten ist."""
        t0 = time.monotonic()
        try:
            joined = self.rig.wifi_join(PROFILE, timeout=JOIN_MAX_S + 6)
        except RigError as e:
            # Gelegentlich findet der Adapter den Hotspot kurz nach dem Abmelden nicht (status=1, Grund 201),
            # obwohl die Lampe nichts tut (gesehen 24.11.2026) — einmal wiederholen, ab dort messen
            if "status=1" not in str(e):
                raise
            print("\n    Einwahl wiederholt (Hotspot nicht gefunden)", file=sys.stderr)
            t0 = time.monotonic()
            joined = self.rig.wifi_join(PROFILE, timeout=JOIN_MAX_S + 6)
        join_s = time.monotonic() - t0
        self.assertTrue(joined.get("ip", "").startswith("4.3.2."), joined)
        self.assertLessEqual(join_s, JOIN_MAX_S, f"Einwahl dauerte {join_s:.1f} s (erlaubt {JOIN_MAX_S} s)")
        t1 = time.monotonic()
        while True:
            try:
                if self.rig.http("GET", "/ping", timeout=1)[0] == 200:
                    break
            except RigError:
                pass
            web_s = time.monotonic() - t1
            self.assertLess(web_s, WEB_READY_MAX_S,
                            f"Weboberfläche {web_s:.1f} s nach der Einwahl noch nicht erreichbar "
                            f"(erlaubt {WEB_READY_MAX_S} s)")
            time.sleep(0.2)
        WlanTest.joined = joined
        return join_s, time.monotonic() - t1

    def test_1_hotspot_per_langem_druck(self):
        """2 s halten startet den Hotspot; der Adapter sieht ihn und wählt sich ein."""
        self.ensure_awake()
        if not self._hotspot_visible():
            with self.rig.expect(r"AP aktiv", timeout=8, src=["uart0"]) as started:
                self.rig.press("encoder_sw", 2500)
            self.wait_home_attempt(started.seq)  # Heimnetz-Versuch stört die Einwahl
        net = None
        for _ in range(3):  # Beacons brauchen nach dem Start einen Moment
            net = self._hotspot_visible()
            if net:
                break
        self.assertIsNotNone(net, f"Hotspot '{self.ssid}' im Scan nicht gefunden")
        join_s, web_s = self._join_and_wait_web()
        print(f"\n    Einwahl {join_s:.1f} s, Weboberfläche {web_s:.1f} s danach", file=sys.stderr)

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

    def test_5a_push_verbindung_oft_trennen(self):
        """Push-Clients, die sich trennen, bringen die Lampe nicht zum Absturz (ESPAsyncWebServer 3.6.0 griff beim
        Abmelden auf einen gelöschten Listeneintrag zu — Absturz im Messlauf über das Heimnetz, 26.11.2026)."""
        self._ensure_joined()
        seq = self.rig.mark("SSE oft öffnen und schließen")
        for _ in range(10):
            self.rig.sse_open("/events")
            self.rig.sse_close()
        crashes = [e.text for e in self.rig.log(seq, ["uart0"]) if "Guru Meditation" in e.text or "rst:0x" in e.text]
        self.assertEqual(crashes, [], "Lampe ist abgestürzt")
        self.assertEqual(self.rig.http("GET", "/ping")[0], 200)


    def test_6_einwahl_dauer(self):
        """Mehrfach neu einwählen: Einwahl höchstens JOIN_MAX_S, Weboberfläche danach höchstens
        WEB_READY_MAX_S – schützt vor Rückfällen wie dem 80-MHz-Problem."""
        self._ensure_joined()
        times = []
        for i in range(JOIN_REPEAT):
            with self.subTest(einwahl=i + 1):
                self.rig.wifi_off()
                time.sleep(1)  # Lampe registriert das Abmelden (Hotspot-Animation)
                times.append(self._join_and_wait_web())
        print("\n    " + "  ".join(f"{j:.1f}+{w:.1f}s" for j, w in times), file=sys.stderr)


if __name__ == "__main__":
    unittest.main()
