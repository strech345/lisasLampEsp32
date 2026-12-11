"""Lampen-Konfiguration über die API ändern (wie die Weboberfläche) und an der Lampe nachprüfen.

Geprüft wird jeweils dreifach: Antwort der API, zurückgelesener Stand (/get_config) und die Reaktion
der Lampe (serielles Log bzw. Push-Nachricht über /events). Der Ausgangszustand wird am Ende
wiederhergestellt (HotspotTest).
"""

import json
import re
import time
import unittest
from datetime import date, timedelta

from lamp_rig import HotspotTest

APPLIED = r"Configuration updated via WiFi"  # web_commands.cpp: applyConfigJson()


def custom_set(r, g, b, animation=0, sound=0):
    """Szene mit eigener Farbe (colorMode 3), ohne Klang."""
    return {"colorMode": 3, "animationMode": animation, "sound": sound, "color": {"r": r, "g": g, "b": b}}


class ApiConfigTest(HotspotTest):

    def setUp(self):
        # jeder Test startet vom gesicherten Stand
        self.post_ok("/set_config", {"sets": self.saved_config["sets"], "activeSet": self.saved_config["activeSet"]})

    def config(self) -> dict:
        return self.get_json("/get_config")

    # -- Szenen ---------------------------------------------------------------

    def test_szene_wechseln(self):
        """activeSet ändern → Lampe schaltet um (Log), /events meldet die neue Szene."""
        n = len(self.saved_config["sets"])
        target = (self.saved_config["activeSet"] + 1) % n
        seq = self.rig.mark("Szene wechseln")
        self.rig.sse_open("/events")
        try:
            self.rig.wait(r"^sse hello", after=seq, timeout=5, src=["evt"])
            with self.rig.expect(r"LED color set to", timeout=3, src=["uart0"]):
                self.post_ok("/set_config", {"activeSet": target})
            self.wait_json("/get_config", lambda c: c["activeSet"] == target, what=f"activeSet={target}")
            self.rig.wait(rf'^sse lamp .*"activeSet":{target}\b', after=seq, timeout=3, src=["evt"])
        finally:
            self.rig.sse_close()

    def test_szene_drehknopf_im_protokoll(self):
        """Szene am Drehknopf wechseln (gedrückt halten + drehen) → /events meldet sofort "log", und der Abruf
        wie in der Oberfläche (?since=<lastSeq> vom Abruf davor) liefert den Eintrag "Szene gewechselt".
        Regression: die Oberfläche fragte mit since=next und sah neue Einträge erst nach komplettem Neuladen."""
        scene_changed = 42  # Ev::SCENE_CHANGED (include/event_types.h)
        seq = self.rig.mark("Szene am Drehknopf")
        self.rig.sse_open("/events")
        try:
            self.rig.wait(r"^sse hello", after=seq, timeout=5, src=["evt"])
            before = self.get_json("/get_event_log")["lastSeq"]
            seq = self.rig.mark("Drehknopf: halten + drehen")
            self.rig.hold("encoder_sw")
            try:
                time.sleep(0.3)
                self.rig.turn(+1)
                time.sleep(0.3)
            finally:
                self.rig.release("encoder_sw")
            self.rig.wait(r"^Scene \d+", after=seq, timeout=3, src=["uart0"])
            # Push kommt höchstens 1 s verzögert (SSE_LOG_MIN_INTERVAL_MS), nicht erst beim nächsten Polling.
            # Ein Push für einen Eintrag kurz vor "before" (z. B. Heimnetz-Versuch nach dem Hotspot-Start) kann
            # vorher eintreffen — gesucht ist der erste mit neuerem lastSeq.
            pushed_last = before
            t0 = time.monotonic()
            while pushed_last <= before and time.monotonic() - t0 < 4:
                for e in self.rig.log(after=seq, src=["evt"]):
                    m = re.match(r'^sse log .*"lastSeq":(\d+)', e.text)
                    if m:
                        pushed_last = max(pushed_last, int(m.group(1)))
                time.sleep(0.2)
            self.assertGreater(pushed_last, before, "kein Push mit dem neuen Eintrag innerhalb 4 s")
        finally:
            self.rig.sse_close()

        newer = self.get_json(f"/get_event_log?since={before}")
        self.assertIn(scene_changed, [e["ev"] for e in newer["entries"]], f"since={before}: {newer}")
        self.assertTrue(all(e["seq"] > before for e in newer["entries"]), newer)
        self.assertEqual(self.get_json(f"/get_event_log?since={newer['lastSeq']}")["entries"], [],
                         "?since=lastSeq liefert danach nichts mehr")

    def test_eigene_farbe(self):
        """Szene mit eigener Farbe anlegen, aktivieren: Lampe setzt genau diese Farbe."""
        sets = self.saved_config["sets"][:5] + [custom_set(18, 52, 86)]
        idx = len(sets) - 1
        # Genau auf diese Farbe warten: Die Logzeile einer vorigen Änderung (z. B. aus setUp, "Neutral White")
        # kann verspätet nach dem Start von expect ankommen — die Lampe setzt die Farbe erst in loop(), nach
        # der HTTP-Antwort. Kommt 123456 nicht, schlägt expect nach dem Timeout fehl.
        with self.rig.expect(r"LED color set to .*\(Hex: 123456\)", timeout=3, src=["uart0"]):
            self.post_ok("/set_config", {"sets": sets, "activeSet": idx})
        c = self.wait_json("/get_config", lambda c: c["activeSet"] == idx)
        self.assertEqual(c["sets"][idx], sets[idx])

    def test_szenen_anzahl(self):
        """Bis zur Obergrenze hinzufügen und wieder auf eine Szene reduzieren."""
        maximum = self.saved_config["limits"]["maxSets"]
        many = [custom_set(i * 40, 0, 0) for i in range(maximum)]
        self.post_ok("/set_config", {"sets": many, "activeSet": 0})
        self.wait_json("/get_config", lambda c: len(c["sets"]) == maximum, what=f"{maximum} Szenen")
        self.post_ok("/set_config", {"sets": many[:1], "activeSet": 0})
        self.wait_json("/get_config", lambda c: len(c["sets"]) == 1, what="1 Szene")

    def test_helligkeit_nicht_per_api(self):
        """brightnessMode wird ignoriert – der Drehknopf ist allein zuständig."""
        before = self.config()["brightnessMode"]
        other = 1 if before != 1 else 2
        with self.rig.expect(APPLIED, timeout=3, src=["uart0"]):
            self.post_ok("/set_config", {"brightnessMode": other})
        self.assertEqual(self.config()["brightnessMode"], before)

    # -- Dauern und Geschwindigkeit -----------------------------------------------

    def test_dauern_und_geschwindigkeit(self):
        """Gute-Nacht-Dauer, Weckdauer und Animationstempo (Systemeinstellungen)."""
        change = {"goodNightDuration": 17, "alarmDuration": 23, "animationSpeed": 1234}
        self.post_ok("/set_system_config", change)
        self.wait_json("/get_system_config", lambda c: all(c[k] == v for k, v in change.items()), what=str(change))

    def test_szene_wecker_und_schlafen(self):
        """Wecker und Schlafen haben je eine eigene Szene (Teil-Update behält den Rest), Aufsteh-Ansagen
        abschaltbar; ungültige Lichtfarbe wird abgelehnt."""
        before = self.get_json("/get_system_config")
        self.post_ok("/set_system_config", {"alarmScene": custom_set(10, 20, 30, animation=1),
                                            "goodNightScene": {"colorMode": 4, "animationMode": 2},
                                            "getupEnabled": False})
        c = self.wait_json("/get_system_config", lambda c: c["alarmScene"]["colorMode"] == 3, what="Szenen")
        self.assertEqual(c["alarmScene"], custom_set(10, 20, 30, animation=1))
        self.assertEqual((c["goodNightScene"]["colorMode"], c["goodNightScene"]["animationMode"]), (4, 2))
        self.assertEqual(c["goodNightScene"]["sound"], before["goodNightScene"]["sound"])  # fehlt → bleibt
        self.assertFalse(c["getupEnabled"])
        self.post_rejected("/set_system_config", {"alarmScene": {"colorMode": 9}}, "colorMode")

    # -- Wecker ------------------------------------------------------------------

    def test_wecker_speichern(self):
        """Wöchentlicher und einmaliger Wecker werden genau so gespeichert."""
        alarms = [dict(a) for a in self.saved_config["alarms"]]
        tomorrow = (date.today() + timedelta(days=1)).isoformat()
        alarms[-1] = {"day": 3, "hour": 6, "minute": 45, "active": True, "once": False}
        alarms[-2] = {"day": 0, "hour": 21, "minute": 5, "active": False, "once": True, "date": tomorrow}
        self.post_ok("/set_config", {"alarms": alarms})
        c = self.wait_json("/get_config", lambda c: c["alarms"][-1]["minute"] == 45, what="Wecker gespeichert")
        for got, want in ((c["alarms"][-1], alarms[-1]), (c["alarms"][-2], alarms[-2])):
            for k, v in want.items():
                self.assertEqual(got.get(k), v, f"{k}: {got}")

    # -- Ablehnungen -------------------------------------------------------------

    def test_ungueltige_werte_werden_abgelehnt(self):
        """Ungültiges wird mit 400 und Meldung abgelehnt und ändert nichts."""
        before = self.config()
        maximum = before["limits"]["maxSets"]
        alarm = dict(before["alarms"][0])
        cases = {
            "zu viele Szenen": ({"sets": [custom_set(1, 1, 1)] * (maximum + 1)}, "Szenen"),
            "keine Szene": ({"sets": []}, "Szenen"),
            "colorMode 9": ({"sets": [{"colorMode": 9, "animationMode": 0}]}, "colorMode"),
            "Rotwert 300": ({"sets": [custom_set(300, 0, 0)]}, "Rotwert"),
            "activeSet zu groß": ({"activeSet": len(before["sets"])}, "Set"),
            "Stunde 24": ({"alarms": [dict(alarm, hour=24)]}, "Stunde"),
            "Minute 60": ({"alarms": [dict(alarm, minute=60)]}, "Minute"),
            "31. Februar": ({"alarms": [dict(alarm, once=True, date="2027-02-31")]}, "Datum"),
            "zu viele Wecker": ({"alarms": [alarm] * (before["limits"]["maxAlarms"] + 1)}, "Wecker"),
            "kein JSON": ("{kaputt", "JSON"),
        }
        for name, (body, word) in cases.items():
            with self.subTest(fall=name):
                self.post_rejected("/set_config", body, word)
        # Wecker, Schlafen und Animationstempo liegen in den Systemeinstellungen
        sys_cases = {
            "Gute Nacht 0 min": ({"goodNightDuration": 0}, "Gute-Nacht"),
            "Weckdauer zu lang": ({"alarmDuration": before["limits"]["durationMax"] + 1}, "Weckdauer"),
            "Tempo 5": ({"animationSpeed": 5}, "Animationstempo"),
        }
        for name, (body, word) in sys_cases.items():
            with self.subTest(fall=name):
                self.post_rejected("/set_system_config", body, word)
        after = self.config()
        self.assertEqual(json.dumps(after, sort_keys=True), json.dumps(before, sort_keys=True),
                         "abgelehnte Anfragen haben etwas verändert")


if __name__ == "__main__":
    unittest.main()
