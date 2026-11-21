"""Einstellungen überstehen einen Neustart (/restart): ändern, neu starten, Hotspot neu öffnen, nachlesen.

Nach dem Neustart ist der Hotspot aus; die Basisklasse startet ihn per langem Druck wieder.
Ausgangszustand wird am Ende wiederhergestellt (HotspotTest).
"""

import unittest

from lamp_rig import HotspotTest


class NeustartTest(HotspotTest):

    def test_einstellungen_bleiben_nach_neustart(self):
        cfg_change = {"goodNightDuration": 41, "animationSpeed": 777}
        sys_change = {"lampName": "Neustarttest"}
        self.post_ok("/set_config", cfg_change)
        self.post_ok("/set_system_config", sys_change)
        self.wait_json("/get_config", lambda c: c["goodNightDuration"] == 41, what="gespeichert")
        self.wait_json("/get_system_config", lambda s: s["lampName"] == "Neustarttest", what="gespeichert")

        seq = self.rig.mark("Neustart")
        self.post_ok("/restart", "{}")
        self.wait_boot_done(seq)
        self.connect()

        info = self.get_json("/get_system_info")
        self.assertLess(info["uptimeMs"], 120_000, "Lampe wurde nicht neu gestartet")
        self.assertEqual(info["resetReason"], "software")
        cfg = self.get_json("/get_config")
        self.assertEqual({k: cfg[k] for k in cfg_change}, cfg_change)
        self.assertEqual(self.get_json("/get_system_config")["lampName"], sys_change["lampName"])
        log = self.get_json("/get_event_log")
        self.assertTrue(any(e["msg"] == "Boot" for e in log["events"]), "kein Boot-Eintrag im Ereignisprotokoll")


if __name__ == "__main__":
    unittest.main()
