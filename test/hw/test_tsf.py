"""TSF-Zeitfallback: Router-Liste und Zusammenfassung überstehen einen Neustart, Sichern/Einspielen per Befehlszeile.

Die Zusammenfassung (Reichweite, Ehrlichkeit des Gang-Filters) liegt als Anhang hinter den Bezugspunkten im Flash
(NVS "tsfData7", src/store.cpp). Der Test spielt über die Befehlszeile (tsf add / tsf load) eine Liste mit bekanntem
Wert ein, prüft die Ausgabe von "tsf", startet neu und vergleicht die Startmeldung „TSF: Init, … Reichweite x s
(n APs), nis y“. Danach wird die ursprüngliche Liste zurückgespielt. Kein Netz und kein NTP nötig.

Start:  rig test test_tsf
"""

import base64
import re
import struct
import unittest

from lamp_rig import LampTest, tsf_backup, tsf_restore

ENTRY = 32  # sizeof(TsfEntry)
CHECK = 8  # sizeof(TsfCheck): reachS (uint32), nisX100 (uint16), aps (uint8), 1 Byte Füllung


class TsfSpeicherTest(LampTest):

    def test_01_liste_und_test_ueberstehen_neustart(self):
        self.ensure_awake()
        original = tsf_backup(self.rig)
        raw = base64.b64decode(original) if original else b""
        if len(raw) < CHECK or (len(raw) - CHECK) % ENTRY:
            raw = bytes(CHECK)  # leere Liste ohne Test
        n = (len(raw) - CHECK) // ENTRY
        test = raw[:n * ENTRY] + struct.pack("<IHBx", 7777777, 123, 5)  # erkennbarer Testwert
        data = base64.b64encode(test).decode()
        try:
            tsf_restore(self.rig, data)
            self.assertEqual(self.console("tsf"), data, "eingespielt ≠ ausgelesen")

            seq = self.rig.mark("Neustart")
            self.console("restart")
            init = self.rig.wait(r"TSF: Init, \d+ APs geladen", after=seq, timeout=20, src=["uart0"])
            self.rig.wait(r"Initialized nach", after=seq, timeout=20, src=["uart0"])
            m = re.search(r"Init, (\d+) APs geladen, Reichweite (\d+) s \((\d+) APs\), nis (\d+)", init.text)
            self.assertIsNotNone(m, init.text)
            self.assertEqual(tuple(int(g) for g in m.groups()), (n, 7777777, 5, 123), init.text)
            # Danach nichts mehr vergleichen: Erreicht die Lampe beim Start NTP, ändert ein Snapshot die
            # Zusammenfassung zu Recht. Die Startmeldung zeigt den geladenen Stand vor jedem Snapshot.
        finally:
            if original:
                tsf_restore(self.rig, original)


if __name__ == "__main__":
    unittest.main()
