# PlatformIO-Vorbuild-Skript: Firmware-Version aus git (z. B. "f77f2bd" oder "f77f2bd-dirty").
# Die gleiche Version setzt vite.config.js in die Weboberfläche ein; die UI vergleicht beide und warnt,
# wenn UI und Firmware nicht zusammenpassen (z. B. nur das Dateisystem neu geschrieben).
# Nur system_info.cpp bekommt das Define (Build-Middleware) — sonst würde bei jeder Versionsänderung
# alles neu übersetzt.
Import("env")
import subprocess

try:
    version = subprocess.check_output(
        ["git", "describe", "--always", "--dirty", "--tags"], cwd=env["PROJECT_DIR"]
    ).decode().strip()
except Exception:
    version = "unknown"

print("Firmware-Version: " + version)


def add_version(env, node):
    local = env.Clone()
    local.Append(CPPDEFINES=[("FW_VERSION", env.StringifyMacro(version))])
    return local.Object(node)


env.AddBuildMiddleware(add_version, "*/system_info.cpp")
