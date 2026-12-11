#!/usr/bin/env python3
"""Ansage-Ordner für die Lampe vorbereiten (doc/plan-lautsprecher.md → P4.4, doc/audio.md → „Ansagen“).

Arbeitet IM Ansage-Ordner (liegt nicht im Repo: enthält Namen und eigene Stimmen). Danach den Ordner in der
Oberfläche wählen (Einstellungen → Töne → Ansagen → Ordner wählen) und hochladen.

  1. Audiodateien, die keine Opus-Dateien sind (MP3, M4A, WAV, … – alles, was ffmpeg liest): <name>.<endung> →
     <name>.opus daneben (das Original bleibt; die Oberfläche überspringt es dann still).
  2. ansagen.txt (eine Zeile je Kennung: „kennung: Text | Text | …“, # = Kommentar): jede Variante spricht die
     Sprachausgabe Piper → <kennung>.tts<n>.opus. Vorlage: scripts/ansagen.beispiel.txt.
  3. --uhrzeit <name>: Uhrzeit-Stimme mit Standardtexten → Unterordner uhrzeit.<name>/ mit 91 Dateien.
  4. Übersicht: je Kennung Varianten, Länge, geschätzte Paketgröße (Warnung ab 256 KB).

Schon vorhandene .opus bleiben (nur neu, was fehlt); --neu erzeugt alles neu.
Braucht ffmpeg/ffprobe; für 2. und 3. außerdem Piper (--piper, Standard: „piper“ im PATH) und ein Stimmen-Modell
(--modell, z. B. de_DE-thorsten-medium.onnx). Nur Python-Standardbibliothek.

Beispiele:
  scripts/make_speech_clips.py ~/ansagen
  scripts/make_speech_clips.py ~/ansagen --uhrzeit thorsten --modell ~/piper/de_DE-thorsten-medium.onnx
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

# Kennungen und Teile wie lib/lamp_logic/src/speech_ids.h
KNOWN_IDS = {"aufstehen": 1, "aufstehen2": 1, "aufstehen3": 1, "nacht": 1, "uhrzeit": 91}
PARTITION_BYTES = 256 * 1024
OTHER_AUDIO = {"mp3", "m4a", "aac", "wav", "flac", "amr", "3gp", "webm", "wma", "aiff", "aif", "mp4", "ogg"}
# Kodierung: Stille an den Enden weg, Lautheit angleichen, 24 kHz mono, Opus 12 kbit/s, 20-ms-Pakete.
# Stille am Ende über umdrehen → vorn kürzen → zurückdrehen: „stop_periods=1“ (Vorschlag im Plan) schnitt schon an der
# ersten Sprechpause ab („Hopp, raus aus den Federn!“ → nur „Hopp“, 0,2 s; gemessen 01.12.2026).
TRIM = "silenceremove=start_periods=1:start_threshold=-45dB"
FFMPEG_OPUS = ["-af", f"{TRIM},areverse,{TRIM},areverse,loudnorm=I=-16",
               "-ac", "1", "-ar", "24000", "-c:a", "libopus", "-b:a", "12k",
               "-application", "voip", "-frame_duration", "20"]

ONES = ["null", "eins", "zwei", "drei", "vier", "fünf", "sechs", "sieben", "acht", "neun", "zehn", "elf", "zwölf",
        "dreizehn", "vierzehn", "fünfzehn", "sechzehn", "siebzehn", "achtzehn", "neunzehn"]
TENS = {2: "zwanzig", 3: "dreißig", 4: "vierzig", 5: "fünfzig"}
WEEKDAYS = ["Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag", "Sonntag"]


def number_word(n: int) -> str:
    """Zahl 0–59 als deutsches Wort („einundzwanzig“)."""
    if n < 20:
        return ONES[n]
    tens, one = divmod(n, 10)
    if one == 0:
        return TENS[tens]
    return ("ein" if one == 1 else ONES[one]) + "und" + TENS[tens]


def time_texts() -> list[tuple[str, str]]:
    """Die 91 Uhrzeit-Teile (Dateiname ohne Endung, Text) in fester Reihenfolge wie speech_ids.h."""
    parts = [("es_ist", "Es ist")]
    for h in range(24):
        parts.append((f"h{h:02d}", ("ein" if h == 1 else number_word(h)) + " Uhr"))
    for m in range(1, 60):
        parts.append((f"m{m:02d}", number_word(m)))
    for d, name in enumerate(WEEKDAYS, start=1):
        parts.append((f"wd{d}", f"heute ist {name}"))
    return parts


def run(cmd: list[str]) -> None:
    """Befehl ausführen; bei Fehler mit seiner Ausgabe abbrechen."""
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit(f"Fehler bei {' '.join(cmd[:3])} …:\n{r.stderr[-800:]}")


def to_opus(src: str, dst: str) -> None:
    """Beliebige Audiodatei → Opus nach den Vorgaben der Lampe."""
    run(["ffmpeg", "-y", "-loglevel", "error", "-i", src, *FFMPEG_OPUS, dst])


def speak(piper: str, model: str, text: str, dst: str) -> None:
    """Text mit Piper sprechen und als Opus speichern."""
    with tempfile.TemporaryDirectory() as tmp:
        wav = os.path.join(tmp, "tts.wav")
        r = subprocess.run([piper, "--model", model, "--output_file", wav], input=text, capture_output=True,
                           text=True)
        if r.returncode != 0 or not os.path.exists(wav):
            sys.exit(f"Piper-Fehler bei „{text}“:\n{r.stderr[-800:]}")
        to_opus(wav, dst)


def duration_s(path: str) -> float:
    """Länge einer Audiodatei in Sekunden (ffprobe)."""
    r = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", path],
                       capture_output=True, text=True)
    try:
        return float(r.stdout.strip())
    except ValueError:
        return 0.0


def read_texts(path: str) -> dict[str, list[str]]:
    """ansagen.txt → {kennung: [Variante, …]}; unbekannte Kennungen melden."""
    out: dict[str, list[str]] = {}
    with open(path, encoding="utf-8") as f:
        for no, line in enumerate(f, start=1):
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            if ":" not in line:
                print(f"  ansagen.txt Zeile {no}: kein „kennung:“ – übersprungen")
                continue
            key, texts = line.split(":", 1)
            key = key.strip().lower()
            if KNOWN_IDS.get(key) != 1:
                print(f"  ansagen.txt Zeile {no}: „{key}“ ist keine einteilige Kennung – übersprungen")
                continue
            out.setdefault(key, []).extend(t.strip() for t in texts.split("|") if t.strip())
    return out


def find_piper(args):
    """Pfad zu Piper, wenn Programm und Stimmen-Modell da sind; sonst Hinweis und None (Sprachausgabe entfällt)."""
    piper = shutil.which(args.piper) or (args.piper if os.path.isfile(args.piper) else None)
    if not piper or not args.modell or not os.path.isfile(args.modell):
        print("Sprachausgabe übersprungen: Piper (--piper) und/oder Stimmen-Modell (--modell *.onnx) fehlen.\n"
              "  Installation: doc/audio.md → „Ansagen vorbereiten (Skript)“.")
        return None
    return piper


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("ordner", help="Ansage-Ordner")
    ap.add_argument("--uhrzeit", metavar="NAME", help="Uhrzeit-Stimme uhrzeit.NAME/ mit Piper erzeugen")
    ap.add_argument("--neu", action="store_true", help="vorhandene .opus neu erzeugen")
    ap.add_argument("--piper", default="piper", help="Piper-Programm (Standard: piper im PATH)")
    ap.add_argument("--modell", help="Piper-Stimme (.onnx), z. B. de_DE-thorsten-medium.onnx")
    args = ap.parse_args()
    folder = os.path.abspath(args.ordner)
    if not os.path.isdir(folder):
        sys.exit(f"Kein Ordner: {folder}")
    for tool in ("ffmpeg", "ffprobe"):
        if not shutil.which(tool):
            sys.exit(f"{tool} fehlt (z. B. Paket „ffmpeg“ installieren).")

    # 1. andere Audiodateien umwandeln
    for name in sorted(os.listdir(folder)):
        stem, ext = os.path.splitext(name)
        ext = ext.lower().lstrip(".")
        src = os.path.join(folder, name)
        if name.startswith(".") or not os.path.isfile(src) or ext not in OTHER_AUDIO:
            continue
        if ext == "ogg" and subprocess.run(["ffprobe", "-v", "error", "-select_streams", "a:0", "-show_entries",
                                            "stream=codec_name", "-of", "csv=p=0", src], capture_output=True,
                                           text=True).stdout.strip() == "opus":
            continue  # schon Ogg/Opus: nimmt die Oberfläche direkt
        dst = os.path.join(folder, stem + ".opus")
        if os.path.exists(dst) and not args.neu:
            continue
        print(f"Umwandeln: {name} → {stem}.opus")
        to_opus(src, dst)

    # 2. Texte sprechen
    txt = os.path.join(folder, "ansagen.txt")
    if os.path.exists(txt):
        texts = read_texts(txt)
        todo = [(k, n, t) for k, vs in texts.items() for n, t in enumerate(vs, start=1)
                if args.neu or not os.path.exists(os.path.join(folder, f"{k}.tts{n}.opus"))]
        piper = find_piper(args) if todo else None
        if piper:
            for k, n, t in todo:
                print(f"Sprechen: {k}.tts{n}.opus  „{t}“")
                speak(piper, args.modell, t, os.path.join(folder, f"{k}.tts{n}.opus"))

    # 3. Uhrzeit-Stimme
    if args.uhrzeit:
        name = re.sub(r"[^a-z0-9_]", "_", args.uhrzeit.lower())
        sub = os.path.join(folder, f"uhrzeit.{name}")
        parts = [(p, t) for p, t in time_texts() if args.neu or not os.path.exists(os.path.join(sub, p + ".opus"))]
        piper = find_piper(args) if parts else None
        if piper:
            os.makedirs(sub, exist_ok=True)
            for i, (p, t) in enumerate(parts, start=1):
                print(f"\rUhrzeit {name}: {i}/{len(parts)}", end="", flush=True)
                speak(piper, args.modell, t, os.path.join(sub, p + ".opus"))
            print()

    # 4. Übersicht
    summary: dict[str, list[tuple[str, float, int]]] = {}
    for name in sorted(os.listdir(folder)):
        path = os.path.join(folder, name)
        if os.path.isfile(path) and name.lower().endswith(".opus"):
            key = name.lower().split(".")[0]
            summary.setdefault(key, []).append((name, duration_s(path), os.path.getsize(path)))
        elif os.path.isdir(path) and name.lower().startswith("uhrzeit."):
            files = [os.path.join(path, p + ".opus") for p, _ in time_texts()]
            missing = sum(not os.path.exists(f) for f in files)
            size = sum(os.path.getsize(f) for f in files if os.path.exists(f))
            dur = sum(duration_s(f) for f in files if os.path.exists(f))
            summary.setdefault("uhrzeit", []).append((name + "/" + (f" ({missing} fehlen)" if missing else ""),
                                                      dur, size))
    total = 16
    print("\nÜbersicht:")
    for key, items in sorted(summary.items()):
        mark = "" if key in KNOWN_IDS else "   ← unbekannte Kennung, wird übersprungen"
        print(f"  {key}: {len(items)} Variante(n){mark}")
        for name, dur, size in items:
            print(f"      {name:32s} {dur:5.1f} s  {size / 1024:6.1f} KB")
            if key in KNOWN_IDS:
                total += size + 32  # Ogg-Hülle fällt weg, dafür Verzeichnis: grobe Schätzung
    print(f"Paket ≈ {total / 1024:.0f} KB von {PARTITION_BYTES // 1024} KB")
    if total > PARTITION_BYTES:
        print("WARNUNG: passt nicht in die Lampe – Varianten weglassen.")


if __name__ == "__main__":
    main()
