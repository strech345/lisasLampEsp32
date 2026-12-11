"""Einstellungen überstehen einen Neustart (/restart): ändern, neu starten, Hotspot neu öffnen, nachlesen.

Nach dem Neustart ist der Hotspot aus; die Basisklasse startet ihn per langem Druck wieder.
Ausgangszustand wird am Ende wiederhergestellt (HotspotTest).
"""

import unittest

from lamp_rig import HotspotTest


class NeustartTest(HotspotTest):
    # Ausnahme von der Standardgrenze (LampTest.TEST_MAX_S): Neustart samt Start-Abgleich und neuer Einwahl
    TEST_MAX_S = 60.0

    def test_einstellungen_bleiben_nach_neustart(self):
        cfg_change = {"activeSet": 0}
        sys_change = {"lampName": "Neustarttest", "goodNightDuration": 41, "animationSpeed": 777}
        self.post_ok("/set_config", cfg_change)
        self.post_ok("/set_system_config", sys_change)
        self.wait_json("/get_config", lambda c: c["activeSet"] == 0, what="gespeichert")
        self.wait_json("/get_system_config", lambda s: s["lampName"] == "Neustarttest", what="gespeichert")

        before = self.get_json("/get_event_log")["lastSeq"]  # Protokoll muss den Neustart überstehen
        seq = self.rig.mark("Neustart")
        self.post_ok("/restart", "{}")
        self.wait_boot_done(seq)
        self.connect()

        info = self.get_json("/get_system_info")
        self.assertLess(info["uptimeMs"], 120_000, "Lampe wurde nicht neu gestartet")
        self.assertEqual(info["resetReason"], "software")
        cfg = self.get_json("/get_config")
        self.assertEqual({k: cfg[k] for k in cfg_change}, cfg_change)
        sysc = self.get_json("/get_system_config")
        self.assertEqual({k: sysc[k] for k in sys_change}, sys_change)
        # Ereignisprotokoll (RTC-Speicher): alte Einträge noch da, danach Neustart-Grund und Start
        # Typnummern aus include/event_types.h: 1 = BOOT, 4 = RESET_SOFTWARE
        log = self.get_json("/get_event_log")
        seqs = {e["seq"] for e in log["entries"]}
        self.assertIn(before, seqs, "Einträge von vor dem Neustart fehlen")
        after = [e["ev"] for e in log["entries"] if e["seq"] > before]
        self.assertIn(4, after, "kein Eintrag 'Neustart: Software'")
        self.assertIn(1, after, "kein Start-Eintrag")


if __name__ == "__main__":
    unittest.main()
