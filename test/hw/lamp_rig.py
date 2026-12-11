"""Gemeinsame Basis der Hardware-Tests für Lizas Lampe (esp-testrig).

Die Tests laufen gegen die echte Lampe: Ein ESP32-C6 (Test-Adapter) drückt den
Drehknopf, liest Status-LED und serielles Log mit und wählt sich in den Hotspot
ein. Verdrahtung und Einrichtung: doc/testrig.md, Signalnamen: rig.toml.

Start:  rig test                (alle)      rig test test_wlan   (ein Modul)
"""

from __future__ import annotations

import atexit
import contextlib
import json
import re
import signal
import sys
import time
import unittest

from testrig.api import Rig, RigError
from testrig.client import build

LED = "status_led"  # Signalname der blauen Status-LED in rig.toml
PROFILE = "lamp"    # WLAN-Profil des Hotspots in rig.toml
TESTNET = "testnetz"  # WLAN-Profil des Test-Heimnetzes, das der Adapter selbst aufspannt (rig.toml)
TESTNET_CHANNEL = 11  # Kanal des Testnetzes; der Hotspot der Lampe muss ihm folgen
TESTNET_NTP = "192.168.4.1"  # Adresse des Adapters im Testnetz = NTP-Server (rig ntp)

# Felder, die die API-Tests ändern und am Ende wiederherstellen
CONFIG_FIELDS = ["sets", "activeSet", "goodNightDuration", "alarmDuration", "animationSpeed", "alarms",
                 "alarmSound", "goodNightSound", "alarmAnnounceMin"]
SYSTEM_FIELDS = ["lampName", "celebrations", "apTimeoutMin", "syncIntervalMin", "syncRetryMin", "ntpServer",
                 "rdsIntervalMin", "staRetries"]


def lamp_console(rig: Rig, line: str, timeout: float = 8.0) -> str:
    """Befehl an die serielle Befehlszeile der Lampe (src/serial_console.cpp, über UART "lamp" des Adapters)
    → Antworttext; lange Antworten kommen in Stücken ("@tag~ …") und werden zusammengesetzt.
    "@err …" löst AssertionError aus."""
    tag = line.split(" ", 1)[0]
    seq = rig.mark(f"lampe {tag}")
    rig.uart_send(line + "\n", "lamp")
    rig.wait(rf"^@({re.escape(tag)}|err) ", after=seq, timeout=timeout, src=["uart0"])
    buf = ""
    for e in rig.log(after=seq, src=["uart0"]):
        m = re.match(r"^@(\S+) ?(.*)$", e.text)
        if not m:
            continue
        if m.group(1) == "err":
            raise AssertionError(f"Lampe: {tag}: {m.group(2)}")
        if m.group(1) == tag + "~":
            buf += m.group(2)
        elif m.group(1) == tag:
            return buf + m.group(2)
    raise AssertionError(f"Lampe: keine Antwort auf {tag}")


def tsf_backup(rig: Rig) -> str:
    """TSF-Bezugspunkte der Lampe als Base64 (Befehlszeile "tsf"); "" = keine oder Lampe antwortet nicht.
    Schreibt die Lampe gleichzeitig eine andere Logzeile, kann die an der Antwort hängen (gesehen: „…FgA=STA Got IP“)
    — dann bis zu dreimal neu fragen, statt die Sicherung stillschweigend als leer zu werten (sonst gingen die
    TSF-Daten beim Werksreset am Ende verloren)."""
    for _ in range(3):
        try:
            data = lamp_console(rig, "tsf")
        except (TimeoutError, AssertionError):
            return ""
        if re.fullmatch(r"[A-Za-z0-9+/]*={0,2}", data) and len(data) % 4 == 0:
            return data
        time.sleep(0.5)
    return ""


def tsf_restore(rig: Rig, data: str) -> None:
    """Spielt eine Sicherung aus tsf_backup() ein: stückweise ("tsf add", eine Zeile ≤ 512 Zeichen), dann
    "tsf load". Läuft gerade eine Beacon-Erfassung, wird kurz gewartet und nochmal versucht."""
    lamp_console(rig, "tsf clear")
    for i in range(0, len(data), 300):
        lamp_console(rig, "tsf add " + data[i:i + 300])
    for attempt in range(5):
        try:
            lamp_console(rig, "tsf load")
            return
        except AssertionError:
            if attempt == 4:
                raise
            time.sleep(2)


class TestTooSlow(Exception):
    """Ein Test (oder seine Vor-/Nachbereitung) hat seine Zeitgrenze überschritten."""


@contextlib.contextmanager
def time_limit(seconds: float | None, what: str):
    """Harte Zeitgrenze: Dauert der Block länger als ``seconds``, bricht er mit TestTooSlow ab (SIGALRM, nur im
    Hauptthread). None = keine Grenze. Schützt davor, dass ein Test minutenlang auf etwas wartet."""
    if not seconds:
        yield
        return

    def _abort(_sig, _frame):
        raise TestTooSlow(f"{what}: länger als {seconds:g} s — Zeitgrenze überschritten")

    old = signal.signal(signal.SIGALRM, _abort)
    signal.setitimer(signal.ITIMER_REAL, seconds)
    try:
        yield
    finally:
        signal.setitimer(signal.ITIMER_REAL, 0)
        signal.signal(signal.SIGALRM, old)


def wake_lamp(rig: Rig) -> None:
    """Weckt die Lampe, falls sie schläft (UART im Deep Sleep taub): kurzer Druck, Start abwarten."""
    try:
        lamp_console(rig, "time", timeout=3)
    except (TimeoutError, AssertionError):
        seq = rig.mark("Lampe wecken")
        rig.press("encoder_sw", 150)
        rig.wait(r"Initialized nach", after=seq, timeout=20, src=["uart0"])
        time.sleep(1.0)


def factory_reset_lamp(rig: Rig, tsf: str = "") -> None:
    """Setzt die Lampe vollständig zurück (Befehlszeile factory_reset: ganze NVS-Partition, RTC-Daten, Neustart)
    und wartet, bis sie fertig gestartet ist und der Abgleich mit dem Standard-Heimnetz vorbei ist.
    tsf: Sicherung der TSF-Bezugspunkte (tsf_backup) von VOR den Tests, wird danach wieder eingespielt — nicht
    die am Ende: Tests gleichen gegen den NTP-Server des Adapters ab, dessen Zeit nicht die echte ist; daraus
    gemessene Gänge wären falsch (gesehen: −110 statt −5 ppm)."""
    try:
        rig.wifi_off()  # Adapter aus Hotspot/Testnetz, damit nichts an der alten Verbindung hängt
    except RigError:
        pass
    wake_lamp(rig)
    seq = rig.mark("Lampe vollständig zurücksetzen")
    lamp_console(rig, "factory_reset")
    rig.wait(r"Initialized nach", after=seq, timeout=15, src=["uart0"])
    try:  # Start-Abgleich mit dem Standard-Heimnetz (meist nicht erreichbar) abwarten
        rig.wait(r"STA off|Deep sleep", after=seq, timeout=70, src=["uart0"])
    except TimeoutError:
        pass
    if tsf:
        tsf_restore(rig, tsf)


_final_reset_registered = False
_tsf_before = ""  # TSF-Sicherung vom Beginn des Testlaufs (vor dem ersten Test)


def _final_reset() -> None:
    """Läuft einmal beim Ende des Testprozesses (atexit): Lampe vollständig zurücksetzen."""
    rig = Rig()
    try:
        if not rig.connected():
            print("\nLampe NICHT zurückgesetzt: Test-Adapter nicht verbunden", file=sys.stderr)
            return
        rig.up()
        with time_limit(100, "Zurücksetzen am Ende"):
            factory_reset_lamp(rig, _tsf_before)
        print("\nLampe vollständig zurückgesetzt (factory_reset" +
              (", TSF-Router vom Testbeginn eingespielt)" if _tsf_before else ", TSF-Router NICHT gesichert)"),
              file=sys.stderr)
    except Exception as e:  # noqa: BLE001 — beim Programmende nur melden
        print(f"\nFEHLER: Lampe nicht zurückgesetzt: {e}", file=sys.stderr)
    finally:
        rig.release()
        rig.close()


def reset_lamp_at_exit(rig: Rig) -> None:
    """Meldet einmal pro Testlauf den vollständigen Reset für das Ende an (nach allen Tests, auch wenn nur
    einzelne laufen oder einer abbricht). Dazwischen wird nicht zurückgesetzt — das spart Schreibvorgänge im
    Flash der Lampe. Vorher, noch vor dem ersten Test, werden die TSF-Bezugspunkte gesichert."""
    global _final_reset_registered, _tsf_before
    if not _final_reset_registered:
        try:
            wake_lamp(rig)
            _tsf_before = tsf_backup(rig)
        except (TimeoutError, AssertionError, RigError):
            _tsf_before = ""
        atexit.register(_final_reset)
        _final_reset_registered = True


class LampTest(unittest.TestCase):
    """Basisklasse: verbindet sich mit dem Adapter und startet das Mitlesen.

    Ist der Adapter nicht verbunden, werden alle Tests der Klasse übersprungen.
    """

    rig: Rig
    # Harte Zeitgrenze (s) je Test (setUp + Test + tearDown): Tests sollen Sekunden dauern, nicht Minuten — ein
    # hängender Test bricht ab statt zu warten. Braucht ein Test wirklich länger (Deep Sleep, Wecker), setzt seine
    # Klasse den Wert ausdrücklich höher und begründet es dort. None = keine Grenze (nicht verwenden).
    TEST_MAX_S: float | None = 30.0

    def run(self, result=None):
        with time_limit(self.TEST_MAX_S, self.id()):
            return super().run(result)

    @classmethod
    def setUpClass(cls):
        cls.rig = Rig()
        if not cls.rig.connected():
            cls.rig.close()
            raise unittest.SkipTest("Test-Adapter nicht verbunden (rig status)")
        cls.rig.up()  # UART der Lampe öffnen, Status-LED überwachen
        reset_lamp_at_exit(cls.rig)  # TSF jetzt sichern; am Ende aller Tests: Lampe vollständig zurücksetzen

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

    # -- Befehlszeile der Lampe -------------------------------------------------

    @classmethod
    def console(cls, line: str, timeout: float = 8.0) -> str:
        """Befehl an die serielle Befehlszeile der Lampe → Antworttext (siehe lamp_console)."""
        return lamp_console(cls.rig, line, timeout)

    @classmethod
    def net(cls) -> dict:
        return json.loads(cls.console("net"))

    @classmethod
    def wait_home_connected(cls, timeout: float = 15.0) -> dict:
        """Wartet, bis die Lampe mit dem Testnetz verbunden ist → net-Daten."""
        t0 = time.monotonic()
        while True:
            n = cls.net()
            if n["sta"]["connected"]:
                return n
            if time.monotonic() - t0 > timeout:
                raise AssertionError(f"Lampe nach {timeout:g} s nicht mit dem Testnetz verbunden: {n}")
            time.sleep(1.0)

    # -- Testnetz (AP des Adapters) ---------------------------------------------

    @classmethod
    def net_on(cls, channel: int = TESTNET_CHANNEL) -> None:
        ssid, pw = cls.rig.project.wifi_profile(TESTNET)
        cls.rig.cmd(build("wifi", "ap", ssid, pw, channel), 15, log_as=f"wifi ap {ssid} *** {channel}")

    @classmethod
    def net_off(cls) -> None:
        cls.rig.cmd("wifi ap off")

    @classmethod
    def heimnetz_settings(cls) -> dict:
        """Lampe ins Testnetz: Testnetz als externes WLAN (ohne Fallback), NTP-Server = Adapter, 8,5 dBm (mit der
        angelöteten Antenne scheitert die Verbindung zum nahen Test-ESP ab 18,5 dBm, gemessen 24.11.2026; seit
        11.12.2026 auch mit 15 dBm oft — Anmeldung abgelaufen, Grund 2 bzw. 4: die Boards übersteuern sich)."""
        ssid, pw = cls.rig.project.wifi_profile(TESTNET)
        return {"externalSSID": ssid, "externalPW": pw, "externalSSID2": "", "externalPW2": "",
                "ntpServer": TESTNET_NTP, "txPower": 34, "staBandwidth": 0, "staRetries": 3}

    @classmethod
    def ensure_clock_synced(cls) -> None:
        """Stellt die Uhr der Lampe per NTP über das Testnetz, falls sie nicht synchron ist — ohne Internet:
        Der Adapter spannt das Testnetz auf und beantwortet NTP mit der Uhrzeit dieses PCs. Danach werden die
        Einstellungen zurückgesetzt (Befehlszeile backup/restore) und Testnetz und NTP abgeschaltet."""
        if json.loads(cls.console("time"))["synced"]:
            return
        cls.console("backup")
        cls.net_on()
        cls.rig.ntp_on()
        try:
            seq = cls.rig.mark("Uhr per NTP stellen")
            cls.console("set " + json.dumps(cls.heimnetz_settings(), separators=(",", ":")))
            cls.console("sync")
            cls.rig.wait(r"NTP sync successful|NTP sync: drift", after=seq, timeout=45, src=["uart0"])
        finally:
            seq = cls.rig.mark("Einstellungen zurück")
            cls.console("restore")
            cls.rig.ntp_off()
            cls.net_off()
            try:  # restore startet einen Abgleich mit dem eigentlichen Heimnetz; abwarten, bis er vorbei ist
                cls.rig.wait(r"STA off|STA failed", after=seq, timeout=70, src=["uart0"])
            except TimeoutError:
                pass
        if not json.loads(cls.console("time"))["synced"]:
            raise AssertionError("Uhr der Lampe per NTP über das Testnetz nicht gestellt")

    @classmethod
    def wait_home_attempt(cls, after: int, timeout: float = 70.0) -> None:
        """Nach dem Hotspot-Start: Verbindet die Lampe dazu das Heimnetz (Suche, dann höchstens 5 s Anmeldung),
        wartet, bis der Versuch durch ist — erst dann steht der Kanal des Hotspots fest."""
        if not any("Hotspot + STA started" in e.text for e in cls.rig.log(after, ["uart0"])):
            return
        try:
            cls.rig.wait(r"STA IP:|STA home|STA failed", after=after, timeout=timeout, src=["uart0"])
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
        cls.ensure_clock_synced()  # vor der Einwahl: Uhr ohne Internet per NTP vom Adapter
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
        cls.rig.wifi_off()  # alte Verbindung (z. B. vor einem Neustart der Lampe) beenden, sonst hängt der Scan
        if not cls.hotspot_visible():
            seq = cls.rig.mark("Hotspot starten")
            cls.rig.press("encoder_sw", 2500)
            cls.rig.wait(r"AP aktiv", after=seq, timeout=8, src=["uart0"])
            cls.wait_home_attempt(seq)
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
        """Gesicherte Konfiguration zurückschreiben (Teil-Updates, Szenen und Wecker getrennt) — nur Felder, die
        sich geändert haben."""
        cfg, sysc = cls.saved_config, cls.saved_system
        try:
            cls.rig.http("GET", "/ping", timeout=2)
        except RigError:
            cls.connect()  # z. B. nach Neustart oder Kanalwechsel der Lampe
        # Nur zurückschreiben, was sich geändert hat: jeder Schreibvorgang landet im Flash der Lampe
        cur_cfg, cur_sys = cls.get_json("/get_config"), cls.get_json("/get_system_config")
        changed_cfg = [k for k in CONFIG_FIELDS if cur_cfg.get(k) != cfg[k]]
        changed_sys = {k: sysc[k] for k in SYSTEM_FIELDS if cur_sys.get(k) != sysc[k]}
        steps = []
        if "sets" in changed_cfg or "activeSet" in changed_cfg:
            steps.append(("/set_config", {"sets": cfg["sets"], "activeSet": cfg["activeSet"]}))
        rest = {k: cfg[k] for k in changed_cfg if k not in ("sets", "activeSet")}
        if rest:
            steps.append(("/set_config", rest))
        if changed_sys:
            steps.append(("/set_system_config", changed_sys))
        if cur_sys.get("ledCount") != sysc["ledCount"]:
            steps.append(("/set_led_count", {"count": sysc["ledCount"]}))
        if cur_sys.get("statusLedEnabled") != sysc["statusLedEnabled"]:
            steps.append(("/set_option", {"option": "statusLed", "enabled": sysc["statusLedEnabled"]}))
        failed = []
        for url, body in steps:
            status, resp = cls.post_json(url, body)
            if status != 200:
                failed.append(f"{url}: {status} {resp}")
        if failed:
            # laut melden: sonst sichern spätere Testklassen den falschen Stand als "Original"
            raise AssertionError("Wiederherstellung fehlgeschlagen: " + "; ".join(failed))


class HeimnetzTest(LampTest):
    """Basisklasse für Tests mit Heimnetz: Der Adapter spannt das Testnetz auf (Profil TESTNET), die Lampe
    bekommt über ihre serielle Befehlszeile (src/serial_console.cpp) eine Test-Config und startet den Hotspot,
    womit sie sich auch mit dem Testnetz verbindet. Vorher sichert sie ihre Einstellungen samt Passwörtern
    (``backup``), am Ende werden sie zurückgeschrieben (``restore``). So muss die Einwahl des Adapters in den
    Hotspot nicht klappen, und kein echtes Netz wird gebraucht.

    Die Test-Config begrenzt die Sendeleistung auf 8,5 dBm (Standard der Lampe): Mit der angelöteten Antenne
    scheitert die Verbindung zum nahen Test-ESP ab 18,5 dBm (gemessen 24.11.2026, doc/wlan-und-zeit.md), seit
    11.12.2026 auch mit 15 dBm oft (Grund 2/4, die Boards übersteuern sich).
    """

    ip: str = ""     # Adresse der Lampe im Testnetz
    saved: dict = {}  # Einstellungen vor dem Test (Passwörter maskiert, nur zum Prüfen der Wiederherstellung)

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls("run").ensure_awake()
        cls.net_ssid, cls.net_pw = cls.rig.project.wifi_profile(TESTNET)
        cls.ap_pw = cls.rig.project.wifi_profile(PROFILE)[1]
        cls.saved = json.loads(cls.console("get"))
        cls.console("backup")
        cls.net_on()  # vor dem Umstellen, damit die Lampe gleich verbinden kann
        cls.rig.ntp_on()
        cls.console("ap off")  # keine Sitzung von vorher: in ihr verbände die Lampe nur auf dem Hotspot-Kanal
        cls.console("set " + json.dumps(cls.settings_for_tests(), separators=(",", ":")))
        # Geänderte Heimnetz-Daten verbinden verzögert neu (500 ms) — erst danach die Sitzung starten, sonst
        # verbände sie nur auf dem Kanal ihres Hotspots (der ändert sich in der Sitzung nicht). Ein dadurch
        # gestarteter Abgleich wird von der Sitzung übernommen bzw. abgebrochen.
        time.sleep(0.7)
        cls.console("ap on")
        cls.ip = cls.wait_home_connected()["sta"]["ip"]

    @classmethod
    def tearDownClass(cls):
        try:
            cls.console("ap off")
            cls.console("restore")
            t0 = time.monotonic()
            while json.loads(cls.console("get")).get("externalSSID") != cls.saved.get("externalSSID"):
                if time.monotonic() - t0 > 5:
                    raise AssertionError("Einstellungen der Lampe nicht zurückgesetzt")
                time.sleep(0.3)
        finally:
            try:
                cls.rig.ntp_off()
                cls.net_off()
            finally:
                super().tearDownClass()

    @classmethod
    def settings_for_tests(cls) -> dict:
        """Test-Config: Testnetz mit NTP vom Adapter (heimnetz_settings), kein Deep Sleep, Hotspot bleibt an."""
        return {**cls.heimnetz_settings(), "deepSleepEnabled": False, "apTimeoutMin": 0, "homeWithHotspot": True}

    # -- Anfragen über das Heimnetz ---------------------------------------------

    def home(self, method: str, path: str, body: str = "", token: str = "", timeout: float = 10.0) -> tuple[int, str]:
        """HTTP an die Lampe über ihre Adresse im Testnetz (Token als ?token=, der Adapter setzt keine Header)."""
        url = f"http://{self.ip}{path}"
        if token:
            url += ("&" if "?" in url else "?") + "token=" + token
        return self.rig.http(method, url, body, timeout)

    def login(self, password: str | None = None) -> tuple[int, str]:
        """POST /login → (Status, Token oder Fehlermeldung)."""
        status, text = self.home("POST", "/login", json.dumps({"password": password or self.ap_pw}))
        data = json.loads(text) if text.strip().startswith("{") else {}
        return status, data.get("token") or data.get("message", text)
