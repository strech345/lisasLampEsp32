#!/usr/bin/env python3
# Baut das Update-Paket für die Weboberfläche (Einstellungen → System → Update): Firmware und Oberfläche
# aus demselben Build in einer Datei, damit beide immer zusammen eingespielt werden.
#
# Aufbau (Little Endian, muss zu PackageHeader in src/ota.cpp passen):
#   96 Byte Kopf: "LLU1" | fwSize u32 | fsSize u32 | fwMd5 32 Hex | fsMd5 32 Hex | version 20 Byte (Nullen)
#   danach firmware.bin, danach littlefs.bin
#
# Aufruf (macht ./build.sh all): scripts/make_update.py <firmware.bin> <littlefs.bin> <ausgabe.bin> <version>
import hashlib
import struct
import sys

MAGIC = b"LLU1"
VERSION_LEN = 20


def main() -> int:
    if len(sys.argv) != 5:
        print("Aufruf: make_update.py <firmware.bin> <littlefs.bin> <ausgabe.bin> <version>", file=sys.stderr)
        return 2
    fw_path, fs_path, out_path, version = sys.argv[1:]
    with open(fw_path, "rb") as f:
        fw = f.read()
    with open(fs_path, "rb") as f:
        fs = f.read()
    # Plausibilität: Firmware beginnt mit dem ESP-Image-Magic 0xE9, das Dateisystem nicht
    if not fw or fw[0] != 0xE9:
        print(f"{fw_path} ist keine Firmware (0xE9 fehlt)", file=sys.stderr)
        return 1
    if not fs or fs[0] == 0xE9:
        print(f"{fs_path} ist kein Dateisystem-Image", file=sys.stderr)
        return 1
    ver = version.encode()[: VERSION_LEN - 1].ljust(VERSION_LEN, b"\0")
    header = struct.pack(
        "<4sII32s32s20s",
        MAGIC,
        len(fw),
        len(fs),
        hashlib.md5(fw).hexdigest().encode(),
        hashlib.md5(fs).hexdigest().encode(),
        ver,
    )
    assert len(header) == 96
    with open(out_path, "wb") as f:
        f.write(header + fw + fs)
    print(f"Update-Paket {out_path}: Version {version}, Firmware {len(fw)} B, Oberfläche {len(fs)} B")
    return 0


if __name__ == "__main__":
    sys.exit(main())
