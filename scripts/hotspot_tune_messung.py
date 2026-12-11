#!/usr/bin/env python3
"""Messung: Verliert ein Gerät am Hotspot während der WLAN-Optimierung („Messlauf starten“) die Verbindung –
und bei welcher Sendeleistung, mit welchem Grund, kommt es mitten im Lauf wieder?

Der Test-Adapter (esp-testrig, ESP32-C6) spielt das Handy: Er wählt sich in den Hotspot der Lampe ein, startet
den Messlauf über die serielle Befehlszeile (unabhängig vom Hotspot) und lädt danach ununterbrochen Testdaten
(GET /wifi_speedtest, wie die Weboberfläche) – die Lampe misst damit in ihren Handy-Phasen den Durchsatz.
Fallen drei Abrufe nacheinander aus, wählt er sich sofort neu ein. Am Ende werden die Abfragen mit dem
seriellen Log der Lampe zusammengeführt:
  „WiFi tune: Schritt …“     – Beginn eines Versuchs (Sendeleistung, Bandbreite)
  „WiFi tune: … ok/failed …“ – Ergebnis des Versuchs, Kanal, Geräte am Hotspot
  „WiFi tune: … Router-Ping …“ – Ping an den Router nach erfolgreichem Verbinden
  „WiFi tune: … Handy …“     – Ergebnis der Handy-Phase nach dem HT40-Versuch (Byte, KB/s, Ping)
  „AP: Geraet …“             – An-/Abmeldung am Hotspot mit Trennungsgrund (src/wifi_controller.cpp, logApClient)

Achtung: Der Messlauf zählt wie jeder andere in die Tabelle der WLAN-Optimierung (summiert im NVS).

Start:  python3 scripts/hotspot_tune_messung.py          (Laptop-WLAN bleibt unberührt, alles über den Adapter)
"""

from __future__ import annotations

import os
import re
import sys
import time

sys.path.insert(0, os.path.expanduser("~/repos/esp-testrig/host"))
from testrig.api import Rig, RigError  # noqa: E402

PROFILE = "lamp"        # WLAN-Profil des Hotspots in rig.toml
PING_TIMEOUT = 1.5      # Sekunden je /ping
LOAD_BYTES = 16384      # Testdaten je Abruf (der Adapter reicht sie über USB weiter, deshalb klein)
LOAD_TIMEOUT = 4.0      # Sekunden je Abruf
FAILS_BEFORE_JOIN = 3   # so viele Ausfälle nacheinander → neu einwählen
RUN_TIMEOUT = 600       # Sekunden: Messlauf dauert mit Handy-Phasen 3–6 min


def console(rig: Rig, line: str, timeout: float = 8.0) -> str:
    """Befehl an die serielle Befehlszeile der Lampe → Antworttext (gekürzt, wie scripts/lampe-cmd)."""
    tag = line.split(" ", 1)[0]
    seq = rig.mark(f"lampe {tag}")
    rig.uart_send(line + "\n", "lamp")
    rig.wait(rf"^@({re.escape(tag)}|err)", after=seq, timeout=timeout, src=["uart0"])
    buf = ""
    for e in rig.log(after=seq, src=["uart0"]):
        m = re.match(r"^@(\S+) ?(.*)$", e.text)
        if m and m.group(1) == tag + "~":
            buf += m.group(2)
        elif m and m.group(1) in (tag, "err"):
            return buf + m.group(2)
    return ""


def join(rig: Rig, timeout: float) -> bool:
    """Einwählen in den Hotspot; True bei Erfolg."""
    try:
        rig.wifi_join(PROFILE, timeout=timeout)
        return True
    except RigError:
        return False


def ping(rig: Rig) -> bool:
    try:
        return rig.http("GET", "/ping", timeout=PING_TIMEOUT)[0] == 200
    except RigError:
        return False


def load(rig: Rig) -> bool:
    """Testdaten abrufen (wie speedLoop() der Weboberfläche); True, wenn vollständig angekommen oder die Lampe
    gerade keine liefert (204 außerhalb der Handy-Phase, dann kurz warten)."""
    try:
        status, body = rig.http("GET", f"/wifi_speedtest?n={LOAD_BYTES}", timeout=LOAD_TIMEOUT)
        if status == 204:
            time.sleep(0.25)
            return True
        return status == 200 and len(body) >= LOAD_BYTES
    except RigError:
        return False


def main() -> int:
    rig = Rig(os.path.join(os.path.dirname(__file__), ".."))
    rig.up()

    # Hotspot einschalten und einwählen; vor dem Lauf muss /ping stabil antworten
    rig.wifi_off()
    print("Hotspot ein:", console(rig, "ap on"))
    time.sleep(3)
    if not join(rig, 20):
        print("Einwahl in den Hotspot gescheitert")
        return 1
    t0 = time.monotonic()
    while not ping(rig):
        if time.monotonic() - t0 > 20:
            print("Weboberfläche nach der Einwahl nicht erreichbar")
            return 1
        time.sleep(0.5)
    print("Adapter am Hotspot, /ping ok:", console(rig, "net"))

    start = rig.mark("Messlauf Hotspot")
    print("Messlauf:", console(rig, "tune"))
    samples: list[tuple[float, str]] = []  # (Unix-Zeit, ok|fail|join_ok|join_fail)
    fails = 0
    t0 = time.monotonic()
    done = False
    while time.monotonic() - t0 < RUN_TIMEOUT:
        ok = load(rig)
        samples.append((time.time(), "ok" if ok else "fail"))
        fails = 0 if ok else fails + 1
        if fails >= FAILS_BEFORE_JOIN:
            r = join(rig, 8)
            samples.append((time.time(), "join_ok" if r else "join_fail"))
            fails = 0
        if any("WiFi tune done" in e.text for e in rig.log(after=start, src=["uart0"])):
            done = True
            break
        if not ok:
            time.sleep(0.1)
    # Nach dem Lauf: kommt der Adapter von selbst wieder bzw. per Neueinwahl?
    for _ in range(15):
        ok = ping(rig)
        samples.append((time.time(), "ok" if ok else "fail"))
        if ok:
            break
        if not join(rig, 8):
            samples.append((time.time(), "join_fail"))
        else:
            samples.append((time.time(), "join_ok"))

    # Zeitleiste: Lampen-Log und Abfragen zusammen, nach Zeit sortiert
    events: list[tuple[float, str]] = []
    pat = re.compile(r"WiFi tune|AP: Geraet|softAP|AP aktiv|STA (Disconnected|Got IP)")
    for e in rig.log(after=start, src=["uart0"]):
        if pat.search(e.text):
            events.append((e.ts, "LAMPE  " + e.text))
    # Abfragen zu Abschnitten gleichen Ergebnisses zusammenfassen
    run_kind, run_start, run_n = None, 0.0, 0
    for ts, kind in samples:
        if kind != run_kind:
            if run_kind:
                events.append((run_start, f"ADAPTER {run_kind} ×{run_n}"))
            run_kind, run_start, run_n = kind, ts, 0
        run_n += 1
    if run_kind:
        events.append((run_start, f"ADAPTER {run_kind} ×{run_n}"))
    events.sort()
    base = events[0][0] if events else 0
    for ts, text in events:
        print(f"{ts - base:7.1f}s  {text}")
    print("Lauf fertig" if done else "Lauf nicht fertig (Zeitüberschreitung)")
    n_ok = sum(1 for _, k in samples if k == "ok")
    print(f"Abrufe: {n_ok} ok, {sum(1 for _, k in samples if k == 'fail')} Ausfälle; "
          f"Neueinwahl: {sum(1 for _, k in samples if k == 'join_ok')} ok, "
          f"{sum(1 for _, k in samples if k == 'join_fail')} gescheitert")
    rig.wifi_off()
    return 0


if __name__ == "__main__":
    sys.exit(main())
