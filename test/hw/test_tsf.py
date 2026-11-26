"""TSF-Zeitfallback: Genauigkeitstest und Zeit des letzten Snapshots überstehen einen Neustart.

Der Genauigkeitstest liegt als Anhang hinter den Bezugspunkten im Flash (NVS "tsfData6"), die Zeit des letzten
Snapshots leitet die Firmware aus dem neuesten NTP-Bezug der Liste ab (src/tsf_clock.cpp, doc/tsf-uhrzeit.md).
Läuft gegen das normale Image über das Testnetz des Adapters (HeimnetzTest, NTP vom Adapter, kein Internet).

Die Sicherung der Befehlszeile (backup) liegt nur im RAM: Vor dem Neustart stellt der Test daher selbst die
Einstellungen zurück (restore) und legt danach die Sicherung neu an, damit tearDownClass wiederherstellen kann.
Welcher Test aus dem Flash kam, steht in der Startmeldung „TSF: Init, … Test n APs +-x ms y s“ — ein späterer
Snapshot (falls die Lampe mit ihren eigenen Einstellungen NTP erreicht) stört den Vergleich so nicht.

Start:  rig test test_tsf
"""

import json
import re
import time
import unittest

from lamp_rig import HeimnetzTest


class TsfSpeicherTest(HeimnetzTest):

    def _tsf(self) -> dict:
        """GET /get_tsf_fallback über das Heimnetz (mit frischer Anmeldung)."""
        status, tok = self.login()
        self.assertEqual(status, 200, tok)
        status, body = self.home("GET", "/get_tsf_fallback", token=tok)
        self.assertEqual(status, 200, body)
        return json.loads(body)

    def _snapshot_mit_test(self) -> None:
        """NTP von Hand, bis ein Snapshot mit Genauigkeitstest gelaufen ist (beim ersten fehlen evtl. noch
        genug Bezüge auf dem Kanal des Testnetzes; der nächste vergleicht dann mit denen des ersten)."""
        for _ in range(3):
            seq = self.rig.mark("NTP für TSF-Snapshot")
            self.console("sync")
            self.rig.wait(r"TSF: snapshot \d+ new", after=seq, timeout=40, src=["uart0"])
            if any("TSF: check" in e.text for e in self.rig.log(seq, ["uart0"])):
                return
            time.sleep(2)
        self.fail("kein Snapshot mit Genauigkeitstest (zu wenig Router auf dem Kanal des Testnetzes?)")

    def test_01_test_und_snapshot_ueberstehen_neustart(self):
        self._snapshot_mit_test()
        vorher = self._tsf()
        self.assertGreater(vorher["checkAps"], 0, vorher)
        # Zeit des Snapshots aus der Liste abgeleitet (neuester NTP-Bezug): gerade eben
        self.assertGreater(vorher["lastSnapshotMs"], 0, vorher)
        self.assertLess(vorher["lastSnapshotMs"], 120_000, vorher)

        # Eigene Einstellungen zurück, dann neu starten; die Startmeldung nennt den geladenen Test
        self.console("ap off")
        self.console("restore")
        time.sleep(1)  # Einstellungen werden über die Warteschlange gespeichert
        seq = self.rig.mark("Neustart")
        self.console("restart")
        init = self.rig.wait(r"TSF: Init, \d+ APs geladen", after=seq, timeout=20, src=["uart0"])
        self.rig.wait(r"Initialized nach", after=seq, timeout=20, src=["uart0"])
        time.sleep(1)
        self.console("backup")  # Sicherung lag im RAM: neu anlegen, damit tearDownClass zurückstellen kann

        m = re.search(r"Test (\d+) APs \+-(\d+)ms (\d+)s", init.text)
        self.assertIsNotNone(m, init.text)
        geladen = {"checkAps": int(m.group(1)), "checkErrMs": int(m.group(2)), "checkSpanS": int(m.group(3))}
        self.assertEqual(geladen, {k: vorher[k] for k in geladen}, init.text)


if __name__ == "__main__":
    unittest.main()
