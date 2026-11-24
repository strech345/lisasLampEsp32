"""Heimnetz-Tests: Lampe mit dem Testnetz des Adapters verbunden, Zugriff über ihre Heimnetz-Adresse.

Läuft gegen das normale Image: Die Test-Config (Testnetz als externes WLAN, NTP-Server = Adapter, 15 dBm,
kein Deep Sleep, Hotspot bleibt an) setzt HeimnetzTest über die serielle Befehlszeile und stellt am Ende
alles zurück. Die Uhrzeit kommt vom NTP-Server des Adapters (rig ntp) — kein Internet nötig.
Voraussetzung: Adapter-RX der Lampe verdrahtet (C6 GPIO19 → C3 GPIO20, doc/testrig.md).

Start:  rig test test_heimnetz
Reihenfolge über die Namen test_01 … (unittest sortiert alphabetisch); die späteren Tests trennen das
Heimnetz und verbinden es wieder.
"""

import json
import re
import time
import unittest

from testrig.api import RigError

from lamp_rig import HeimnetzTest, TESTNET_CHANNEL, tearDownModule  # noqa: F401 — Lampe danach vollständig zurücksetzen

RECONNECT_MAX_S = 90  # Verlust → neuer Versuch nach HOME_RETRY_MS (60 s) + Verbindungsaufbau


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

    # -- Verbindung ---------------------------------------------------------------

    def test_01_hotspot_und_heimnetz_auf_einem_kanal(self):
        """Hotspot an, Heimnetz verbunden, beide auf dem Kanal des Testnetzes (ein Funkteil)."""
        n = self.net()
        self.assertTrue(n["ap"]["on"], n)
        self.assertTrue(n["sta"]["connected"], n)
        self.assertTrue(n["sta"]["ip"].startswith("192.168.4."), n)
        self.assertEqual(n["sta"]["ch"], TESTNET_CHANNEL, n)
        self.assertEqual(n["ap"]["ch"], TESTNET_CHANNEL, n)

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
        """Suche/Test/Optimierung trennen kurz das Heimnetz → über das Heimnetz 409."""
        for path in ("/trigger_wifi_scan", "/trigger_wifi_tune"):
            with self.subTest(path=path):
                self.assertEqual(self.home("POST", path, "{}", token=self._token())[0], 409)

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

    # -- Trennen und Wiederverbinden ------------------------------------------------

    def test_10_wiederverbinden_nach_verlust(self):
        """Testnetz kurz weg: Die Lampe verbindet neu, sobald es wieder da ist (Hotspot läuft weiter)."""
        seq = self.rig.mark("Testnetz aus")
        self.net_off()
        self._wait_log(r"STA lost|STA failed", seq, 40)
        self.net_on()
        seq = self.rig.mark("Testnetz wieder an")
        self._wait_log(r"STA IP:", seq, RECONNECT_MAX_S)
        self.assertEqual(self.home("GET", "/ping", token=self._token()), (200, "pong"))
        self.assertTrue(self.net()["ap"]["on"])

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


if __name__ == "__main__":
    unittest.main()
