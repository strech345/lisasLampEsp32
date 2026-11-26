"""Wecker vollständig: per API für die nächste Minute stellen, Auslösen abwarten, am Drehknopf stoppen.

Dauert bis zu ~2 min (Wecker prüft alle 10 s, Auslösen zur vollen Minute). Braucht eine
synchronisierte Uhr der Lampe. Wecker-Liste wird am Ende wiederhergestellt (HotspotTest).
"""

import json
import unittest
from datetime import datetime, timedelta
from zoneinfo import ZoneInfo

from lamp_rig import HotspotTest

TZ = ZoneInfo("Europe/Berlin")  # entspricht TIMEZONE in src/wifi_controller.cpp
STATE_ALARM = 1                  # LAMP_STATE_ALARM in include/types.h


class WeckerTest(HotspotTest):
    # Ausnahme von der Standardgrenze (LampTest.TEST_MAX_S): Der Wecker löst erst zur nächsten vollen Minute aus
    TEST_MAX_S = 90.0

    def test_wecker_klingelt_und_laesst_sich_stoppen(self):
        status = self.get_json("/get_status")
        if not status["clockSynced"]:
            self.skipTest("Uhr der Lampe nicht synchronisiert")
        # Weckzeit: nächste volle Minute, mit mind. 25 s Vorlauf für Speichern und Prüfintervall
        now = datetime.fromtimestamp(status["systemTime"], TZ)
        when = (now + timedelta(seconds=25 + 60)).replace(second=0, microsecond=0)
        slot = len(self.saved_config["alarms"]) - 1
        alarms = [dict(a) for a in self.saved_config["alarms"]]
        alarms[slot] = {"day": 0, "hour": when.hour, "minute": when.minute, "active": True,
                        "once": True, "date": when.date().isoformat()}

        seq = self.rig.mark(f"Wecker {when:%H:%M}")
        self.rig.sse_open("/events")
        self.rig.wait(r"^sse hello", after=seq, timeout=5, src=["evt"])
        self.post_ok("/set_config", {"alarms": alarms})
        self.wait_json("/get_config", lambda c: c["alarms"][slot]["minute"] == when.minute, what="Wecker gestellt")

        # Auslösen: Log und Push-Nachricht mit Zustand "Wecker"
        wait_s = (when - datetime.now(TZ)).total_seconds() + 25
        self.rig.wait(rf"Active alarm set to: {slot}\b", after=seq, timeout=max(wait_s, 30), src=["uart0"])
        self.rig.wait(rf'^sse lamp .*"state":{STATE_ALARM}\b', after=seq, timeout=5, src=["evt"])

        # Kurzer Druck stoppt den Wecker
        seq_stop = self.rig.mark("Wecker stoppen")
        with self.rig.expect(r"stop alarm", timeout=3, src=["uart0"]):
            self.rig.press("encoder_sw", 150)
        msg = self.rig.wait(r'^sse lamp ', after=seq_stop, timeout=3, src=["evt"])
        state = json.loads(msg.text.split(" ", 2)[2])["state"]
        self.assertNotEqual(state, STATE_ALARM, "Push meldet nach dem Stoppen noch den Wecker")
        self.rig.sse_close()


if __name__ == "__main__":
    unittest.main()
