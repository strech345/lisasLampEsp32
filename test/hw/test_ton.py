"""Lautsprecher über die API: Zustand (/get_speaker), Probeton (/speaker_test) und Ausschluss RDS ↔ Lautsprecher.

Hören kann der Test den Ton nicht; geprüft wird das serielle Log der Lampe („Audio: start sound=1“, „Audio: stop“).
Schalter „speaker“ und „rdsClock“ werden am Ende auf den Stand vor dem Test zurückgesetzt (die Basisklasse stellt
nur die Felder aus SYSTEM_FIELDS wieder her).
"""

import unittest

from lamp_rig import HotspotTest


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
        finally:
            super().tearDownClass()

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


if __name__ == "__main__":
    unittest.main()
