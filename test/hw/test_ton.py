"""Lautsprecher über die API: Zustand (/get_speaker), Probeton (/speaker_test), Ausschluss RDS ↔ Lautsprecher und
Klang je Szene unter Last (Hotspot + laufende Abfragen, keine Unterläufe).

Hören kann der Test den Ton nicht; geprüft wird das serielle Log der Lampe („Audio: start sound=1“, „Audio: stop“).
Schalter „speaker“ und „rdsClock“ werden am Ende auf den Stand vor dem Test zurückgesetzt (die Basisklasse stellt
nur die Felder aus SYSTEM_FIELDS wieder her).
"""

import time
import unittest

from lamp_rig import HotspotTest

LOAD_S = 12  # Dauerabfragen während des Szenen-Klangs (Plan: 60 s; kürzer, Unterläufe zeigen sich sofort)


class TonTest(HotspotTest):

    @classmethod
    def tearDownClass(cls):
        try:
            saved = cls.saved_system
            cur = cls.get_json("/get_system_config")
            # Reihenfolge wegen des Ausschlusses: erst ausschalten, was aus sein soll, dann einschalten
            for option, field in (("speaker", "speakerOn"), ("rdsClock", "rdsClockEnabled")):
                if cur[field] and not saved[field]:
                    cls.post_json("/set_option", {"option": option, "enabled": False})
            for option, field in (("speaker", "speakerOn"), ("rdsClock", "rdsClockEnabled")):
                if saved[field] and not cur[field]:
                    cls.post_json("/set_option", {"option": option, "enabled": True})
            if cls.saved_brightness is not None:
                cls.console(f"led {cls.saved_brightness}")
        finally:
            super().tearDownClass()

    saved_brightness: int | None = None

    def set_option(self, option: str, enabled: bool) -> int:
        """Schalter setzen → HTTP-Status (200 oder 409)."""
        status, _ = self.post_json("/set_option", {"option": option, "enabled": enabled})
        return status

    def switch(self, option: str, field: str, enabled: bool) -> None:
        """Schalter setzen und warten, bis loop() ihn übernommen hat."""
        self.assertEqual(self.set_option(option, enabled), 200, f"{option} → {enabled}")
        self.wait_json("/get_system_config", lambda s: s[field] == enabled, what=f"{field} = {enabled}")

    def test_get_speaker_felder(self):
        s = self.get_json("/get_speaker")
        self.assertEqual(set(s), {"on", "playing", "sound", "underruns"})
        self.assertIsInstance(s["on"], bool)
        self.assertIsInstance(s["playing"], bool)
        self.assertIsInstance(s["sound"], int)
        self.assertIsInstance(s["underruns"], int)

    def test_probeton(self):
        """/speaker_test → Ton startet (Log), endet nach 3 s von selbst; /get_speaker zeigt ihn dazwischen."""
        self.switch("rdsClock", "rdsClockEnabled", False)
        if not self.get_json("/get_system_config")["serialLogEnabled"]:
            self.assertEqual(self.set_option("serialLog", True), 200)
        seq = self.rig.mark("Probeton")
        self.post_ok("/speaker_test", {})
        self.rig.wait(r"Audio: start sound=1", after=seq, timeout=3, src=["uart0"])
        self.assertTrue(self.get_json("/get_speaker")["playing"])
        self.rig.wait(r"Audio: stop", after=seq, timeout=5, src=["uart0"])
        self.wait_json("/get_speaker", lambda s: not s["playing"] and s["sound"] == 0, what="Ton aus")

    def test_melodie_probe_und_eigenes_stueck(self):
        """/play_melody: Fehler im Notentext → 400 mit Zeichen; gültig → Probe spielt (Klang 15) und endet nach einem
        Durchlauf von selbst. /set_config speichert das eigene Stück und lehnt Fehler ab."""
        self.switch("rdsClock", "rdsClockEnabled", False)
        status, body = self.post_json("/play_melody", {"text": "C5/4 X5"})
        self.assertEqual(status, 400)
        self.assertIn("Zeichen 6", body.get("message", ""))
        seq = self.rig.mark("Melodie-Probe")
        self.post_ok("/play_melody", {"text": "t=240 C6/8 E6 G6"})  # 0,375 s + 1 s Nachklang
        self.rig.wait(r"Audio: start sound=15", after=seq, timeout=3, src=["uart0"])
        self.rig.wait(r"Audio: stop", after=seq, timeout=5, src=["uart0"])
        status, body = self.post_json("/set_config", {"melody": "C5/3"})
        self.assertEqual(status, 400)
        self.assertIn("Stück, Zeichen", body.get("message", ""))
        self.post_ok("/set_config", {"melody": "t=120 i=glocke C5/4 E5 G5"})
        self.wait_json("/get_config", lambda c: c["melody"] == "t=120 i=glocke C5/4 E5 G5", what="Stück gespeichert")

    def test_rds_und_lautsprecher_schliessen_sich_aus(self):
        """Lautsprecher an → RDS an gibt 409; RDS an → Lautsprecher an und Probeton geben 409."""
        self.switch("rdsClock", "rdsClockEnabled", False)
        self.switch("speaker", "speakerOn", True)
        self.assertEqual(self.set_option("rdsClock", True), 409)
        self.switch("speaker", "speakerOn", False)
        self.switch("rdsClock", "rdsClockEnabled", True)
        self.assertEqual(self.set_option("speaker", True), 409)
        status, _ = self.post_json("/speaker_test", {})
        self.assertEqual(status, 409)
        self.switch("rdsClock", "rdsClockEnabled", False)

    def test_szenen_klang_unter_last(self):
        """Aktive Szene bekommt „Wellen“ → Log „Audio: Szene … Klang 3“, Ton läuft; 12 s Dauerabfragen mit Hotspot
        → keine Unterläufe; Szene ohne Klang → Ton aus. Gibt den freien Heap während des Tons aus."""
        self.switch("rdsClock", "rdsClockEnabled", False)
        self.switch("speaker", "speakerOn", True)
        if int(self.console("led")) == 0:  # Klang nur bei leuchtender Lampe
            type(self).saved_brightness = 0
            self.console("led 4")
        cfg = self.get_json("/get_config")
        self.assertEqual(cfg["limits"]["soundCount"], 13)
        active, sets = cfg["activeSet"], cfg["sets"]
        sets[active]["sound"] = 3
        seq = self.rig.mark("Szenen-Klang")
        self.post_ok("/set_config", {"sets": sets, "activeSet": active})
        self.rig.wait(r"Audio: Szene \d+ Klang 3", after=seq, timeout=3, src=["uart0"])
        spk = self.wait_json("/get_speaker", lambda s: s["playing"] and s["sound"] == 3, what="Wellen laufen")
        under = spk["underruns"]
        t_end = time.monotonic() + LOAD_S
        polls = 0
        while time.monotonic() < t_end:
            self.get_json("/get_status")
            polls += 1
        info = self.get_json("/get_system_info")
        print(f"\n  {polls} Abfragen in {LOAD_S} s; Heap frei {info['heapFree'] // 1024} KB, "
              f"Minimum {info['heapMinFree'] // 1024} KB, größter Block {info['heapMaxAlloc'] // 1024} KB")
        self.assertEqual(info["audioSound"], 3)
        spk = self.get_json("/get_speaker")
        self.assertTrue(spk["playing"])
        self.assertEqual(spk["underruns"], under, "Unterläufe während der Last")
        sets[active]["sound"] = 0
        self.post_ok("/set_config", {"sets": sets, "activeSet": active})
        self.wait_json("/get_speaker", lambda s: not s["playing"], timeout=4, what="Ton aus")


if __name__ == "__main__":
    unittest.main()
