"""Systemeinstellungen über die API ändern und nachprüfen (Name, Party-Tage, Zeiten, LEDs, Optionen).

WLAN-Zugangsdaten werden bewusst nicht geändert (der Adapter flöge aus dem Hotspot); geprüft wird
nur, dass das maskierte Passwort "******" nichts verändert. Ausgangszustand wird wiederhergestellt.
"""

import time
import unittest

from lamp_rig import LED, HotspotTest


class ApiSystemTest(HotspotTest):

    def system(self) -> dict:
        return self.get_json("/get_system_config")

    def test_name_der_lampe(self):
        self.post_ok("/set_system_config", {"lampName": "Testlampe"})
        self.wait_json("/get_system_config", lambda s: s["lampName"] == "Testlampe", what="lampName")
        limit = self.saved_system["limits"]["lampNameMax"]
        self.post_rejected("/set_system_config", {"lampName": ""}, "Name")
        self.post_rejected("/set_system_config", {"lampName": "x" * (limit + 1)}, "Name")
        self.assertEqual(self.system()["lampName"], "Testlampe")

    def test_party_tage(self):
        days = [{"month": 2, "day": 29}, {"month": 12, "day": 24}]
        self.post_ok("/set_system_config", {"celebrations": days})
        self.wait_json("/get_system_config", lambda s: s["celebrations"] == days, what="Party-Tage")
        self.post_rejected("/set_system_config", {"celebrations": [{"month": 2, "day": 30}]}, "Party-Tag")
        too_many = [{"month": 1, "day": d} for d in range(1, self.saved_system["limits"]["maxCelebrations"] + 2)]
        self.post_rejected("/set_system_config", {"celebrations": too_many}, "Party-Tage")
        self.post_ok("/set_system_config", {"celebrations": []})
        self.wait_json("/get_system_config", lambda s: s["celebrations"] == [], what="keine Party-Tage")

    def test_zeiten(self):
        """Hotspot-Laufzeit und Abgleich-Intervalle mit ihren Grenzen."""
        lim = self.saved_system["limits"]
        self.post_ok("/set_system_config", {"apTimeoutMin": 33, "syncIntervalMin": 61, "syncRetryMin": 7})
        self.wait_json("/get_system_config",
                       lambda s: (s["apTimeoutMin"], s["syncIntervalMin"], s["syncRetryMin"]) == (33, 61, 7))
        self.post_rejected("/set_system_config", {"apTimeoutMin": lim["apTimeoutMax"] + 1}, "Hotspot-Laufzeit")
        self.post_rejected("/set_system_config", {"syncIntervalMin": lim["syncMin"] - 1}, "Sync-Intervall")
        self.post_rejected("/set_system_config", {"syncRetryMin": lim["syncMax"] + 1}, "Wiederholungs")

    def test_maskiertes_passwort_aendert_nichts(self):
        """Das zurückgelieferte "******" darf beim Speichern kein neues Passwort setzen –
        sonst flöge der Adapter beim WLAN-Neustart aus dem Hotspot."""
        s = self.system()
        seq = self.rig.mark("maskiertes Passwort")
        self.post_ok("/set_system_config", {"internalSSID": s["internalSSID"], "internalPW": s["internalPW"]})
        time.sleep(4)  # ein WLAN-Neustart käme verzögert
        self.assertFalse([e for e in self.rig.log(seq, ["uart0"]) if "softAP(" in e.text],
                         "Hotspot wurde neu gestartet")
        self.assertEqual(self.rig.http("GET", "/ping")[0], 200)

    def test_led_anzahl(self):
        maximum = self.saved_system["limits"]["maxLeds"]
        target = 3 if self.saved_system["ledCount"] != 3 else 5
        self.post_ok("/set_led_count", {"count": target})
        self.wait_json("/get_system_config", lambda s: s["ledCount"] == target, what=f"ledCount={target}")
        for bad in (0, maximum + 1):
            with self.subTest(count=bad):
                self.post_rejected("/set_led_count", {"count": bad})

    def test_status_led_abschalten(self):
        """Option statusLed aus → die blaue LED blinkt nicht mehr (der Adapter misst mit), an → wieder."""
        pin = self.rig.project.signal(LED).pin
        self.post_ok("/set_option", {"option": "statusLed", "enabled": False})
        time.sleep(1)
        seq = self.rig.mark("Status-LED aus")
        time.sleep(6.5)  # länger als die längste Blinkpause (4 s)
        self.assertEqual(self.rig.edges(LED, seq), [], "Status-LED blinkt trotz Option aus")
        self.assertEqual(self.rig.level(LED), 1, "Status-LED leuchtet trotz Option aus (LOW = an)")
        seq = self.rig.mark("Status-LED an")
        self.post_ok("/set_option", {"option": "statusLed", "enabled": True})
        self.rig.wait(rf"^pin {pin} ", after=seq, timeout=7, src=["evt"])
        self.assertTrue(self.system()["statusLedEnabled"])

    def test_unbekannte_option(self):
        self.post_rejected("/set_option", {"option": "gibtsnicht", "enabled": True}, "Option")
        self.post_rejected("/set_option", {"option": "statusLed"})


if __name__ == "__main__":
    unittest.main()
