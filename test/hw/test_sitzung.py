"""Bediensitzung mit Heimnetz-Zugang: Hotspot und Heimnetz nach dem Knopfdruck bei jedem Router-Zustand.

Anforderung: Nach dem Knopfdruck ist die Lampe nach spätestens ~10 s erreichbar — über den Router oder den
Hotspot. Die Anmeldung am Router dauert höchstens 5 s; scheitert sie, läuft der Hotspot auf einem festen Kanal
weiter, und bis zum nächsten Knopfdruck gibt es keinen neuen Versuch (keine Suche, die den Kanal verließe).

Router-Zustände (der Adapter spannt das Testnetz auf, Profil TESTNET): da, auf einem anderen Kanal als zuletzt,
aus, falsches Passwort, Verbindung bricht ab. Geprüft werden Zeiten (aus dem seriellen Log), Kanal des Hotspots
über die Zeit und die Einwahl des Adapters in den Hotspot.
Läuft gegen das normale Image (Test-Config über die serielle Befehlszeile, siehe HeimnetzTest).

Start:  rig test test_sitzung
"""

import re
import time
import unittest

from lamp_rig import HeimnetzTest, PROFILE, TESTNET_CHANNEL, time_limit

AP_MAX_S = 5.0          # Knopfdruck → Hotspot aktiv (Probe + ggf. Suche auf allen Kanälen)
HOME_MAX_S = 10.0       # Knopfdruck → Adresse vom Router (Suche + höchstens 5 s Anmeldung)
FAIL_MAX_S = 12.0       # Knopfdruck → Aufgabe des Heimnetzes (Suche + 5 s Anmeldung + Puffer)
QUIET_S = 3.0           # so lange danach: kein neuer Versuch, Kanal des Hotspots unverändert
OTHER_CHANNEL = 1       # Testnetz auf einem anderen Kanal als zuletzt verbunden


class SitzungTest(HeimnetzTest):
    CLASS_MAX_S = 30.0  # Vor-/Nachbereitung der Klasse ebenso begrenzt (TEST_MAX_S: Standard aus LampTest)

    @classmethod
    def setUpClass(cls):
        with time_limit(cls.CLASS_MAX_S, "setUpClass"):
            super().setUpClass()

    @classmethod
    def settings_for_tests(cls) -> dict:
        # Ohne TSF-Erfassung: sie liefe nach jeder Sitzung einige Sekunden und hielte so lange das Heimnetz an
        return {**super().settings_for_tests(), "tsfFallbackEnabled": False}

    def setUp(self):
        # Jeder Test beginnt ohne Sitzung, Adapter nicht im Hotspot, Testnetz an auf dem üblichen Kanal
        self.rig.wifi_off()
        self.console("ap off")
        self.net_on()
        # Heimnetz geht mit der Sitzung aus (ohne TSF-Erfassung sofort): kurz warten, sonst übernähme die nächste
        # Sitzung die Verbindung (TEST_MAX_S begrenzt das Warten)
        while self.net()["sta"]["on"]:
            time.sleep(0.3)

    @classmethod
    def tearDownClass(cls):
        with time_limit(cls.CLASS_MAX_S, "tearDownClass"):
            cls.rig.wifi_off()
            super().tearDownClass()

    # -- Hilfen -----------------------------------------------------------------------

    def _press(self, label: str) -> tuple[int, float]:
        """Sitzung starten (wie ein langer Druck) → (Log-Marke, Startzeit)."""
        seq = self.rig.mark(label)
        t0 = time.time()
        self.console("ap on")
        return seq, t0

    def _wait(self, pattern: str, seq: int, t0: float, max_s: float) -> float:
        """Wartet auf eine Logzeile, gibt die Zeit seit t0 zurück und prüft die Grenze."""
        e = self.rig.wait(pattern, after=seq, timeout=max_s + 5, src=["uart0"])
        dt = e.ts - t0
        print(f"  {pattern!r}: {dt:.1f} s")
        self.assertLessEqual(dt, max_s, f"{pattern} erst nach {dt:.1f} s")
        return dt

    def _quiet(self, seq: int, ch: int) -> None:
        """QUIET_S lang: Hotspot bleibt an und auf Kanal ch, kein neuer Versuch (Suche oder Anmeldung)."""
        t_end = time.monotonic() + QUIET_S
        while time.monotonic() < t_end:
            n = self.net()
            self.assertTrue(n["ap"]["on"], n)
            self.assertEqual(n["ap"]["ch"], ch, n)
            time.sleep(1)
        tries = [e.text for e in self.rig.log(seq, ["uart0"])
                 if re.search(r"STA connect|Heimnetz: (Probe|Suche)|TSF: Starte", e.text)]
        self.assertEqual(tries, [], "neuer Versuch bzw. Erfassung während der Sitzung")

    def _join_hotspot(self) -> None:
        """Adapter wählt sich in den Hotspot ein und erreicht die Weboberfläche."""
        info = self.rig.wifi_join(PROFILE)
        print(f"  Einwahl in den Hotspot: {info}")
        status, body = self.rig.http("GET", "http://4.3.2.1/ping")
        self.assertEqual((status, body), (200, "pong"))

    # -- Router-Zustände ------------------------------------------------------------------

    def test_01_router_da(self):
        """Router erreichbar: Hotspot und Heimnetz auf dem Kanal des Routers, Adresse nach ≤ 10 s."""
        seq, t0 = self._press("Knopfdruck, Router da")
        self._wait(r"AP aktiv", seq, t0, AP_MAX_S)
        self._wait(r"STA IP:", seq, t0, HOME_MAX_S)
        n = self.net()
        self.assertEqual(n["ap"]["ch"], TESTNET_CHANNEL, n)
        self.assertEqual(n["sta"]["ch"], TESTNET_CHANNEL, n)
        self.assertEqual(n["sta"]["home"], "connected", n)  # Anzeige der Weboberfläche

    def test_02_router_anderer_kanal(self):
        """Router auf einem anderen Kanal als zuletzt: Probe scheitert, eine Suche findet ihn, der Hotspot
        startet gleich auf dem neuen Kanal (kein späterer Wechsel)."""
        self.net_on(OTHER_CHANNEL)
        time.sleep(1.0)
        try:
            seq, t0 = self._press("Knopfdruck, Router auf anderem Kanal")
            self._wait(r"Suche auf allen Kanälen", seq, t0, 1.0)
            self._wait(r"AP aktiv", seq, t0, AP_MAX_S)
            self._wait(r"STA IP:", seq, t0, HOME_MAX_S)
            n = self.net()
            self.assertEqual(n["ap"]["ch"], OTHER_CHANNEL, n)
            self.assertEqual(n["sta"]["ch"], OTHER_CHANNEL, n)
            softap = [e.text for e in self.rig.log(seq, ["uart0"]) if "softAP(" in e.text]
            self.assertEqual(len(softap), 1, softap)
        finally:
            self.net_on()  # übliche Kanal; die nächste Sitzung findet ihn über die Suche

    def test_03_router_aus(self):
        """Router aus: Hotspot nach ≤ 5 s auf festem Kanal, kein neuer Versuch, Einwahl klappt."""
        self.net_off()
        time.sleep(1.0)
        seq, t0 = self._press("Knopfdruck, Router aus")
        self._wait(r"STA home not found", seq, t0, AP_MAX_S)
        self._wait(r"AP aktiv", seq, t0, AP_MAX_S)
        n = self.net()
        self.assertEqual(n["sta"]["home"], "not_found", n)
        ch = n["ap"]["ch"]
        quiet = self.rig.mark("Ruhe")
        self._join_hotspot()
        self._quiet(quiet, ch)

    def test_04_falsches_passwort(self):
        """Router da, Passwort falsch: Hotspot auf dem Kanal des Routers, Aufgabe nach ≤ 5 s Anmeldung, danach
        Ruhe; Einwahl in den Hotspot klappt."""
        # Falsches Passwort während einer Sitzung speichern: die Lampe verbindet neu (auf dem Kanal des Hotspots),
        # scheitert und läuft danach nur als Hotspot — ohne Sitzung startete das Speichern einen langen Abgleich
        seq, t0 = self._press("Sitzung für das Speichern")
        self._wait(r"STA IP:", seq, t0, HOME_MAX_S)
        seq = self.rig.mark("Falsches Passwort speichern")
        self.console('set {"externalPW":"falsches-pw-123"}')
        try:
            self.rig.wait(r"STA home failed", after=seq, timeout=10, src=["uart0"])
            self.console("ap off")
            seq, t0 = self._press("Knopfdruck, falsches Passwort")
            self._wait(r"AP aktiv", seq, t0, AP_MAX_S)
            self._wait(r"STA home failed", seq, t0, FAIL_MAX_S)
            n = self.net()
            self.assertEqual(n["ap"]["ch"], TESTNET_CHANNEL, n)
            self.assertFalse(n["sta"]["on"], n)
            self.assertEqual(n["sta"]["home"], "failed", n)
            self.assertIn(n["sta"]["reason"], (2, 15, 202, 204), n)
            quiet = self.rig.mark("Ruhe")
            self._join_hotspot()
            self._quiet(quiet, TESTNET_CHANNEL)
        finally:
            # Richtiges Passwort zurück, noch in der Sitzung: verbindet auf dem Kanal des Hotspots
            self.rig.wifi_off()  # schaltet auch das Testnetz ab …
            self.net_on()        # … also wieder an
            seq = self.rig.mark("Richtiges Passwort speichern")
            self.console('set {"externalPW":"%s"}' % self.net_pw)
            self.rig.wait(r"STA IP:", after=seq, timeout=10, src=["uart0"])

    def test_05_verbindung_bricht_ab(self):
        """Verbunden, dann Router weg: Heimnetz aufgegeben, Hotspot bleibt auf seinem Kanal, auch nachdem der
        Router wieder da ist kein neuer Versuch."""
        seq, t0 = self._press("Knopfdruck, Router da")
        self._wait(r"STA IP:", seq, t0, HOME_MAX_S)
        seq = self.rig.mark("Router weg")
        self.net_off()
        self.rig.wait(r"STA lost", after=seq, timeout=30, src=["uart0"])
        self.net_on()
        quiet = self.rig.mark("Router wieder da")
        self._quiet(quiet, TESTNET_CHANNEL)
        n = self.net()
        self.assertFalse(n["sta"]["on"], n)
        self.assertEqual(n["sta"]["home"], "lost", n)


if __name__ == "__main__":
    unittest.main()
