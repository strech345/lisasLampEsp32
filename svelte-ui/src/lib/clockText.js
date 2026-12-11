// Texte zum Stand der Uhr (Objekt "clock" aus /get_system_info, siehe clock_sync.h): Bezug der Uhrzeit und
// geschätzte Abweichung. Gemeinsam genutzt vom Systemmonitor und von Einstellungen → Synchronisation.

// Bezug der Uhrzeit (clock.ref): NTP, RDS, TSF (mit Stufe der Bezüge), Gerät, NVS-Stand oder unbekannt.
// t = Übersetzungsfunktion ($t)
export function clockRefText(c, t) {
  if (c.ref === "tsf") return c.refGen > 0 ? t("set.sysmon.refTsfGen", { g: c.refGen }) : t("set.sysmon.refTsf");
  return t("set.sysmon.ref." + (c.ref || "none"));
}

// Geschätzte größte Abweichung (ms) lesbar: "± 75 ms", "± 1,5 s", "± 4 min"; -1/fehlend = unbekannt.
// locale = Sprache für das Dezimalzeichen (localeFor($lang))
export function clockErrText(ms, t, locale) {
  if (ms == null || ms < 0) return t("set.sysmon.errUnknown");
  if (ms < 1000) return `± ${ms} ms`;
  if (ms < 60000) return `± ${(ms / 1000).toLocaleString(locale, { maximumFractionDigits: 1 })} s`;
  return `± ${Math.round(ms / 60000)} min`;
}
