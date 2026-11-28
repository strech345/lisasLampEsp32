#!/usr/bin/env python3
"""Opus-Testclip für den Prototyp P4.1 (doc/plan-lautsprecher.md) als C-Header erzeugen.

Liest eine Ogg-Opus-Datei, zerlegt die Ogg-Seiten in Opus-Pakete und schreibt sie als Konstanten
(`OPUS_TEST_DATA`, `OPUS_TEST_LENS`) in einen Header, den `src/audio.cpp` für `audio opus` einbindet.
Der erzeugte Header ist nicht im Repo (.gitignore): Ohne ihn baut die Firmware ohne den Testbefehl.

Aufruf (Eingabe vorher mit ffmpeg nach Opus kodieren, Befehl siehe Plan P4.1):
    python3 scripts/make_opus_test_clip.py test.opus src/opus_test_clip.h

Nur Python-Standardbibliothek.
"""
import struct
import sys


def ogg_packets(data: bytes):
    """Liefert alle Pakete eines Ogg-Datenstroms (ein logischer Strom, wie ihn ffmpeg schreibt).

    Eine Ogg-Seite: 27 Byte Kopf ("OggS", …, Anzahl Segmente an Stelle 26), dann die Segmenttabelle
    (je Segment ein Längenbyte), dann die Daten. Ein Paket endet mit dem ersten Segment < 255 Byte;
    ein Paket kann über das Seitenende hinausgehen.
    """
    pos = 0
    packet = b""
    while pos < len(data):
        if data[pos:pos + 4] != b"OggS":
            raise ValueError(f"keine Ogg-Seite an Stelle {pos}")
        nseg = data[pos + 26]
        seg_table = data[pos + 27:pos + 27 + nseg]
        pos += 27 + nseg
        for seg_len in seg_table:
            packet += data[pos:pos + seg_len]
            pos += seg_len
            if seg_len < 255:  # Paketende
                yield packet
                packet = b""


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        sys.exit(1)
    src, dst = sys.argv[1], sys.argv[2]
    packets = list(ogg_packets(open(src, "rb").read()))
    if len(packets) < 3 or not packets[0].startswith(b"OpusHead") or not packets[1].startswith(b"OpusTags"):
        raise SystemExit("keine Ogg-Opus-Datei (OpusHead/OpusTags fehlen)")
    head = packets[0]
    channels = head[9]
    pre_skip = struct.unpack_from("<H", head, 10)[0]  # Proben bei 48 kHz, die der Decoder am Anfang verwirft
    audio = packets[2:]  # die ersten beiden Pakete sind nur Kopf und Tags
    total = sum(len(p) for p in audio)
    with open(dst, "w") as f:
        f.write("// Erzeugt von scripts/make_opus_test_clip.py aus " + src.split("/")[-1] + " – nicht von Hand ändern.\n")
        f.write("// Opus-Testclip für den Prototyp P4.1 (doc/plan-lautsprecher.md), nicht im Repo.\n")
        f.write("#pragma once\n#include <stdint.h>\n\n")
        f.write(f"#define OPUS_TEST_CHANNELS {channels}\n")
        f.write(f"#define OPUS_TEST_PRESKIP_48K {pre_skip}\n")
        f.write(f"#define OPUS_TEST_PACKETS {len(audio)}\n\n")
        f.write("static const uint16_t OPUS_TEST_LENS[OPUS_TEST_PACKETS] = {\n")
        for i in range(0, len(audio), 16):
            f.write("    " + ", ".join(str(len(p)) for p in audio[i:i + 16]) + ",\n")
        f.write("};\n\n")
        f.write(f"static const uint8_t OPUS_TEST_DATA[{total}] = {{\n")
        blob = b"".join(audio)
        for i in range(0, len(blob), 20):
            f.write("    " + ", ".join(f"0x{b:02x}" for b in blob[i:i + 20]) + ",\n")
        f.write("};\n")
    print(f"{len(audio)} Pakete, {total} Byte, {channels} Kanal/Kanäle, pre-skip {pre_skip} → {dst}")


if __name__ == "__main__":
    main()
