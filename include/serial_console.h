#ifndef SERIAL_CONSOLE_H
#define SERIAL_CONSOLE_H
// Serielle Befehlszeile über UART0 (RX = C3 GPIO20, 115200 Baud) — zum Debuggen und für Hardware-Tests mit dem
// Test-Adapter (rig uart lamp send "…"), auch wenn die Weboberfläche nicht erreichbar ist (Hotspot nicht
// erreichbar, Heimnetz aus). Jede Antwort ist genau eine Zeile, die mit "@" beginnt:
//   "@<befehl> <JSON oder Text>"  bzw. "@err <Text>"
// Längere Antworten kommen in Stücken zu 400 Zeichen ("@<befehl>~ <stück>", das letzte ohne "~"), weil der
// Test-Adapter nur ≈ 512 Zeichen pro Zeile puffert; aneinandergehängt ergibt sich der ganze Text.
// Befehle (eine Zeile, Ende mit \n):
//   help                 Befehlsliste
//   get                  Systemeinstellungen als JSON (wie GET /get_system_config, Passwörter maskiert)
//   set {json}           Teil-Update der Systemeinstellungen (wie POST /set_system_config)
//   backup | restore     Systemeinstellungen samt Passwörtern im RAM sichern | zurückschreiben (für Tests:
//                        vorher sichern, Test-Config setzen, am Ende zurück; ein Neustart verwirft die Sicherung)
//   net                  Kanal/Adresse von Hotspot und Heimnetz (wie /get_net_info, ohne "via")
//   time                 Uhr: {"now" (Unix-s), "synced" (NTP < 24 h), "ntpAt" (letzter NTP-Abgleich, 0 = nie)}
//   ap on|off            Hotspot ein (wie langer Druck) bzw. aus
//   sync                 NTP-Abgleich von Hand (verbindet bei Bedarf das Heimnetz)
//   scan | scan?         WLAN-Suche starten | Ergebnis
//   test <ssid> [pw] | test?   Verbindungstest | Ergebnis
//   tune | tune? | tune clear  WLAN-Optimierung starten | Ergebnis | Messwerte löschen
//   restart              Neustart
//   factory_reset        vollständiger Werksreset: ganze NVS-Partition löschen, RTC-Daten ungültig, Neustart
// Wer am Kabel hängt, kann die Lampe ohnehin neu flashen — eine Anmeldung gibt es hier deshalb nicht.

// Aus loop() aufrufen: liest anliegende Zeichen und führt vollständige Zeilen aus (blockiert nie)
void serialConsoleLoop();

#endif // SERIAL_CONSOLE_H
