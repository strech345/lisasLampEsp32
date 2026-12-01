#!/usr/bin/env python3
# check_event_texts.py — prüft, dass jeder Ereignistyp des Ereignisprotokolls einen Text in beiden Sprachen hat.
#
# Liest include/event_types.h (Einträge der Form "NAME = 42,"), ignoriert NONE (0) und TIME_JUMP (nur intern)
# und prüft, dass svelte-ui/src/lib/i18n/de.js und en.js jeweils den Schlüssel "ev.<nummer>" enthalten.
# Meldet fehlende Schlüssel; Exit-Code 1 bei Fehlern (auch für die CI), sonst 0.
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
IGNORIERT = {"NONE", "TIME_JUMP"}


def typen_lesen():
    """Liefert {nummer: name} aller Ereignistypen aus include/event_types.h (ohne NONE und TIME_JUMP)."""
    text = (ROOT / "include" / "event_types.h").read_text(encoding="utf-8")
    # Kommentare entfernen, damit Beispiele in Kommentaren nicht mitzählen
    text = re.sub(r"//[^\n]*", "", text)
    return {int(n): name for name, n in re.findall(r"\b([A-Z][A-Z0-9_]*) = (\d+),", text) if name not in IGNORIERT}


def main():
    """Prüft beide Sprachdateien und gibt das Ergebnis aus; Rückgabe = Exit-Code."""
    typen = typen_lesen()
    if not typen:
        print("FEHLER: keine Ereignistypen in include/event_types.h gefunden")
        return 1
    fehlend = 0
    for sprache in ("de", "en"):
        inhalt = (ROOT / "svelte-ui" / "src" / "lib" / "i18n" / f"{sprache}.js").read_text(encoding="utf-8")
        for nummer, name in sorted(typen.items()):
            if f'"ev.{nummer}"' not in inhalt:
                print(f'FEHLT in {sprache}.js: "ev.{nummer}" ({name})')
                fehlend += 1
    print(f"Ereignistexte: {len(typen)} Typen, {fehlend} fehlende Texte")
    return 1 if fehlend else 0


if __name__ == "__main__":
    sys.exit(main())
