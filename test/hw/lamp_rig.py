"""Gemeinsame Basis der Hardware-Tests für Lizas Lampe (esp-testrig).

Die Tests laufen gegen die echte Lampe: Ein ESP32-C6 (Test-Adapter) drückt den
Drehknopf, liest Status-LED und serielles Log mit und wählt sich in den Hotspot
ein. Verdrahtung und Einrichtung: doc/testrig.md, Signalnamen: rig.toml.

Start:  rig test                (alle)      rig test test_wlan   (ein Modul)
"""

from __future__ import annotations

import json
import time
import unittest

from testrig.api import Rig, RigError

LED = "status_led"  # Signalname der blauen Status-LED in rig.toml
PROFILE = "lamp"    # WLAN-Profil des Hotspots in rig.toml

# Felder, die die API-Tests ändern und am Ende wiederherstellen
CONFIG_FIELDS = ["sets", "activeSet", "goodNightDuration", "alarmDuration", "animationSpeed", "alarms"]
SYSTEM_FIELDS = ["lampName", "celebrations", "apTimeoutMin", "syncIntervalMin", "syncRetryMin", "ntpServer",
                 "rdsIntervalMin", "staRetries"]


class LampTest(unittest.TestCase):
    """Basisklasse: verbindet sich mit dem Adapter und startet das Mitlesen.

    Ist der Adapter nicht verbunden, werden alle Tests der Klasse übersprungen.
    """

    rig: Rig

    @classmethod
    def setUpClass(cls):
        cls.rig = Rig()
        if not cls.rig.connected():
            cls.rig.close()
            raise unittest.SkipTest("Test-Adapter nicht verbunden (rig status)")
        cls.rig.up()  # UART der Lampe öffnen, Status-LED und RDS-Strom überwachen

    @classmethod
    def tearDownClass(cls):
        cls.rig.release()  # keine Leitung zur Lampe bleibt gezogen
        cls.rig.close()

    # -- Hilfen ---------------------------------------------------------------

    def lamp_awake(self, window: float = 6.5) -> bool:
        """Ist die Lampe wach? Erkennbar an Blinken der Status-LED (Pause höchstens
        4 s) oder an einer Zeile im seriellen Log innerhalb von ``window`` Sekunden."""
        led_pin = self.rig.project.signal(LED).pin
        now = time.time()
        for e in reversed(self.rig.log(src=["evt", "uart0"], limit=2000)):
            if e.ts < now - window:
                break
            if e.src == "uart0" or e.text.startswith(f"pin {led_pin} "):
                return True
        seq = self.rig.mark("Lampe wach?")
        try:
            self.rig.wait(rf"^pin {led_pin} ", after=seq, timeout=window, src=["evt"])
            return True
        except TimeoutError:
            return any(e.src == "uart0" for e in self.rig.log(after=seq, src=["uart0"]))

    def wait_boot_done(self, after: int, timeout: float = 45.0) -> None:
        """Nach einem Neustart warten, bis die Lampe fertig ist: Start abgeschlossen und – falls sie
        die Uhr übers Heimnetz abgleicht – das Heimnetz wieder getrennt. Vorher wird ein Tastendruck
        als Aufweck-Druck ignoriert, und der Kanalwechsel fürs Heimnetz trennt den Adapter."""
        init = self.rig.wait(r"Initialized nach", after=after, timeout=20, src=["uart0"])
        if any("STA Start" in e.text for e in self.rig.log(after, ["uart0"])):
            try:  # Abgleich übers Heimnetz endet mit dem Trennen (vorher nur Kanal-Scan beim Start)
                self.rig.wait(r"STA disconnected: reason", after=init.seq, timeout=timeout, src=["uart0"])
            except TimeoutError:
                pass
        time.sleep(1.0)

    def ensure_awake(self) -> None:
        """Weckt die Lampe bei Bedarf mit einem kurzen Druck (wird beim Aufwachen
        ignoriert) oder überspringt den Test."""
        if self.lamp_awake():
            return
        seq = self.rig.mark("Lampe wecken")
        self.rig.press("encoder_sw", 150)
        try:
            self.rig.wait(r"Encoder: Ruhepegel", after=seq, timeout=10, src=["uart0"])
        except TimeoutError:
            self.skipTest("Lampe schläft und lässt sich nicht wecken")
        time.sleep(1.0)


class HotspotTest(LampTest):
    """Basisklasse für API-Tests: Hotspot an, Adapter eingewählt, Weboberfläche erreichbar.

    Sichert vorher die Konfiguration (CONFIG_FIELDS, SYSTEM_FIELDS, LED-Anzahl, Status-LED) und stellt
    sie in tearDownClass wieder her – Tests dürfen also beliebig ändern.
    """

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.ssid, _ = cls.rig.project.wifi_profile(PROFILE)
        cls("run").ensure_awake()  # Hilfsinstanz: ensure_awake ist eine Instanzmethode
        cls.connect()
        cls.saved_config = cls.get_json("/get_config")
        cls.saved_system = cls.get_json("/get_system_config")

    @classmethod
    def tearDownClass(cls):
        try:
            cls.restore()
            cls.rig.sse_close()
            cls.rig.wifi_off()
        finally:
            super().tearDownClass()

    # -- Verbindung -----------------------------------------------------------

    @classmethod
    def hotspot_visible(cls) -> bool:
        return any(n["ssid"] == cls.ssid for n in cls.rig.wifi_scan())

    @classmethod
    def connect(cls, timeout: float = 20.0) -> None:
        """Hotspot bei Bedarf per langem Druck starten, einwählen, auf /ping warten."""
        if not cls.hotspot_visible():
            seq = cls.rig.mark("Hotspot starten")
            cls.rig.press("encoder_sw", 2500)
            cls.rig.wait(r"AP aktiv", after=seq, timeout=8, src=["uart0"])
            time.sleep(1.5)
        for attempt in range(3):  # Einwahl kann scheitern, wenn die Lampe gerade den Kanal wechselt
            try:
                cls.rig.wifi_join(PROFILE)
                break
            except RigError:
                if attempt == 2:
                    raise
                time.sleep(2)
        t0 = time.monotonic()
        while time.monotonic() - t0 < timeout:
            try:
                if cls.rig.http("GET", "/ping", timeout=1)[0] == 200:
                    return
            except RigError:
                pass
            time.sleep(0.3)
        raise AssertionError("Weboberfläche nach der Einwahl nicht erreichbar")

    # -- JSON-API -------------------------------------------------------------

    @classmethod
    def get_json(cls, url: str) -> dict:
        status, body = cls.rig.http("GET", url)
        if status != 200:
            raise AssertionError(f"GET {url}: HTTP {status} {body[:200]}")
        return json.loads(body)

    @classmethod
    def post_json(cls, url: str, data) -> tuple[int, dict]:
        """POST mit JSON-Body → (HTTP-Status, Antwort als dict; {} wenn kein JSON)."""
        body = data if isinstance(data, str) else json.dumps(data, separators=(",", ":"))
        status, text = cls.rig.http("POST", url, body)
        try:
            return status, json.loads(text) if text.strip() else {}
        except ValueError:
            return status, {"raw": text}

    def post_ok(self, url: str, data) -> dict:
        status, resp = self.post_json(url, data)
        self.assertEqual(status, 200, f"POST {url} {data}: {resp}")
        return resp

    def post_rejected(self, url: str, data, contains: str = "") -> str:
        """Erwartet HTTP 400 und liefert die Fehlermeldung der Lampe."""
        status, resp = self.post_json(url, data)
        self.assertEqual(status, 400, f"POST {url} {data} hätte abgelehnt werden müssen: {resp}")
        msg = resp.get("message", "")
        if contains:
            self.assertIn(contains, msg)
        return msg

    def wait_json(self, url: str, check, timeout: float = 3.0, what: str = "") -> dict:
        """Liest ``url`` wiederholt, bis ``check(daten)`` wahr ist (Änderungen wirken erst in loop())."""
        t0 = time.monotonic()
        while True:
            data = self.get_json(url)
            if check(data):
                return data
            if time.monotonic() - t0 > timeout:
                self.fail(f"{url}: {what or 'Bedingung'} nach {timeout:g} s nicht erfüllt: "
                          f"{json.dumps(data)[:300]}")
            time.sleep(0.2)

    # -- Sichern und Wiederherstellen -----------------------------------------

    @classmethod
    def restore(cls) -> None:
        """Gesicherte Konfiguration zurückschreiben (Teil-Updates, Szenen und Wecker getrennt)."""
        cfg, sysc = cls.saved_config, cls.saved_system
        try:
            cls.rig.http("GET", "/ping", timeout=2)
        except RigError:
            cls.connect()  # z. B. nach Neustart oder Kanalwechsel der Lampe
        steps = [
            ("/set_config", {"sets": cfg["sets"], "activeSet": cfg["activeSet"]}),
            ("/set_config", {k: cfg[k] for k in CONFIG_FIELDS if k not in ("sets", "activeSet")}),
            ("/set_system_config", {k: sysc[k] for k in SYSTEM_FIELDS}),
            ("/set_led_count", {"count": sysc["ledCount"]}),
            ("/set_option", {"option": "statusLed", "enabled": sysc["statusLedEnabled"]}),
        ]
        failed = []
        for url, body in steps:
            status, resp = cls.post_json(url, body)
            if status != 200:
                failed.append(f"{url}: {status} {resp}")
        if failed:
            # laut melden: sonst sichern spätere Testklassen den falschen Stand als "Original"
            raise AssertionError("Wiederherstellung fehlgeschlagen: " + "; ".join(failed))
