"""Heimnetz-Tests: Lampe mit dem Testnetz des Adapters verbunden, Zugriff über ihre Heimnetz-Adresse.

Läuft gegen das normale Image: Die Test-Config (Testnetz als externes WLAN, NTP-Server = Adapter, 8,5 dBm,
kein Deep Sleep, Hotspot bleibt an) setzt HeimnetzTest über die serielle Befehlszeile und stellt am Ende
alles zurück. Die Uhrzeit kommt vom NTP-Server des Adapters (rig ntp) — kein Internet nötig.
Voraussetzung: Adapter-RX der Lampe verdrahtet (C6 GPIO19 → C3 GPIO20, doc/testrig.md).

Start:  rig test test_heimnetz
Reihenfolge über die Namen test_01 … (unittest sortiert alphabetisch); die späteren Tests trennen das
Heimnetz und verbinden es wieder. Verbindungsaufbau, Kanal und Verhalten bei Router-Problemen prüft test_sitzung.
"""

import json
import re
import time
import unittest

from testrig.api import RigError

from lamp_rig import HeimnetzTest



class HeimnetzZugangTest(HeimnetzTest):

    token = ""

    def _token(self) -> str:
        if not HeimnetzZugangTest.token:
            status, tok = self.login()
            self.assertEqual(status, 200, tok)
            HeimnetzZugangTest.token = tok
        return HeimnetzZugangTest.token

    def _wait_log(self, pattern: str, after: int, timeout: float) -> None:
        self.rig.wait(pattern, after=after, timeout=timeout, src=["uart0"])

    # -- Uhrzeit per NTP vom Adapter (ohne Internet) ------------------------------

    def _clock(self) -> dict:
        status, body = self.home("GET", "/get_system_info", token=self._token())
        self.assertEqual(status, 200)
        return json.loads(body)["clock"]

    def test_01a_ntp_vom_adapter_stellt_uhr(self):
        """Mit dem Testnetz verbunden fragt die Lampe den NTP-Server des Adapters; die Uhr geht danach auf
        ±2 s wie dieser PC, Bezug „ntp“."""
        seq = self.rig.mark("NTP von Hand")
        self.console("sync")
        self.rig.wait(r"NTP sync", after=seq, timeout=20, src=["uart0"])
        self.assertGreaterEqual(self.rig.ntp_status()["requests"], 1)
        c = self._clock()
        self.assertEqual(c["ref"], "ntp", c)
        self.assertLessEqual(abs(c["now"] - time.time()), 2, c)

    def test_01b_ntp_korrigiert_falsche_uhr(self):
        """Uhr der Lampe um 10 min zurückstellen (Uhrzeit „vom Gerät“), dann NTP: die gemessene Abweichung
        liegt bei +10 min und die Uhr stimmt wieder."""
        wrong_ms = int((time.time() - 600) * 1000)
        status, _ = self.home("POST", "/set_time", json.dumps({"unixMs": wrong_ms}), token=self._token())
        self.assertEqual(status, 200)
        t0 = time.monotonic()
        while abs(self._clock()["now"] - (time.time() - 600)) > 3:
            self.assertLess(time.monotonic() - t0, 5, "Uhr wurde nicht zurückgestellt")
            time.sleep(0.3)
        seq = self.rig.mark("NTP nach falscher Uhr")
        self.console("sync")
        drift = self.rig.wait(r"NTP sync: drift [+-]?\d+ms", after=seq, timeout=20, src=["uart0"])
        drift_ms = int(re.search(r"drift ([+-]?\d+)ms", drift.text).group(1))
        self.assertAlmostEqual(drift_ms, 600_000, delta=5_000)
        self.assertLessEqual(abs(self._clock()["now"] - time.time()), 2)

    # -- Zugriff und Anmeldung ----------------------------------------------------

    def test_02_seite_offen_api_nur_mit_anmeldung(self):
        status, _ = self.home("GET", "/", timeout=15)
        self.assertEqual(status, 200, "Startseite muss ohne Anmeldung kommen")
        for path in ("/ping", "/get_config", "/get_system_config"):
            with self.subTest(path=path):
                self.assertEqual(self.home("GET", path)[0], 401)
        self.assertEqual(self.home("POST", "/set_option", '{"option":"warnings","enabled":true}')[0], 401)

    def test_03_login_falsches_passwort(self):
        status, msg = self.login("ganz-falsch-1")
        self.assertEqual(status, 401, msg)

    def test_04_login_und_token(self):
        tok = self._token()
        self.assertRegex(tok, r"^[0-9a-f]{32}$")
        self.assertEqual(self.home("GET", "/ping", token=tok), (200, "pong"))
        bad = tok[:-1] + ("0" if tok[-1] != "0" else "1")
        self.assertEqual(self.home("GET", "/ping", token=bad)[0], 401)

    def test_05_netzinfo_ueber_heimnetz(self):
        status, body = self.home("GET", "/get_net_info", token=self._token())
        self.assertEqual(status, 200)
        data = json.loads(body)
        self.assertEqual(data["via"], "home")
        self.assertTrue(data["loginRequired"])
        self.assertEqual(data["sta"]["ip"], self.ip)

    def test_06_push_verbindung_mit_token(self):
        self.assertIn("event: hello", self.rig.sse(f"http://{self.ip}/events?token={self._token()}", seconds=3))

    def test_07_werkzeuge_nur_am_hotspot(self):
        """Suche und Test trennen kurz das Heimnetz → über das Heimnetz 409. (Die Optimierung darf auch über das
        Heimnetz; ihr Lauf dauert Minuten und wird hier nicht gestartet.)"""
        self.assertEqual(self.home("POST", "/trigger_wifi_scan", "{}", token=self._token())[0], 409)

    def test_08_unbekannte_adresse_404(self):
        self.assertEqual(self.home("GET", "/gibt-es-nicht")[0], 404)

    # -- WLAN-Test der Lampe (Befehlszeile) -----------------------------------------

    def _wifi_test(self, ssid: str, pw: str) -> str:
        self.assertEqual(self.console(f"test {ssid} {pw}".rstrip()), "ok")
        t0 = time.monotonic()
        while time.monotonic() - t0 < 25:
            r = json.loads(self.console("test?"))
            if r["status"] == "done":
                return r["result"]
            time.sleep(1)
        self.fail("WLAN-Test nicht fertig geworden")

    def test_09_wlan_test_richtiges_und_falsches_passwort(self):
        """Der Verbindungstest erkennt das Testnetz und ein falsches Passwort; danach verbindet die Lampe
        das gespeicherte Heimnetz wieder."""
        self.assertEqual(self._wifi_test(self.net_ssid, self.net_pw), "ok")
        self.wait_home_connected()
        self.assertEqual(self._wifi_test(self.net_ssid, "falsches-pw-123"), "wrong_password")
        self.wait_home_connected()
        self.assertEqual(self._wifi_test("Lampe-gibt-es-nicht", "egal-12345"), "not_found")
        self.wait_home_connected()

    # -- Hotspot zu bei Bedienung über das Heimnetz ----------------------------------

    def _wait_hotspot_closed(self, seq: int) -> None:
        """Angemeldete Anfrage übers Heimnetz → Hotspot zu (niemand am Hotspot), Heimnetz bleibt bedienbar."""
        self.assertEqual(self.home("GET", "/ping", token=self._token()), (200, "pong"))
        self._wait_log(r"Hotspot off: used via home network", seq, 5)
        n = self.net()
        self.assertFalse(n["ap"]["on"], n)
        self.assertTrue(n["sta"]["connected"], n)
        self.assertEqual(self.home("GET", "/ping", token=self._token()), (200, "pong"))

    def test_10_hotspot_zu_nach_anmeldung_und_wieder_auf(self):
        """Hotspot geht zu, sobald die Lampe angemeldet übers Heimnetz bedient wird; „ap on“ öffnet ihn wieder,
        und er bleibt dann offen. Neue Sitzung, weil die Anfragen der Tests davor den Hotspot schon geschlossen haben."""
        self.console("ap off")
        self.console("ap on")
        self.wait_home_connected()
        self._wait_hotspot_closed(self.rig.mark("Hotspot zu"))
        seq = self.rig.mark("Hotspot wieder auf")
        self.console("ap on")
        self._wait_log(r"Hotspot on again \(request\)", seq, 5)
        self.assertEqual(self.home("GET", "/ping", token=self._token()), (200, "pong"))
        time.sleep(1)
        n = self.net()
        self.assertTrue(n["ap"]["on"], n)
        self.assertTrue(n["sta"]["connected"], n)

    # -- Trennen und Wiederverbinden ------------------------------------------------

    def test_11_schalter_aus_trennt_ein_verbindet(self):
        """„Heimnetz mit dem Hotspot verbinden“: aus → Heimnetz getrennt, Hotspot bleibt; ein → verbunden."""
        self.wait_home_connected()
        seq = self.rig.mark("Schalter aus")
        self.console('set {"homeWithHotspot":false}')
        self._wait_log(r"STA off \(setting\)|STA off after", seq, 75)  # ein laufender Abgleich darf fertig werden
        n = self.net()
        self.assertFalse(n["sta"]["on"], n)
        self.assertTrue(n["ap"]["on"], n)
        seq = self.rig.mark("Schalter ein")
        self.console('set {"homeWithHotspot":true}')
        self._wait_log(r"STA IP:", seq, 30)
        self.assertEqual(self.home("GET", "/ping", token=self._token()), (200, "pong"))

    def test_12_hotspot_aus_trennt_heimnetz(self):
        """Geht der Hotspot aus, geht das Heimnetz mit; danach antwortet die Lampe dort nicht mehr."""
        self.wait_home_connected()
        seq = self.rig.mark("Hotspot aus")
        self.console("ap off")
        self._wait_log(r"STA off with hotspot|STA off after", seq, 75)
        n = self.net()
        self.assertFalse(n["ap"]["on"], n)
        self.assertFalse(n["sta"]["on"], n)
        with self.assertRaises(RigError):
            self.home("GET", "/ping", token=self._token(), timeout=4)

    def test_13_hotspot_wieder_an_wenn_heimnetz_weg(self):
        """Hotspot zu (Bedienung übers Heimnetz), dann fällt das Heimnetz weg → Hotspot geht wieder an."""
        self.console("ap on")  # neue Sitzung (test_12 hat sie beendet)
        self.wait_home_connected()
        self._wait_hotspot_closed(self.rig.mark("Hotspot zu"))
        seq = self.rig.mark("Testnetz aus")
        self.net_off()
        try:
            self._wait_log(r"Hotspot on again \(home gone\)", seq, 20)
            n = self.net()
            self.assertTrue(n["ap"]["on"], n)
        finally:
            self.net_on()


if __name__ == "__main__":
    unittest.main()
