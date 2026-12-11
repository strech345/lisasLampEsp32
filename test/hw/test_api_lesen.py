"""Lesende API-Aufrufe: Antworten vollständig, plausibel und zueinander passend. Ändert nichts."""

import time
import unittest

from lamp_rig import HotspotTest


class ApiLesenTest(HotspotTest):

    def test_ping(self):
        self.assertEqual(self.rig.http("GET", "/ping"), (200, "pong"))

    def test_unbekannte_url(self):
        """Captive Portal: unbekannte Pfade landen nicht im Fehler 5xx."""
        status, _ = self.rig.http("GET", "/gibt_es_nicht")
        self.assertLess(status, 500)

    def test_config_aufbau(self):
        c = self.get_json("/get_config")
        lim = c["limits"]
        self.assertTrue(1 <= len(c["sets"]) <= lim["maxSets"], len(c["sets"]))
        self.assertEqual(len(c["alarms"]), lim["maxAlarms"])
        self.assertTrue(0 <= c["activeSet"] < len(c["sets"]))
        self.assertTrue(0 <= c["brightnessMode"] <= 7)
        for s in c["sets"]:
            self.assertTrue(0 <= s["colorMode"] <= 4 and 0 <= s["animationMode"] <= 2, s)

    def test_systemconfig_passwoerter_maskiert(self):
        s = self.get_json("/get_system_config")
        for key in ("internalPW", "externalPW", "externalPW2"):
            self.assertIn(s[key], ("", "******"), f"{key} wird im Klartext geliefert")
        self.assertEqual(s["internalSSID"], self.ssid)
        self.assertEqual(s["limits"], self.get_json("/get_config")["limits"])

    def test_status_uhrzeit(self):
        """Uhrzeit der Lampe weicht höchstens 5 s vom PC ab (wenn synchronisiert)."""
        s = self.get_json("/get_status")
        if not s["clockSynced"]:
            self.skipTest("Uhr der Lampe nicht synchronisiert")
        self.assertLess(abs(s["systemTime"] - time.time()), 5)

    def test_systeminfo(self):
        # Die Lampe misst Treiberwerte nur, solange abgefragt wird: erste Antwort nach einer Pause ist veraltet
        i = self.get_json("/get_system_info")
        if not i.get("fresh", True):
            time.sleep(0.5)
            i = self.get_json("/get_system_info")
        self.assertTrue(i["fresh"])
        self.assertIn(i["rtcSrc"], ("xtal", "rc"))
        self.assertGreater(i["rtcHz"], 0)
        self.assertEqual(i["cpuMhz"], 160)
        self.assertGreater(i["heapFree"], 30000)
        self.assertTrue(-1 <= i["cpuLoad"] <= 100)
        me = [c for c in i["apClients"] if c.get("you")]
        self.assertEqual(len(me), 1, i["apClients"])
        self.assertEqual(me[0]["ip"], self.rig.client.status() and me[0]["ip"])  # IP vorhanden
        self.assertTrue(me[0]["ip"].startswith("4.3.2."))
        # Speicher: RAM-Arten und Flash lückenlos von 0 bis zum Chip-Ende (Bootloader, Tabelle, Partitionen)
        ram, flash = i["mem"]["ram"], i["mem"]["flash"]
        self.assertGreater(ram["iram"], 0)
        self.assertGreater(ram["static"], 0)
        self.assertTrue(0 < ram["rtcUsed"] <= ram["rtcTotal"])
        self.assertEqual([p["k"] for p in flash[:2]], ["boot", "ptable"])
        end = 0
        for p in flash:
            self.assertEqual(p["off"], end, p)  # keine Lücke, keine Überlappung
            end = p["off"] + p["size"]
            self.assertLessEqual(p["used"], p.get("cap", p["size"]), p)
        self.assertEqual(end, i["flashSize"])
        run = [p for p in flash if p.get("run")]
        self.assertEqual(len(run), 1)
        self.assertEqual(run[0]["used"], i["sketchSize"])
        self.assertGreater(flash[0]["used"], 0)  # Bootloader gefunden
        print("\n  " + "\n  ".join(f'{p["n"]:10} {p["used"]:>8} / {p.get("cap", p["size"])}' for p in flash), ram)

    def test_ereignisprotokoll(self):
        # Format: {"next", "lastSeq", "entries": [{"seq", "ago" (Minuten vor jetzt oder null), "ev" (Typ), "gap"?}]}
        log = self.get_json("/get_event_log")
        self.assertGreater(log["lastSeq"], 0)
        self.assertEqual(log["next"], log["lastSeq"] + 1)
        seqs = [e["seq"] for e in log["entries"]]
        self.assertEqual(seqs, sorted(seqs, reverse=True), "neueste zuerst")
        for e in log["entries"]:
            self.assertIsInstance(e["ev"], int)
            self.assertTrue(0 < e["ev"] < 250, f"ungültiger Typ: {e}")  # 250 = Zeitsprung, wird nicht geliefert
            self.assertTrue(e["ago"] is None or (isinstance(e["ago"], int) and e["ago"] >= 0), f"Alter: {e}")
        agos = [e["ago"] for e in log["entries"] if e["ago"] is not None]
        self.assertEqual(agos, sorted(agos), "neueste zuerst: Alter aufsteigend")
        newer = self.get_json(f"/get_event_log?since={log['lastSeq']}")
        self.assertEqual(newer["entries"], [], "?since=lastSeq liefert nichts Neues")

    def test_zeitquellen(self):
        for url in ("/get_tsf_fallback", "/get_rds_clock", "/get_rtc_crystal"):
            with self.subTest(url=url):
                self.assertIsInstance(self.get_json(url), dict)

    def test_weboberflaeche_dateien(self):
        for url in ("/", "/app.js", "/pico.min.css"):
            with self.subTest(url=url):
                status, _ = self.rig.http("GET", url, timeout=15)
                self.assertEqual(status, 200)


if __name__ == "__main__":
    unittest.main()
