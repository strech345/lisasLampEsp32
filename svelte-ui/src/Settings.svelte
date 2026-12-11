<!-- Einstellungsseite: Persönliches, WLAN/Hotspot, Energie & Uhr, LEDs, Töne, System, Debug und Event-Log (Accordion). -->
<script>
  import { onMount } from "svelte";
  import { messageStore } from "./stores/messageStore.js";
  import CheckButton from "./components/CheckButton.svelte";
  import { WIFI_KEYS, systemStore, lampName, celebrations, speakerEnabled } from "./stores/systemStore.js";
  import { getJson, postJson, authHeaders, downloadBytes, logout } from "./lib/api.js";
  import { isMockEnabled } from "./lib/mockData.js";
  import SpeechAnnouncements from "./components/SpeechAnnouncements.svelte";
  import SoundPreview from "./components/SoundPreview.svelte";
  import LevelCurve from "./components/LevelCurve.svelte";
  import TestRunButton from "./components/TestRunButton.svelte";
  import { testRun, testRunProgress } from "./stores/testRunStore.js";
  import SceneEditor from "./components/SceneEditor.svelte";
  import { limits, applyLimits } from "./stores/limitsStore.js";
  import SystemMonitor from "./components/SystemMonitor.svelte";
  import EventLog from "./components/EventLog.svelte";
  import { online, expectedOffline } from "./stores/connectionStore.js";
  import MessageAlert from "./components/MessageAlert.svelte";
  import { t, lang, localeFor } from "./lib/i18n.js";
  import { clockRefText, clockErrText } from "./lib/clockText.js";

  const MASK = "******"; // Platzhalter, mit dem das Gerät gespeicherte Passwörter zurückliefert

  let openSection = null; // Accordion: nur eine Sektion offen
  let pwFocus = { internalPW: false, externalPW: false, externalPW2: false };

  // Öffnet/schließt eine Sektion
  function toggleSection(name) {
    openSection = openSection === name ? null : name;
    if (openSection === "sync") loadClockInfo(); // Stand der Uhr und ob ein Heimnetz gespeichert ist
    if (openSection === "wifi") startNetPolling();
    else stopNetPolling();
  }

  // --- Kanal und Adresse von Hotspot und Heimnetz (GET /get_net_info), alle 3 s solange die WLAN-Sektion offen
  // ist. Ist ein Netz aus, liefert die Lampe die zuletzt bekannten Werte. via = "hotspot" | "home" (über welches
  // Netz diese Seite gerade läuft: Suche/Test/Optimierung trennen kurz das Heimnetz und gehen nur am Hotspot).
  let net = null;
  let netTimer = null;

  async function loadNetInfo() {
    try {
      net = await getJson("/get_net_info", { background: true });
    } catch {
      // Anzeige behält den letzten Stand
    }
  }

  function startNetPolling() {
    loadNetInfo();
    if (!netTimer) netTimer = setInterval(loadNetInfo, 3000);
  }

  function stopNetPolling() {
    if (netTimer) clearInterval(netTimer);
    netTimer = null;
  }

  // Kanal als Text ("?" = unbekannt)
  function chText(ch) {
    return ch ? String(ch) : "?";
  }

  // Zeile unter dem Hotspot-Namen: „Adresse 4.3.2.1 · Kanal 6“, ausgeschaltet mit „(zuletzt)“
  function apNetText(n, _t) {
    if (!n) return "";
    const txt = _t("set.wifi.netLine", { ip: n.ap.ip, ch: chText(n.ap.ch) });
    return n.ap.on ? txt : `${txt} ${_t("set.wifi.netLast")}`;
  }

  // Zustand des Heimnetzes unter dem SSID-Feld (die Adresse selbst steht als Link daneben)
  function staNetState(n, _t) {
    if (!n) return "";
    if (n.sta.connected) return "";
    if (n.sta.on) return _t("set.wifi.netConnecting");
    return n.sta.ip ? _t("set.wifi.netLast") : _t("set.wifi.netNever");
  }

  // Schalter „Heimnetz mit Hotspot verbinden“ sofort speichern. Ausschalten über das Heimnetz trennt die eigene
  // Verbindung — vorher nachfragen.
  async function saveHomeWithHotspot(event) {
    const on = event.target.checked;
    if (!on && viaHome && !confirm($t("set.wifi.homeOffConfirm"))) {
      event.target.checked = true;
      return;
    }
    systemStore.updateField("homeWithHotspot", on);
    await systemStore.post(["homeWithHotspot"]);
  }

  // Werkzeuge (Suche, Test, Optimierung) nur über den Hotspot
  $: viaHome = !!net && net.via === "home";

  // WLAN-Sektion und Rubrik Synchronisation speichern getrennt (je eigene Felder, eigener Knopf)
  $: hasChanges = $systemStore && systemStore.hasChanges(WIFI_KEYS);


  let warningsEnabled = true;
  let deepSleepEnabled = true;
  let ledCount = 4;        // Anzahl der LEDs im Streifen
  let animationSpeed = 200; // Animationstempo (ms je Durchlauf, Atmen/Flamme)
  let tsfFallbackEnabled = true;
  let tsfStatus = null;
  let rdsClockEnabled = false;
  let rdsStatus = null;
  let rdsRefreshInterval = null;
  let rtcCrystalEnabled = false;
  let rtcCrystalStatus = null;
  let rtcCrystalChanged = false;
  let restarting = false;

  // Töne: Lautsprecher (MAX98357A an den RDS-Pins G5–G7, schließt RDS aus). Stufen 0–7 wie in der Firmware.
  let speakerOn = false;
  let speaker4Ohm = false;
  let speakerPower = 3; // Belastbarkeit-Stufe → SPEAKER_WATTS
  let volume = 3;       // Lautstärke der Szenen-Klänge, Stufe 0 (leise) … 7 (Grenze des Lautsprechers)
  let voiceBoost = 6;   // Ansagen gegenüber dem Klang: Stufe 0–8 = −12 … +12 dB, 4 = gleich
  const VOICE_BOOST_DB_STEP = 3, VOICE_BOOST_ZERO = 4, VOICE_BOOST_MAX = 8; // wie audio_gain.h
  // Ansagen-Stufe → Text mit Vorzeichen, z. B. „+6 dB“, „0 dB“, „−3 dB“
  const voiceDb = (v) => {
    const db = (v - VOICE_BOOST_ZERO) * VOICE_BOOST_DB_STEP;
    return (db > 0 ? "+" : db < 0 ? "−" : "") + Math.abs(db) + " dB";
  };
  // Füllung eines Reglers in Prozent der Spur (für die blaue Linie, siehe .sound-range)
  const pct = (v, max) => (v * 100) / max;
  // Wecker und Schlafen (Systemeinstellungen): Dauer (min), eigene Szene (Farbe, Animation, Klang), Helligkeits- und
  // Lautstärke-Kurve (Stufe 0 = aus … 7, Mitte an Position 0–7 = 1/9 … 8/9 der Dauer), Diagramm: LevelCurve.svelte
  let alarmDuration = 30;
  let goodNightDuration = 30;
  const DEFAULT_SCENE = { colorMode: 1, animationMode: 0, sound: 0, color: { r: 255, g: 255, b: 255 } };
  let alarmScene = { ...DEFAULT_SCENE };     // Szene des Weckers (SceneEditor.svelte)
  let goodNightScene = { ...DEFAULT_SCENE }; // Szene von Gute Nacht
  let alarmCurve = { start: 2, mid: 4, end: 5, midPos: 2 };
  let goodNightCurve = { start: 3, mid: 2, end: 0, midPos: 3 };
  let alarmLightCurve = { start: 1, mid: 7, end: 7, midPos: 5 };
  let getupPct = [25, 50, 75]; // Aufsteh-Ansagen Stufe 1–3 in % der Weckdauer
  let getupEnabled = true;      // Aufsteh-Ansagen sprechen; aus → Uhrzeit-Häkchen gesperrt, Marker weg
  let getupSayTime = true;      // nach jeder Aufsteh-Ansage die Uhrzeit
  const GETUP_COLOR = "#7a8794"; // Marker der Aufsteh-Ansagen
  let goodNightLightCurve = { start: 7, mid: 4, end: 0, midPos: 3 };
  const LIGHT_COLOR = "#e8913a", VOLUME_COLOR = "#5b7fd6"; // Linienfarben in Wecker und Schlafen: Helligkeit orange, Lautstärke blau
  // Linien für das gemeinsame Diagramm (LevelCurve.svelte): Helligkeit, mit Lautsprecher dazu die Lautstärke
  function curveLines(light, volume, lightKey, volumeKey, withVolume) {
    const out = [{ key: lightKey, curve: light, color: LIGHT_COLOR, label: $t("set.curve.light") }];
    if (withVolume) out.push({ key: volumeKey, curve: volume, color: VOLUME_COLOR, label: $t("set.curve.title") });
    return out;
  }
  // Vorschau beim Halten eines Punkts: Helligkeits-Linien zeigen die Stufe an der Lampe, Lautstärke-Linien spielen
  // den Klang des Abschnitts (ohne Klang: Probeton) in dieser Lautstärke; Loslassen stellt alles wieder her
  function previewCurve(e) {
    const { key, level } = e.detail;
    const light = key.endsWith("LightCurve");
    const sound = (key.startsWith("alarm") ? alarmScene : goodNightScene).sound;
    postJson("/curve_preview", light ? { kind: "light", level } : { kind: "volume", level, sound }).catch(() => {});
  }
  function previewEnd() {
    postJson("/curve_preview", { kind: "stop" }).catch(() => {});
  }

  // Geänderte Kurve aus dem Diagramm übernehmen und speichern
  function saveCurve(e) {
    const { key, curve } = e.detail;
    if (key === "alarmLightCurve") alarmLightCurve = curve;
    else if (key === "alarmCurve") alarmCurve = curve;
    else if (key === "goodNightLightCurve") goodNightLightCurve = curve;
    else if (key === "goodNightCurve") goodNightCurve = curve;
    saveSpeakerField(key, curve);
  }
  const SPEAKER_WATTS = [0.25, 0.5, 0.75, 1, 1.5, 2, 2.5, 3];

  // Persönliches: Name der Lampe und Party-Tage (eigener Speichern-Knopf)
  // Grenzen (Anzahl Party-Tage, Namenslänge, LEDs, Zeiten) kommen aus der Firmware: $limits (limitsStore.js)
  let personalName = "";
  let personalDays = [];        // [{month, day}], Monat 1–12
  let personalOriginal = "";    // gespeicherter Stand als JSON (Änderungsanzeige)

  // Debug-Schalter (wirken sofort)
  let statusLedEnabled = true;
  let serialLogEnabled = true;
  let eventLogEnabled = true;
  let logToUsb = false;

  // Prop: Navigation zurück zur Hauptseite
  export let onNavigateBack;

  // Zeigt einen Fehler als Meldung an
  function showError(prefix, e) {
    messageStore.show("error", `${prefix}: ${e.message}`);
  }

  // Komponente wird nur gerendert, wenn der Dialog offen ist → einmal laden.
  onMount(() => {
    systemStore.load();
    loadSwitches();
    loadTsfStatus();
    loadClockInfo();
    loadRdsStatus();
    loadRtcCrystalStatus();
    resumeTune();
    loadNetInfo(); // via (Hotspot/Heimnetz) und loginRequired: Abmelde-Knopf unter Persönlich, Sperren der Werkzeuge
    // Beim Verlassen Intervalle aufräumen
    return () => {
      stopRdsPolling();
      stopNetPolling();
    };
  });

  // Startet das RDS-Status-Polling (nie doppelt)
  function startRdsPolling() {
    if (rdsRefreshInterval) return;
    rdsRefreshInterval = setInterval(() => loadRdsStatus(true), 10000);
  }

  // Stoppt das RDS-Status-Polling
  function stopRdsPolling() {
    if (rdsRefreshInterval) {
      clearInterval(rdsRefreshInterval);
      rdsRefreshInterval = null;
    }
  }

  // Setzt einen Schalter der Lampe (warnings, deepSleep, tsfFallback, rdsClock, rtcCrystal,
  // statusLed, serialLog, eventLog, logUsb)
  function setOption(option, enabled) {
    return postJson("/set_option", { option, enabled });
  }

  // Lädt Schalter, LED-Anzahl, Persönliches und Debug (stehen in den Systemeinstellungen).
  // afterSaveError: Aufruf nach einem gescheiterten Speichern — klappt auch das Laden nicht (Lampe weg), kommt der
  // zuletzt geladene Stand zurück, damit kein ungespeicherter Wert stehen bleibt; die Meldung „Speichern
  // fehlgeschlagen“ bleibt dann sichtbar (keine zweite Meldung darüber).
  let lastSettings = null; // zuletzt von der Lampe geladene Systemeinstellungen
  async function loadSwitches(afterSaveError = false) {
    try {
      const s = await getJson("/get_system_config");
      lastSettings = s;
      applySettings(s);
    } catch (e) {
      if (afterSaveError) {
        if (lastSettings) applySettings(lastSettings);
      } else {
        showError($t("set.err.loadSettings"), e);
      }
    }
  }

  // Übernimmt geladene Systemeinstellungen in die Felder der Seite
  function applySettings(s) {
    {
      applyLimits(s.limits);
      warningsEnabled = s.warningsEnabled;
      deepSleepEnabled = s.deepSleepEnabled;
      if (s.ledCount) ledCount = s.ledCount;
      statusLedEnabled = s.statusLedEnabled ?? true;
      serialLogEnabled = s.serialLogEnabled ?? true;
      eventLogEnabled = s.eventLogEnabled ?? true;
      logToUsb = s.logToUsb ?? false;
      speakerOn = s.speakerOn ?? false;
      speaker4Ohm = s.speaker4Ohm ?? false;
      speakerPower = s.speakerPower ?? 3;
      volume = s.volume ?? 3;
      voiceBoost = s.voiceBoost ?? 6;
      if (s.alarmCurve) alarmCurve = s.alarmCurve;
      if (s.goodNightCurve) goodNightCurve = s.goodNightCurve;
      if (s.alarmLightCurve) alarmLightCurve = s.alarmLightCurve;
      if (Array.isArray(s.getupPct)) getupPct = s.getupPct;
      getupEnabled = s.getupEnabled ?? true;
      getupSayTime = s.getupSayTime ?? true;
      if (s.goodNightLightCurve) goodNightLightCurve = s.goodNightLightCurve;
      alarmDuration = s.alarmDuration ?? 30;
      goodNightDuration = s.goodNightDuration ?? 30;
      if (s.alarmScene) alarmScene = s.alarmScene;
      if (s.goodNightScene) goodNightScene = s.goodNightScene;
      animationSpeed = s.animationSpeed ?? 200;
      personalName = s.lampName || "";
      personalDays = (s.celebrations || []).map((c) => ({ month: c.month, day: c.day }));
      personalOriginal = JSON.stringify({ n: personalName, d: personalDays });
    }
  }

  // Speichert die LED-Anzahl (wirkt sofort); ungültige Eingaben werden zurückgesetzt
  async function handleLedCountChange(event) {
    const value = parseInt(event.target.value, 10);
    if (!Number.isInteger(value) || value < 1 || value > $limits.maxLeds) {
      messageStore.show("error", $t("set.msg.ledRange", { max: $limits.maxLeds }));
      loadSwitches(true);
      return;
    }
    try {
      await postJson("/set_led_count", { count: value });
      ledCount = value;
      messageStore.show("success", $t("set.msg.ledSaved", { n: value }));
    } catch (e) {
      showError($t("set.err.saveFailed"), e);
      loadSwitches(true);
    }
  }

  // Schaltet den Lautsprecher ein/aus (sofort, kein Neustart); bei RDS an lehnt die Lampe mit 409 ab
  async function handleSpeakerToggle() {
    try {
      await setOption("speaker", speakerOn);
      speakerEnabled.set(speakerOn); // Hauptseite: Klang-Auswahl je Szene ein-/ausblenden
    } catch (e) {
      showError($t("set.err.saveFailed"), e);
      loadSwitches(true);
    }
  }

  // Speichert ein Feld der Systemeinstellungen sofort (Töne, Wecker, Schlafen, Animationstempo); bei Fehler Stand
  // neu laden
  // Szene von Wecker bzw. Gute Nacht ändern (key "alarmScene" / "goodNightScene"): sofort anzeigen und nur die
  // geänderten Felder schicken (die Lampe behält den Rest)
  function saveScene(key, patch) {
    if (key === "alarmScene") alarmScene = { ...alarmScene, ...patch };
    else goodNightScene = { ...goodNightScene, ...patch };
    saveSpeakerField(key, patch);
  }

  async function saveSpeakerField(field, value) {
    try {
      await postJson("/set_system_config", { [field]: value });
    } catch (e) {
      showError($t("set.err.saveFailed"), e);
      loadSwitches(true);
    }
  }

  // Ganzzahl-Feld in [min, max] prüfen und speichern; ungültig → Meldung und Anzeige zurück auf `current`
  function saveIntField(field, event, min, max, current, label) {
    const raw = event.target.value;
    const v = Number(raw);
    if (raw === "" || !Number.isInteger(v) || v < min || v > max) {
      messageStore.show("error", $t("set.err.range", { label, min, max }));
      event.target.value = current;
      return null;
    }
    saveSpeakerField(field, v);
    return v;
  }

  // Belastbarkeit als Text in der gewählten Sprache, z. B. Stufe 0 → "0,25 W" (de) bzw. "0.25 W" (en)
  function wattText(level, _lang) {
    return `${SPEAKER_WATTS[level].toLocaleString(localeFor(_lang))} W`;
  }

  // Speichert einen Debug-Schalter; bei Fehler Stand neu laden
  async function handleDebugToggle(option, enabled) {
    try {
      await setOption(option, enabled);
    } catch (e) {
      showError($t("set.err.saveFailed"), e);
      loadSwitches(true);
    }
  }

  // Tage im Monat (Februar mit 29, damit der 29.2. als Party-Tag möglich ist)
  function daysInMonth(month) {
    return new Date(2024, month, 0).getDate();
  }

  // Fügt einen Party-Tag hinzu (heute als Vorschlag)
  function addPartyDay() {
    if (personalDays.length >= $limits.maxCelebrations) return;
    const now = new Date();
    personalDays = [...personalDays, { month: now.getMonth() + 1, day: now.getDate() }];
    savePersonal();
  }

  // Entfernt einen Party-Tag
  function removePartyDay(index) {
    personalDays = personalDays.filter((_, i) => i !== index);
    savePersonal();
  }

  // Monat geändert: Tag ggf. auf das Monatsende kürzen
  function handleMonthChange(index) {
    const d = personalDays[index];
    if (d.day > daysInMonth(d.month)) d.day = daysInMonth(d.month);
    personalDays = personalDays;
    savePersonal();
  }

  // Monatsnamen in der gewählten Sprache
  $: monthNames = Array.from({ length: 12 }, (_, i) =>
    new Date(2024, i, 1).toLocaleString(localeFor($lang), { month: "long" }));

  // Speichert Name und Party-Tage sofort nach jeder Änderung (Feld verlassen, Monat gewählt, Tag
  // hinzugefügt/entfernt) — wie die Dauer-Felder der Startseite, ohne Erfolgsmeldung. Ungültig → Meldung
  // und gespeicherten Stand wiederherstellen. Kein WLAN-Neustart.
  async function savePersonal() {
    const name = personalName.trim();
    const restore = () => {
      const o = JSON.parse(personalOriginal);
      personalName = o.n;
      personalDays = o.d;
    };
    if (name.length < 1 || byteLength(name) > $limits.lampNameMax) {
      messageStore.show("error", $t("set.val.lampName", { max: $limits.lampNameMax }));
      restore();
      return;
    }
    for (const d of personalDays) {
      if (!Number.isInteger(d.day) || d.day < 1 || d.day > daysInMonth(d.month)) {
        messageStore.show("error", $t("set.val.partyDay"));
        restore();
        return;
      }
    }
    const state = JSON.stringify({ n: name, d: personalDays });
    if (state === personalOriginal) return; // nichts geändert
    try {
      await postJson("/set_system_config", { lampName: name, celebrations: personalDays });
      personalName = name;
      personalOriginal = state;
      lampName.set(name);
      celebrations.set(personalDays.map((d) => ({ ...d })));
    } catch (e) {
      showError($t("set.err.saveFailed"), e);
    }
  }

  // Speichert den Warnungs-Schalter
  async function handleWarningsToggle() {
    try {
      await setOption("warnings", warningsEnabled);
    } catch (e) {
      showError($t("set.err.saveFailed"), e);
      loadSwitches(true);
    }
  }

  // Speichert den Deep-Sleep-Schalter
  async function handleDeepSleepToggle() {
    try {
      await setOption("deepSleep", deepSleepEnabled);
    } catch (e) {
      showError($t("set.err.saveFailed"), e);
      loadSwitches(true);
    }
  }

  // Lädt Zustand und Status des TSF-Zeitfallbacks
  async function loadTsfStatus() {
    try {
      const data = await getJson("/get_tsf_fallback");
      tsfFallbackEnabled = data.enabled;
      tsfStatus = data;
    } catch (e) {
      showError($t("set.err.tsfStatus"), e);
    }
  }

  // Speichert den TSF-Schalter
  async function handleTsfToggle() {
    try {
      await setOption("tsfFallback", tsfFallbackEnabled);
    } catch (e) {
      showError($t("set.err.saveFailed"), e);
      tsfFallbackEnabled = !tsfFallbackEnabled; // nicht gespeichert: Schalter zurück (auch wenn Laden scheitert)
      loadTsfStatus();
    }
  }

  // Lädt Zustand und Status des externen RTC-Quarzes
  async function loadRtcCrystalStatus() {
    try {
      const data = await getJson("/get_rtc_crystal");
      rtcCrystalEnabled = data.enabled;
      rtcCrystalStatus = data;
    } catch (e) {
      showError($t("set.err.rtcStatus"), e);
    }
  }

  // Sucht den Quarz (POST /search_rtc_crystal, ≤ 2 s auf dem Gerät) und fragt den Status ab, bis die Suche fertig ist
  let rtcSearchBusy = false;
  async function searchRtcCrystal() {
    rtcSearchBusy = true;
    try {
      await postJson("/search_rtc_crystal");
      const end = Date.now() + 8000;
      do {
        await sleep(700);
        rtcCrystalStatus = await getJson("/get_rtc_crystal");
      } while (rtcCrystalStatus.searching && Date.now() < end);
      messageStore.show(rtcCrystalStatus.available ? "success" : "info",
        $t(rtcCrystalStatus.available ? "set.clock.rtcFound" : "set.clock.rtcNotFound"));
    } catch (e) {
      showError($t("set.err.rtcStatus"), e);
    }
    rtcSearchBusy = false;
  }

  // Merkt, dass der Quarz-Schalter geändert wurde (Übernahme erst per Button, braucht Neustart)
  function handleRtcCrystalToggle() {
    rtcCrystalChanged = true;
  }

  // Speichert die Quarz-Einstellung; das Gerät startet neu
  async function applyRtcCrystal() {
    try {
      await setOption("rtcCrystal", rtcCrystalEnabled);
      messageStore.show("success", $t("set.msg.rtcSaved"));
      setTimeout(() => location.reload(), 6000);
    } catch (e) {
      showError($t("set.err.saveFailed"), e);
      rtcCrystalEnabled = !rtcCrystalEnabled; // nicht gespeichert: Schalter zurück
    }
  }

  // Lädt Zustand und Status der RDS-Uhr; startet das Polling, wenn RDS aktiv ist.
  // background = automatisches Nachladen (zählt nicht als Bedienung)
  async function loadRdsStatus(background = false) {
    try {
      const data = await getJson("/get_rds_clock", { background });
      rdsClockEnabled = data.enabled;
      rdsStatus = data;
      if (rdsClockEnabled) startRdsPolling();
      else stopRdsPolling();
    } catch (e) {
      // Bei Polling-Fehlern nicht dauernd Meldungen zeigen
      if (!rdsRefreshInterval) showError($t("set.err.rdsStatus"), e);
    }
  }

  // Schaltet RDS ein/aus und startet bzw. stoppt das Polling
  async function handleRdsToggle() {
    try {
      await setOption("rdsClock", rdsClockEnabled);
      if (rdsClockEnabled) startRdsPolling();
      else stopRdsPolling();
    } catch (e) {
      showError($t("set.err.saveFailed"), e);
      loadRdsStatus();
    }
  }

  // Zeitpunkt aus "vor ms Millisekunden" (Angabe der Lampe) als "20.11. 14:32" — absolut statt
  // "vor X", damit die Anzeige nicht veraltet, solange die Seite offen ist
  function formatAt(msAgo) {
    if (!msAgo) return "—";
    const d = new Date(Date.now() - msAgo);
    const p = (n) => String(n).padStart(2, "0");
    const time = `${p(d.getHours())}:${p(d.getMinutes())}`;
    // Deutsch: Tag.Monat. — Englisch: Monat/Tag
    return $lang === "en" ? `${p(d.getMonth() + 1)}/${p(d.getDate())} ${time}` : `${p(d.getDate())}.${p(d.getMonth() + 1)}. ${time}`;
  }

  // Gang in ppb als ppm mit Vorzeichen und zwei Nachkommastellen, z. B. 12437 → "+12.44"
  const fmtPpb = (ppb) => (ppb >= 0 ? "+" : "−") + (Math.abs(ppb) / 1000).toFixed(2);
  // Unsicherheit des Gangs in ppb als ppm: 48 → "±0.05"
  const fmtSd = (ppb) => "±" + (ppb / 1000).toFixed(2);

  // Gang in ppb als Abweichung pro Tag in ms ohne Einheit (steht im Spaltenkopf): 1 ppm = 86,4 ms/Tag → "+259"
  function fmtPerDay(ppb) {
    const ms = Math.abs(ppb) * 0.0864;
    const sign = ppb >= 0 ? "+" : "−";
    return `${sign}${Math.round(ms)}`; // Einheit ms steht im Spaltenkopf (spart Breite)
  }

  // Laufzeit eines Routers (s) für die schmale Tabellenspalte, nur eine Einheit: "45 min", "9 h", "12 T"
  function fmtUptime(sec) {
    const m = Math.floor(sec / 60);
    if (m < 60) return `${m} min`;
    if (m < 2880) return `${Math.floor(m / 60)} h`;
    return $t("set.clock.tsfApsUpDays", { n: Math.floor(m / 1440) });
  }

  // Restgültigkeit des TSF-Fallbacks ab jetzt: Wie lange noch, bis die Uhr ohne NTP um TSF_OK_ERR_S danebenliegen
  // kann (95 %)? Die Firmware liefert die Reichweite ab dem letzten Snapshot (reachS: aus der Unsicherheit des
  // Gang-Filters je Router, Median); hier geht die Zeit seit dem Snapshot ab (lastSnapshotMs). Waren es 2 Monate
  // und gab es seit 3 Monaten kein NTP, ist sie seit ~1 Monat abgelaufen.
  const TSF_OK_ERR_S = 15; // wie TSF_REACH_ERR_S in der Firmware (lib/lamp_logic/src/tsf_math.h)

  // Zeitspanne in Tagen grob in einer Einheit: "~5 h", "~3 Tage", "~2 Wochen", "~4 Monate", "über 1 Jahr"
  function fmtReach(days, _t) {
    if (days >= 365) return _t("set.clock.tsfReachYear");
    if (days >= 60) return _t("set.clock.tsfReachMonths", { n: Math.floor(days / 30) });
    if (days >= 14) return _t("set.clock.tsfReachWeeks", { n: Math.floor(days / 7) });
    if (days >= 1) return _t("set.clock.tsfReachDays", { n: Math.floor(days) });
    return _t("set.clock.tsfReachHours", { n: Math.max(1, Math.floor(days * 24)) });
  }

  // Liefert nur den Wert (fett hinter „Ohne NTP noch gültig:“): "~2 Monate" bzw. "abgelaufen seit ~4 Wochen";
  // "noch offen", solange kein Router einen bekannten Gang hat (reachAps = 0).
  function tsfReachText(st, _t) {
    if (!st || !(st.reachAps > 0) || !(st.reachS > 0)) return _t("set.clock.tsfFitNone");
    // Reichweite ab dem letzten Snapshot minus die Zeit seither (0, wenn die Lampe die Zeit nicht kennt)
    const leftDays = st.reachS / 86400 - (st.lastSnapshotMs || 0) / 86400000;
    if (leftDays <= 0) return _t("set.clock.tsfReachExpired", { since: fmtReach(-leftDays, _t) });
    return fmtReach(leftDays, _t);
  }

  // Zeitspanne in Sekunden kurz: "45 min", "5 h 10 min", "3 Tage"
  function fmtSpan(sec) {
    const m = Math.round((sec || 0) / 60);
    if (m < 60) return `${m} min`;
    if (m < 2880) return `${Math.floor(m / 60)} h${m % 60 ? ` ${m % 60} min` : ""}`;
    return $t("set.clock.days", { n: Math.round(m / 1440) });
  }

  // Länge eines Strings in UTF-8-Bytes (SSID/Passwort-Grenzen gelten in Bytes)
  function byteLength(str) {
    return new TextEncoder().encode(str).length;
  }

  // Prüft ein Passwortfeld beim Tippen: leer (= kein Passwort) und Maske sind ok, sonst 8–63 Bytes.
  // Gibt den Hinweistext oder "" zurück.
  function pwProblem(pw) {
    if (!pw || pw === MASK) return "";
    const len = byteLength(pw);
    if (len < 8) return $t("set.wifi.pwShort", { n: len });
    if (len > 63) return $t("set.wifi.pwLong");
    return "";
  }

  // Prüft Minutenfelder ([Feld, min, max, Bezeichnung]) wie die Firmware (json_utils.cpp); Fehlertext oder null
  function checkMinutes(s, checks) {
    for (const [field, min, max, label] of checks) {
      const v = s[field];
      if (!Number.isInteger(v) || v < min || v > max) {
        return $t("set.val.minutes", { label, min, max });
      }
    }
    return null;
  }

  // --- WLAN-Sektion: jede Zeilengruppe hat ihren eigenen Haken (voll = gespeichert, gestrichelt = Änderung) ---
  const AP_KEYS = ["internalSSID", "internalPW"];
  const EXT_KEYS = { 1: ["externalSSID", "externalPW"], 2: ["externalSSID2", "externalPW2"] };
  $: dirtyAp = $systemStore && systemStore.hasChanges(AP_KEYS);
  $: dirty1 = $systemStore && systemStore.hasChanges(EXT_KEYS[1]);
  $: dirty2 = $systemStore && systemStore.hasChanges(EXT_KEYS[2]);
  let apBusy = false;

  // Springt zum Passwortfeld, wenn dort ein Fehler steht (der Text steht schon unter dem Feld); true = Fehler
  function focusPwProblem(field) {
    if (!pwProblem($systemStore[field])) return false;
    const el = document.getElementById(field);
    el?.scrollIntoView({ block: "center", behavior: "smooth" });
    el?.focus();
    return true;
  }

  // Hotspot-Haken: Name/Passwort prüfen und speichern (testen lässt sich der eigene Hotspot nicht).
  // Bei Änderung startet die Lampe den Hotspot neu → Handy muss sich neu verbinden.
  async function saveHotspot() {
    if (focusPwProblem("internalPW")) return;
    const len = byteLength($systemStore.internalSSID);
    if (len < 1 || len > 32) {
      messageStore.show("error", $t("set.val.hotspotSsid"));
      return;
    }
    if (!dirtyAp) {
      messageStore.show("success", $t("set.wifi.alreadySaved"));
      return;
    }
    apBusy = true;
    if (await systemStore.post(AP_KEYS)) messageStore.show("success", $t("set.msg.savedApRestart"));
    apBusy = false;
  }

  // Minutenfeld beim Verlassen speichern (wie die Dauer-Felder der Startseite): ungültig → Meldung und
  // gespeicherten Wert wieder anzeigen; gültig → sofort senden, ohne Erfolgsmeldung
  async function saveMinutes(field, min, max, label, event) {
    const raw = event.target.value;
    const value = Number(raw);
    if (raw === "" || !Number.isInteger(value) || value < min || value > max) {
      messageStore.show("error", $t("set.val.minutes", { label, min, max }));
      systemStore.revertField(field);
      event.target.value = $systemStore[field];
      return;
    }
    systemStore.updateField(field, value);
    await systemStore.post([field]);
  }

  // Ganzzahl ohne Einheit speichern (z. B. Wiederholungen je WLAN), sonst wie saveMinutes
  async function saveCount(field, min, max, label, event) {
    const raw = event.target.value;
    const value = Number(raw);
    if (raw === "" || !Number.isInteger(value) || value < min || value > max) {
      messageStore.show("error", $t("set.val.count", { label, min, max }));
      systemStore.revertField(field);
      event.target.value = $systemStore[field];
      return;
    }
    systemStore.updateField(field, value);
    await systemStore.post([field]);
  }

  // „Standard: 300 min“ unter der Bezeichnung eines Felds (Wert aus limits.defaults der Firmware)
  function stdText(value, unit, _t) {
    return $t("set.std", { v: unit ? `${value} ${unit}` : value });
  }

  // NTP-Server speichern (beim Verlassen des Felds): je Eintrag nur Buchstaben, Ziffern, Punkt, Bindestrich
  // Bis zu limits.ntpServerCount (3) Server, durch Komma getrennt; wird wie in der Firmware als "a, b, c" gespeichert
  async function saveNtpServer(event) {
    const parts = event.target.value.split(",").map((s) => s.trim());
    const value = parts.join(", ");
    const ok = parts.length <= $limits.ntpServerCount && parts.every((s) => /^[A-Za-z0-9.-]+$/.test(s))
      && value.length <= $limits.ntpServerMax;
    if (!ok) {
      messageStore.show("error", $t("set.val.ntpServer", { max: $limits.ntpServerMax, n: $limits.ntpServerCount }));
      systemStore.revertField("ntpServer");
      event.target.value = $systemStore.ntpServer;
      return;
    }
    event.target.value = value;
    systemStore.updateField("ntpServer", value);
    if (await systemStore.post(["ntpServer"])) messageStore.show("success", $t("set.clock.ntpServerSaved"));
  }

  // Haken eines externen WLANs (1 = Haupt, 2 = Fallback): Verbindung testen; bei Erfolg und ungespeicherten
  // Änderungen gleich speichern. Leere SSID mit Änderung = Netz entfernen (ohne Test).
  async function checkExternal(slot) {
    const [ssidField, pwField] = EXT_KEYS[slot];
    const dirty = slot === 1 ? dirty1 : dirty2;
    if (focusPwProblem(pwField)) return;
    if (byteLength($systemStore[ssidField]) > 32) {
      messageStore.show("error", $t("set.val.extSsid"));
      return;
    }
    if (!$systemStore[ssidField]) {
      if (dirty && (await systemStore.post(EXT_KEYS[slot]))) {
        testSlot = slot;
        testError = "";
        testResult = "removed";
        loadClockInfo(); // Knopf „von NTP“ hängt am gespeicherten Heimnetz
      }
      return;
    }
    await startTest(slot, ssidField, pwField);
    if (testResult === "ok" && dirty && (await systemStore.post(EXT_KEYS[slot]))) {
      testResult = "okSaved";
      loadClockInfo();
    }
  }

  // Übernimmt eine Texteingabe in den Store
  function handleFieldChange(field, event) {
    systemStore.updateField(field, event.target.value);
  }

  // --- WLAN finden / testen (Lampe sucht bzw. verbindet sich testweise; Ergebnis per Abfrage) ---
  let scanBusy = false;
  let scanSlot = 0;          // 1 = externes WLAN, 2 = Fallback; dort erscheint die Auswahl
  let scanResults = null;    // [{ssid, rssi, secure}] oder null
  let testBusy = false;
  let testSlot = 0;
  let testResult = "";       // running | ok | wrong_password | not_found | timeout | failed | error
  let testError = "";        // Fehlertext der Lampe (z. B. ungültige Eingabe), erscheint unter dem Feld

  const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

  // Fragt einen Status-Endpunkt ab, bis er fertig ist; Verbindungsfehler zwischendurch sind normal
  // (beim Test kann der Hotspot kurz den Kanal wechseln)
  async function pollUntilDone(url, maxMs) {
    const end = Date.now() + maxMs;
    while (Date.now() < end) {
      await sleep(1000);
      try {
        const data = await getJson(url);
        if (data.status === "done" || data.status === "failed") return data;
      } catch (e) {
        // weiter versuchen
      }
    }
    return null;
  }

  // Startet die WLAN-Suche und zeigt die gefundenen Netze unter dem SSID-Feld von slot
  async function startScan(slot) {
    scanSlot = slot;
    scanResults = null;
    scanBusy = true;
    try {
      await postJson("/trigger_wifi_scan");
      const data = await pollUntilDone("/get_wifi_scan", 25000);
      if (!data || data.status === "failed") {
        messageStore.show("error", $t("set.wifi.scanFailed"));
        scanSlot = 0;
      } else {
        scanResults = data.networks || [];
      }
    } catch (e) {
      showError($t("set.wifi.scanFailed"), e);
      scanSlot = 0;
    }
    scanBusy = false;
  }

  // Übernimmt das gewählte Netz als SSID und schließt die Auswahl
  function pickNetwork(field, event) {
    if (!event.target.value) return;
    systemStore.updateField(field, event.target.value);
    scanSlot = 0;
    scanResults = null;
  }

  // Signalstärke als Balken
  function signalText(rssi) {
    return rssi >= -55 ? "▂▄▆█" : rssi >= -67 ? "▂▄▆" : rssi >= -78 ? "▂▄" : "▂";
  }

  // Testet SSID + Passwort (Werte aus den Feldern, auch ungespeichert)
  async function startTest(slot, ssidField, pwField) {
    testSlot = slot;
    testResult = "running";
    testError = "";
    testBusy = true;
    try {
      await postJson("/test_wifi", { slot, ssid: $systemStore[ssidField], password: $systemStore[pwField] || "" });
      const data = await pollUntilDone("/get_wifi_test", 30000);
      testResult = data ? data.result : "error";
    } catch (e) {
      testResult = "error";
      testError = e.message;
    }
    testBusy = false;
  }

  // --- WLAN-Optimierung (Messhilfe; POST /trigger_wifi_tune, GET /get_wifi_tune, POST /clear_wifi_tune) ---
  // Ein Lauf verbindet jede Kombination aus Sendeleistung und Bandbreite einmal; die Lampe summiert die Ergebnisse
  // über alle Läufe (bis „Tabelle löschen“). Übernommen wird nichts: Der Benutzer wählt die Funkwerte selbst.
  const RADIO_KEYS = ["txPower", "apBandwidth", "staBandwidth"];
  let tuneBusy = false;
  let tune = null;        // letzte Antwort von /get_wifi_tune
  let tuneError = false;
  let radioBusy = false;
  $: dirtyRadio = $systemStore && systemStore.hasChanges(RADIO_KEYS);

  // Bandbreite als Text: 0 = Treiber-Standard
  function bwText(bw) {
    return bw === 20 ? "HT20" : bw === 40 ? "HT40" : $t("set.wifi.radioDefault");
  }

  // „Standard“ mit dem, was der WLAN-Treiber dabei wählt (sobald die Lampe das einmal ermittelt hat);
  // ifx = Schnittstelle in /get_net_info: n.ap (Hotspot) bzw. n.sta (Heimnetz)
  function bwDefaultText(ifx, _t) {
    const d = ifx && ifx.bwDefault;
    return d ? `${_t("set.wifi.radioDefault")} (HT${d})` : _t("set.wifi.radioDefault");
  }

  // Zeile unter einer Bandbreite: welche Strecke sie betrifft, dazu die tatsächlich (bzw. zuletzt) genutzte.
  // live = Schnittstelle gerade aktiv (Hotspot an bzw. Heimnetz verbunden), sonst „(zuletzt)“; ohne bekannten
  // Wert (z. B. Hotspot aus) nur die Strecke.
  function bwInfoText(path, ifx, live, _t) {
    const p = _t(path);
    if (!ifx || !ifx.bw) return p;
    const used = _t("set.wifi.radioBwInUse", { bw: `HT${ifx.bw}` });
    return `${p} · ${used}${live ? "" : " " + _t("set.wifi.netLast")}`;
  }

  // Sendeleistung in 0,25 dBm als dBm-Text
  function txText(q) {
    return (q / 4).toLocaleString(localeFor($lang), { maximumFractionDigits: 2 });
  }

  // Ping-Verlust in % als Text; -1 = nicht gepingt
  function pctText(p) {
    return p >= 0 ? p + " %" : "–";
  }

  // Zeile entspricht den gespeicherten Funkwerten?
  function isCurrentRadio(c) {
    return Math.round(c.tx * 4) === $systemStore.txPower && c.bw === $systemStore.staBandwidth && !dirtyRadio;
  }

  // Handy-Messung: Solange der Lauf läuft, ununterbrochen Testdaten über den Hotspot anfragen. Die Lampe liefert
  // sie nur in ihren Handy-Phasen (je 3 s nach dem HT40-Versuch einer Sendeleistung) und zählt mit, wie viel
  // ankommt; sonst antwortet sie leer (204) → kurz warten. Fehler (Verbindung weg) werden still übergangen: Die
  // Lampe wertet sie als Ausfall.
  async function speedLoop() {
    while (tuneBusy) {
      try {
        if ((await downloadBytes("/wifi_speedtest?n=32768", 4000)) === 0) await sleep(250);
      } catch (e) {
        await sleep(300);
      }
    }
  }

  // Bei mindestens einer Kombination auch das Handy gemessen? → Spaltengruppe „Handy (AP)“ zeigen
  $: tunePhoneCols = !!(tune && tune.combos && tune.combos.some((c) => c.apTries));

  // Fragt alle 2 s den Stand ab (höchstens 10 min) und lädt nebenher Testdaten (speedLoop, nur über den Hotspot).
  // Bricht die Verbindung zum Hotspot ab (geringe oder zu hohe Sendeleistung), wird einfach weiter gefragt — die
  // Lampe arbeitet allein weiter und zählt die Handy-Phasen ohne Daten als Ausfall.
  // Über das Heimnetz gestartet: Die Lampe trennt es während des Laufs (Minuten) und verbindet danach wieder — der
  // Ausfall ist erwartet (expectedOffline: keine Meldung „Verbindung verloren“), die Seite fragt einfach weiter.
  async function pollTune() {
    tuneBusy = true;
    const home = viaHome;
    if (home) expectedOffline.set(true);
    if (!home) speedLoop();
    const end = Date.now() + 600000;
    while (Date.now() < end) {
      await sleep(2000);
      try {
        tune = await getJson("/get_wifi_tune");
      } catch (e) {
        continue;
      }
      if (tune.status !== "running") break;
    }
    if (!tune || tune.status === "running") tuneError = true;
    tuneBusy = false;
    if (home) expectedOffline.set(false);
  }

  // Startet einen Messlauf
  async function startTune() {
    tuneError = false;
    try {
      await postJson("/trigger_wifi_tune");
    } catch (e) {
      tuneError = true;
      return;
    }
    await pollTune();
  }

  // Beim Öffnen der Seite: gespeicherte Messwerte zeigen; läuft gerade ein Lauf (Seite neu geladen, Handy war
  // getrennt), ihn weiter verfolgen
  async function resumeTune() {
    try {
      tune = await getJson("/get_wifi_tune");
      if (tune.status === "running") await pollTune();
    } catch (e) {
      // ältere Firmware oder offline: nichts anzeigen
    }
  }

  // Löscht die gesammelten Messwerte (neuer Standort, von vorn beginnen)
  async function clearTune() {
    if (!confirm($t("set.wifi.tuneClearConfirm"))) return;
    try {
      await postJson("/clear_wifi_tune");
      await sleep(300);
      tune = await getJson("/get_wifi_tune");
    } catch (e) {
      showError($t("set.wifi.tuneClearFailed"), e);
    }
  }

  // Auswahl der Funkwerte speichern (gelten ab dem nächsten Verbinden mit dem externen WLAN)
  async function saveRadio() {
    radioBusy = true;
    if (await systemStore.post(RADIO_KEYS)) messageStore.show("success", $t("set.wifi.radioSaved"));
    radioBusy = false;
  }

  // --- Update über die Weboberfläche (POST /update, siehe src/ota.cpp) ---
  // Nur das Update-Paket (lisas-lamp-update.bin aus ./build.sh all): Firmware und Oberfläche aus demselben
  // Build in einem Upload. Einzelne Teile (?target=firmware|fs) gehen nur noch per curl zum Debuggen.
  let otaFile = null;
  let otaVersion = ""; // Build-Version aus dem Paketkopf
  let otaFileError = ""; // gewählte Datei ist kein Update-Paket
  let otaProgress = -1; // -1 = kein Upload, sonst 0–100
  let otaStatus = "";   // "" | "done" | Fehlermeldung

  // Prüft den Kopf der gewählten Datei (Kennung "LLU1", Version) — siehe scripts/make_update.py
  async function handleOtaFile(event) {
    otaFile = null;
    otaVersion = "";
    otaFileError = "";
    otaStatus = "";
    const file = event.target.files[0];
    if (!file) return;
    const head = new Uint8Array(await file.slice(0, 96).arrayBuffer());
    const magic = String.fromCharCode(...head.slice(0, 4));
    if (head.length < 96 || magic !== "LLU1") {
      otaFileError = $t("set.ota.notPackage");
      return;
    }
    otaVersion = new TextDecoder().decode(head.slice(76, 96)).replace(/\0+$/, "");
    otaFile = file;
  }

  // Lädt die gewählte Datei per XMLHttpRequest hoch (fetch kennt keinen Upload-Fortschritt)
  function handleOtaUpload() {
    if (!otaFile || otaProgress >= 0) return;
    otaStatus = "";
    otaProgress = 0;
    if (isMockEnabled()) {
      // Mock: Fortschritt simulieren
      const timer = setInterval(() => {
        otaProgress = Math.min(100, otaProgress + 20);
        if (otaProgress >= 100) { clearInterval(timer); otaProgress = -1; otaStatus = "done"; }
      }, 200);
      return;
    }
    const form = new FormData();
    form.append("file", otaFile, otaFile.name);
    const xhr = new XMLHttpRequest();
    xhr.open("POST", "/update");
    for (const [k, v] of Object.entries(authHeaders())) xhr.setRequestHeader(k, v); // Token im Heimnetz
    xhr.upload.onprogress = (e) => {
      if (e.lengthComputable) otaProgress = Math.round((100 * e.loaded) / e.total);
    };
    xhr.onload = () => {
      otaProgress = -1;
      if (xhr.status === 200) {
        otaStatus = "done";
        setTimeout(() => location.reload(), 10000); // Lampe startet neu, der Hotspot kommt wieder
      } else {
        let msg = xhr.statusText || `HTTP ${xhr.status}`;
        try { msg = JSON.parse(xhr.responseText).message || msg; } catch {}
        otaStatus = msg;
      }
    };
    xhr.onerror = () => {
      otaProgress = -1;
      otaStatus = $t("api.noConn", { msg: "" });
    };
    xhr.send(form);
  }

  // Setzt das Gerät nach Rückfrage auf Werkseinstellungen zurück
  async function handleFactoryReset() {
    if (!confirm($t("set.confirm.reset"))) return;
    restarting = true;
    try {
      await postJson("/factory_reset");
      messageStore.show("success", $t("set.msg.resetDone"));
    } catch (e) {
      // Netzwerkfehler (status 0) ist erwartbar, wenn das Gerät vor der Antwort neu startet
      if (e.status === 0) {
        messageStore.show("success", $t("set.msg.resetDone"));
      } else {
        restarting = false;
        showError($t("set.err.reset"), e);
      }
    }
  }

  // --- Uhr-Abgleich: Stand aus /get_system_info (Objekt clock, siehe clock_sync.h) ---
  let clockInfo = null; // { now, ref, refAt, refGen, errMs, ntpAt, rdsAt, tsfAt, clientAt, lastSyncOk, staActive, nextSyncInMs }
  let syncBusy = false;
  let clientTimeBusy = false;
  // Knöpfe „von NTP“ (nur mit gespeichertem Heimnetz: clock.nextSyncInMs -1 = keins; solange der Stand
  // nicht geladen ist, aus) und „von RDS“ (nur mit erkanntem Modul und eingeschaltetem RDS-Zeitfallback —
  // gleicher Stand wie der RDS-Abschnitt darüber, /get_rds_clock)
  $: syncHasWifi = !!(clockInfo && clockInfo.nextSyncInMs !== -1);
  $: rdsPresent = !!(rdsStatus && rdsStatus.present);
  $: syncHasRds = rdsPresent && rdsClockEnabled;

  // Lädt den Stand der Uhr-Abgleiche; Fehler still (Verbindung kann beim Abgleich kurz wackeln)
  async function loadClockInfo() {
    try {
      const d = await getJson("/get_system_info");
      if (d.clock) clockInfo = d.clock;
    } catch (e) {
      // nächster Versuch beim nächsten Aufruf
    }
  }

  // Text „Uhrzeit von NTP (Internet), gestellt 20.11. 21:21, Abweichung ± 75 ms“: worauf sich die Uhr stützt
  // (NTP, RDS, TSF, Gerät …), seit wann und wie weit sie seitdem höchstens danebenliegt
  function syncInfoText(c, _t) {
    if (!c) return "";
    const src = clockRefText(c, $t);
    const err = clockErrText(c.errMs, $t, localeFor($lang));
    if (!c.refAt) return $t("set.clock.refNoAt", { src, err });
    return $t("set.clock.refLine", { src, at: formatAt(Math.max(0, (c.now - c.refAt) * 1000)), err });
  }

  // „Letzter Erfolg: 22.11. 14:02 · nächster Versuch in 4 h 58 min“ für die NTP-Rubrik
  function ntpStateText(c, _t) {
    const last = c.ntpAt ? formatAt(Math.max(0, (c.now - c.ntpAt) * 1000)) : $t("set.clock.ntpNever");
    let next = "";
    if (c.nextSyncInMs === 0) next = $t("set.clock.ntpNextRunning");
    else if (c.nextSyncInMs > 0) {
      const min = Math.ceil(c.nextSyncInMs / 60000);
      next = $t("set.clock.ntpNext", { in: min < 60 ? `${min} min` : `${Math.floor(min / 60)} h ${min % 60} min` });
    }
    return $t("set.clock.ntpLast", { at: last }) + (next ? ` · ${next}` : "");
  }

  // „Synchronisieren von NTP“: Heimnetz verbinden und NTP fragen; alle 2 s nachfragen (bis 75 s):
  // neuer NTP-Zeitpunkt = Erfolg, Heimnetz wieder aus ohne = Fehlschlag. Hat dabei der TSF-Fallback die Uhr
  // gestellt, sagt die Meldung das.
  let syncPhase = ""; // "ntp" | "rds" während eines Abgleichs (Beschriftung des Knopfs)
  async function handleNtpResync() {
    syncBusy = true;
    syncPhase = "ntp";
    await loadClockInfo();
    const c0 = clockInfo || {};
    const start = Date.now();
    try {
      await postJson("/trigger_ntp_sync");
      let ok = false, done = false;
      while (!done && Date.now() - start < 75000) {
        await sleep(2000);
        await loadClockInfo();
        if (!clockInfo) continue;
        if ((clockInfo.ntpAt || 0) > (c0.ntpAt || 0)) ok = done = true;
        else if (!clockInfo.staActive && Date.now() - start > 6000) done = true;
      }
      const tsfSet = clockInfo && (clockInfo.tsfAt || 0) > (c0.tsfAt || 0);
      if (ok) messageStore.show("success", $t("set.clock.syncOk"));
      else if (tsfSet) messageStore.show("success", $t("set.clock.syncTsf", { err: clockErrText(clockInfo.errMs, $t, localeFor($lang)) }));
      else messageStore.show("error", $t("set.clock.syncFailed"));
      if (tsfFallbackEnabled) loadTsfStatus(); // nach NTP: neuer Snapshot (oder TSF-Berechnung)
    } catch (e) {
      showError($t("set.err.ntp"), e);
    }
    syncPhase = "";
    syncBusy = false;
  }

  // „Synchronisieren von RDS“: RDS-Suchlauf sofort starten (POST /trigger_rds_sync); alle 3 s nachfragen
  // (bis 5 min): neuer RDS-Zeitpunkt = Erfolg, Suchlauf beendet ohne (clock.rdsNextInS ≠ 0) = kein Sender
  async function handleRdsSync() {
    syncBusy = true;
    syncPhase = "rds";
    await loadClockInfo();
    const c0 = clockInfo || {};
    const start = Date.now();
    try {
      await postJson("/trigger_rds_sync");
      let result = "running";
      while (result === "running" && Date.now() - start < 300000) {
        await sleep(3000);
        await loadClockInfo();
        if (!clockInfo) continue;
        if ((clockInfo.rdsAt || 0) > (c0.rdsAt || 0)) result = "ok";
        else if (clockInfo.rdsNextInS !== 0 && Date.now() - start > 6000) result = "failed";
      }
      if (result === "ok") messageStore.show("success", $t("set.clock.syncRds"));
      else if (result === "running") messageStore.show("info", $t("set.clock.syncRdsRunning"));
      else messageStore.show("error", $t("set.clock.syncFailedRds"));
      loadRdsStatus(true);
    } catch (e) {
      showError($t("set.err.rds"), e);
    }
    syncPhase = "";
    syncBusy = false;
  }

  // „Uhrzeit vom Gerät übernehmen“: schickt Date.now() des Browsers an die Lampe (POST /set_time) und meldet,
  // wie weit die Lampe vorher danebenlag (Sekundenauflösung aus clock.now)
  async function handleClientTime() {
    clientTimeBusy = true;
    try {
      await loadClockInfo();
      const diffS = clockInfo ? Math.round(clockInfo.now - Date.now() / 1000) : null;
      await postJson("/set_time", { unixMs: Date.now() });
      await sleep(500); // Auftrag läuft in loop() der Lampe
      await loadClockInfo();
      messageStore.show("success", diffS == null || Math.abs(diffS) < 2
        ? $t("set.clock.clientTimeOk")
        : $t(diffS > 0 ? "set.clock.clientTimeAhead" : "set.clock.clientTimeBehind", { s: Math.abs(diffS) }));
    } catch (e) {
      showError($t("set.err.clientTime"), e);
    }
    clientTimeBusy = false;
  }

  // Übersetzt einen Rohstatus der Firmware (z. B. "locked"); unbekannte Werte bleiben unverändert
  function statusText(kind, value) {
    const key = `status.${kind}.${value}`;
    const text = $t(key);
    return text === key ? value : text;
  }
</script>

<main class="container settings-container">
  {#if tuneBusy}
    <!-- Messlauf: ganze Seite gesperrt (die Lampe wechselt laufend Funkwerte und trennt das Heimnetz), Spinner mit
         Schritt; über das Heimnetz ist die Lampe währenddessen nicht erreichbar — die Seite wartet und zeigt danach
         die Ergebnisse -->
    <div class="busy-overlay" role="alertdialog" aria-busy="true" aria-live="polite">
      <div class="busy-box">
        <span class="spin busy-spin" aria-hidden="true"></span>
        <strong>{$t("set.wifi.tuneRunning", { step: tune ? tune.step : 0, total: tune ? tune.total : "…" })}</strong>
        <small>{$t(viaHome ? "set.wifi.tuneViaHomeRunning" : "set.wifi.tuneBusyHotspot")}</small>
      </div>
    </div>
  {/if}
  <header>
    <h2>{$t("set.title")}</h2>
    <button class="btn-small btn-blue" on:click={onNavigateBack}>‹ {$t("set.back")}</button>
  </header>

  <!-- Meldungen (Erfolg/Fehler) auch auf der Einstellungsseite anzeigen -->
  <MessageAlert />

  <!-- Ohne Verbindung zur Lampe sind alle Eingaben gesperrt (je Sektion ein fieldset); nur die
       Sprachauswahl liegt außerhalb und bleibt immer bedienbar -->
  <div class="acc-scroll">
  <!-- Accordion: Persönlich (Sprache, Name der Lampe, Party-Tage) -->
  <div class="acc-item" class:open={openSection === "personal"}>
    <button class="acc-head" type="button" on:click={() => toggleSection("personal")}>
      <span class="acc-icon">{openSection === "personal" ? "▾" : "▸"}</span>
      {$t("set.acc.personal")}
    </button>
    {#if openSection === "personal"}
      <div class="acc-body">
        <!-- Sprachauswahl: bewusst außerhalb des fieldsets, auch ohne Verbindung zur Lampe bedienbar -->
        <div class="group lang-group">
          <label for="langSelect">{$t("set.sys.language")}</label>
          <select id="langSelect" bind:value={$lang}>
            <option value="de">Deutsch</option>
            <option value="en">English</option>
          </select>
        </div>
        <fieldset class="plain" disabled={!$online}>
        <div class="group">
          <label for="lampName">{$t("set.personal.name")}</label>
          <input type="text" id="lampName" maxlength={$limits.lampNameMax} bind:value={personalName} on:change={savePersonal} />
        </div>

        <div class="group">
          <span class="group-title">{$t("set.personal.days")}</span>
          <small class="hint">{$t("set.personal.daysHint")}</small>
          {#each personalDays as d, i}
            <div class="party-row">
              <input type="number" min="1" max={daysInMonth(d.month)} bind:value={d.day}
                on:change={savePersonal} aria-label={$t("set.personal.day")} />
              <select bind:value={d.month} on:change={() => handleMonthChange(i)} aria-label={$t("set.personal.month")}>
                {#each monthNames as m, mi}<option value={mi + 1}>{m}</option>{/each}
              </select>
              <button type="button" class="icon-btn" title={$t("set.personal.remove")}
                aria-label={$t("set.personal.remove")} on:click={() => removePartyDay(i)}>
                <svg viewBox="0 0 24 24" width="16" height="16" aria-hidden="true"><path d="M5 5 L19 19 M19 5 L5 19" stroke="currentColor" stroke-width="3.2" stroke-linecap="round" fill="none" /></svg>
              </button>
            </div>
          {:else}
            <small class="hint">{$t("set.personal.none")}</small>
          {/each}
          <button type="button" class="btn-small btn-blue add-day" disabled={personalDays.length >= $limits.maxCelebrations}
            on:click={addPartyDay}>{$t("set.personal.add")}</button>
        </div>
        </fieldset>
        {#if viaHome && net.loginRequired}
          <!-- Abmelden: nur über das Heimnetz (über den Hotspot gibt es keine Anmeldung), nur dieses Gerät -->
          <div class="logout-row">
            <button type="button" class="btn-small" on:click={logout}>{$t("set.personal.logout")}</button>
            <small class="hint">{$t("set.personal.logoutHint")}</small>
          </div>
        {/if}
      </div>
    {/if}
  </div>

  <!-- Accordion: Wecker (Weckdauer, Klang, zeitlicher Verlauf von Helligkeit und Lautstärke, Testlauf 1 min) -->
  <div class="acc-item" class:open={openSection === "alarm"}>
    <button class="acc-head" type="button" on:click={() => toggleSection("alarm")}>
      <span class="acc-icon">{openSection === "alarm" ? "▾" : "▸"}</span>
      {$t("set.acc.alarm")}
    </button>
    {#if openSection === "alarm"}
      <div class="acc-body">
        <fieldset class="plain" disabled={!$online}>
        <div class="group">
          <!-- Weckdauer in min (Einheit steht im Standard darunter): Weckzeit = Beginn, Licht und Klang nach ihren
               Kurven, danach aus -->
          <div class="nrow">
            <label for="alarmDuration">{$t("set.alarm.duration")}<small class="std">{stdText($limits.defaults.durationMin, "min", $t)}</small></label>
            <input id="alarmDuration" type="number" min="1" max={$limits.durationMax} value={alarmDuration}
              on:change={(e) => { const v = saveIntField("alarmDuration", e, 1, $limits.durationMax, alarmDuration, $t("set.alarm.duration")); if (v !== null) alarmDuration = v; }} />
          </div>
          <!-- Szene des Weckers: Farbe, Animation und (mit Lautsprecher) Klang wie bei den Szenen -->
          <div class="scene-row" class:with-sound={speakerOn}>
            <SceneEditor set={alarmScene} name={$t("scene.nameAlarm")} withSound={speakerOn}
              on:change={(e) => saveScene("alarmScene", e.detail)} />
          </div>
          {#if speakerOn}
            <!-- Aufsteh-Ansagen an/aus; aus → keine Uhrzeit danach (Häkchen gesperrt) und keine Marker im Diagramm -->
            <label class="warnings-label getup-time">
              <input type="checkbox" bind:checked={getupEnabled}
                on:change={() => saveSpeakerField("getupEnabled", getupEnabled)} />
              {$t("set.alarm.getupEnabled")}
            </label>
            <!-- nach jeder Aufsteh-Ansage „Es ist …“ (Standard an) -->
            <label class="warnings-label getup-time" class:off={!getupEnabled}>
              <input type="checkbox" bind:checked={getupSayTime} disabled={!getupEnabled}
                on:change={() => saveSpeakerField("getupSayTime", getupSayTime)} />
              {$t("set.alarm.getupSayTime")}
            </label>
          {/if}
        </div>
        <!-- Zeitlicher Verlauf: Helligkeit und (mit Lautsprecher) Lautstärke in einem Diagramm -->
        <div class="group">
          <span class="rubric">{$t("set.curve.heading")}</span>
          <!-- mit Lautsprecher und Aufsteh-Ansagen: Marker 1–3 = Aufsteh-Ansagen (getupPct, % der Weckdauer) -->
          <LevelCurve durationMin={alarmDuration} progress={testRunProgress($testRun, "alarm")}
            lines={curveLines(alarmLightCurve, alarmCurve, "alarmLightCurve", "alarmCurve", speakerOn)}
            marks={speakerOn && getupEnabled ? { values: getupPct, color: GETUP_COLOR, label: $t("set.curve.getup") } : null}
            on:change={saveCurve} on:preview={previewCurve} on:previewEnd={previewEnd}
            on:marks={(e) => { getupPct = e.detail; saveSpeakerField("getupPct", getupPct); }} />
        </div>
        <TestRunButton mode="alarm" label={$t("set.testRun.alarm")} />
        </fieldset>
      </div>
    {/if}
  </div>

  <!-- Accordion: Schlafen (Gute-Nacht-Dauer, Klang, zeitlicher Verlauf von Helligkeit und Lautstärke, Testlauf 1 min) -->
  <div class="acc-item" class:open={openSection === "sleep"}>
    <button class="acc-head" type="button" on:click={() => toggleSection("sleep")}>
      <span class="acc-icon">{openSection === "sleep" ? "▾" : "▸"}</span>
      {$t("set.acc.sleep")}
    </button>
    {#if openSection === "sleep"}
      <div class="acc-body">
        <fieldset class="plain" disabled={!$online}>
        <div class="group">
          <!-- Gute-Nacht-Dauer in min (Einheit steht im Standard darunter) -->
          <div class="nrow">
            <label for="goodNightDuration">{$t("set.sleep.duration")}<small class="std">{stdText($limits.defaults.durationMin, "min", $t)}</small></label>
            <input id="goodNightDuration" type="number" min="1" max={$limits.durationMax} value={goodNightDuration}
              on:change={(e) => { const v = saveIntField("goodNightDuration", e, 1, $limits.durationMax, goodNightDuration, $t("set.sleep.duration")); if (v !== null) goodNightDuration = v; }} />
          </div>
          <!-- Szene von Gute Nacht: Farbe, Animation und (mit Lautsprecher) Klang wie bei den Szenen -->
          <div class="scene-row" class:with-sound={speakerOn}>
            <SceneEditor set={goodNightScene} name={$t("scene.nameSleep")} withSound={speakerOn}
              on:change={(e) => saveScene("goodNightScene", e.detail)} />
          </div>
        </div>
        <!-- Zeitlicher Verlauf: Helligkeit und (mit Lautsprecher) Lautstärke in einem Diagramm -->
        <div class="group">
          <span class="rubric">{$t("set.curve.heading")}</span>
          <LevelCurve durationMin={goodNightDuration} progress={testRunProgress($testRun, "goodnight")}
            lines={curveLines(goodNightLightCurve, goodNightCurve, "goodNightLightCurve", "goodNightCurve", speakerOn)}
            on:change={saveCurve} on:preview={previewCurve} on:previewEnd={previewEnd} />
        </div>
        <TestRunButton mode="goodnight" label={$t("set.testRun.goodNight")} />
        </fieldset>
      </div>
    {/if}
  </div>

  <!-- Accordion: WLAN -->
  <div class="acc-item" class:open={openSection === "wifi"}>
    <button class="acc-head" type="button" on:click={() => toggleSection("wifi")}>
      <span class="acc-icon">{openSection === "wifi" ? "▾" : "▸"}</span>
      {$t("set.acc.wifi")}
      {#if hasChanges}<span class="acc-badge">●</span>{/if}
    </button>
    {#if openSection === "wifi"}
      <div class="acc-body">
        <fieldset class="plain" disabled={!$online}>
        <form on:submit|preventDefault>
          <div class="group">
            <div class="rubric">{$t("set.wifi.secHotspot")}</div>
            <div class="wrow">
              <label for="internalSSID">{$t("set.wifi.ssid")}</label>
              <input type="text" id="internalSSID" value={$systemStore.internalSSID}
                on:input={(e) => handleFieldChange("internalSSID", e)} />
              <span></span>
              {#if net}<small class="net-info wrow-under">{apNetText(net, $t)}</small>{/if}

              <label for="internalPW">{$t("set.wifi.pw")}</label>
              <input autocomplete="off" type={pwFocus.internalPW ? "text" : "password"} id="internalPW" value={$systemStore.internalPW}
                on:focus={() => pwFocus.internalPW = true} on:blur={() => pwFocus.internalPW = false}
                on:input={(e) => handleFieldChange("internalPW", e)} />
              <CheckButton title={$t("set.wifi.saveHotspot")} dirty={dirtyAp} busy={apBusy}
                disabled={apBusy || !!pwProblem($systemStore.internalPW)} on:click={saveHotspot} />
              {#if pwProblem($systemStore.internalPW)}<small class="test-result bad wrow-under">{pwProblem($systemStore.internalPW)}</small>{/if}

              <!-- Laufzeit im selben Raster wie SSID/Passwort; „min“ steht in der Spalte der Haken -->
              <label for="apTimeoutMin">{$t("set.wifi.apTimeout")}<small class="std">{stdText($limits.defaults.apTimeoutMin, "min", $t)}</small></label>
              <input type="number" id="apTimeoutMin" min="0" max={$limits.apTimeoutMax} step="1" value={$systemStore.apTimeoutMin}
                on:change={(e) => saveMinutes("apTimeoutMin", 0, 1440, $t("set.wifi.apTimeout"), e)} />
              <span class="unit wunit">{$t("main.min")}</span>
            </div>
            <small class="nrow-hint">{$t("set.wifi.apTimeoutHint")}</small>
            <!-- Heimnetz mit dem Hotspot verbinden (sofort gespeichert); Hinweis: dann derselbe Kanal wie der Router -->
            <label class="warnings-label home-toggle">
              <input type="checkbox" checked={$systemStore.homeWithHotspot} on:change={saveHomeWithHotspot} />
              {$t("set.wifi.homeWithHotspot")}
            </label>
            <small class="nrow-hint">{$t("set.wifi.sameChannel", { ch: chText(net && net.sta.ch) })}</small>
            {#if $systemStore.homeWithHotspot && !$systemStore.externalSSID}
              <small class="nrow-hint">{$t("set.wifi.homeNoSsid")}</small>
            {/if}
          </div>

          <div class="group">
            <div class="rubric">{$t("set.wifi.secExt")}</div>
            {#if viaHome}<small class="nrow-hint">{$t("set.wifi.toolsHotspotOnly")}</small>{/if}
            <div class="wrow">
              <label for="externalSSID">{$t("set.wifi.ssid")}</label>
              <input type="text" id="externalSSID" value={$systemStore.externalSSID}
                on:input={(e) => handleFieldChange("externalSSID", e)} />
              <button class="icon-btn" type="button" title={$t("set.wifi.find")} aria-label={$t("set.wifi.find")}
                disabled={scanBusy || testBusy || viaHome} on:click={() => startScan(1)}>
                {#if scanBusy && scanSlot === 1}<span class="spin"></span>{:else}<svg viewBox="0 0 24 24" width="16" height="16" aria-hidden="true"><circle cx="10.5" cy="10.5" r="6" stroke="currentColor" stroke-width="2.8" fill="none" /><path d="M15 15 L20 20" stroke="currentColor" stroke-width="3.2" stroke-linecap="round" /></svg>{/if}
              </button>
              {#if net && $systemStore.externalSSID}
                <small class="net-info wrow-under">
                  {#if net.sta.ip}
                    {$t("set.wifi.netAddr")} <a href={"http://" + net.sta.ip + "/"}>{net.sta.ip}</a> · {$t("set.wifi.netCh", { ch: chText(net.sta.ch) })}
                  {/if}
                  {staNetState(net, $t)}
                </small>
              {/if}
              {#if scanSlot === 1 && !scanBusy && scanResults}
                <select class="scan-list wrow-under" on:change={(e) => pickNetwork("externalSSID", e)}>
                  <option value="">{scanResults.length ? $t("set.wifi.pick", { n: scanResults.length }) : $t("set.wifi.noneFound")}</option>
                  {#each scanResults as net}
                    <option value={net.ssid}>{net.ssid} · {signalText(net.rssi)}{net.secure ? " 🔒" : ""}</option>
                  {/each}
                </select>
              {/if}

              <label for="externalPW">{$t("set.wifi.pw")}</label>
              <input autocomplete="off" type={pwFocus.externalPW ? "text" : "password"} id="externalPW" value={$systemStore.externalPW}
                on:focus={() => pwFocus.externalPW = true} on:blur={() => pwFocus.externalPW = false}
                on:input={(e) => handleFieldChange("externalPW", e)} />
              <CheckButton title={$t("set.wifi.test")} dirty={dirty1} busy={testBusy && testSlot === 1}
                disabled={scanBusy || testBusy || viaHome || (!$systemStore.externalSSID && !dirty1) || !!pwProblem($systemStore.externalPW)}
                on:click={() => checkExternal(1)} />
              {#if pwProblem($systemStore.externalPW)}<small class="test-result bad wrow-under">{pwProblem($systemStore.externalPW)}</small>{/if}
              {#if testSlot === 1 && testResult}
                <small class="test-result wrow-under {['ok', 'okSaved', 'removed'].includes(testResult) ? 'ok' : testResult === 'running' ? '' : 'bad'}">{testError || $t("set.wifi.result." + testResult)}</small>
              {/if}
            </div>
          </div>

          <div class="group">
            <div class="rubric">{$t("set.wifi.secFb")} <span class="optional">{$t("set.wifi.optionalParen")}</span></div>
            <div class="wrow">
              <label for="externalSSID2">{$t("set.wifi.ssid")}</label>
              <input type="text" id="externalSSID2" value={$systemStore.externalSSID2} placeholder={$t("set.wifi.optional")}
                on:input={(e) => handleFieldChange("externalSSID2", e)} />
              <button class="icon-btn" type="button" title={$t("set.wifi.find")} aria-label={$t("set.wifi.find")}
                disabled={scanBusy || testBusy || viaHome} on:click={() => startScan(2)}>
                {#if scanBusy && scanSlot === 2}<span class="spin"></span>{:else}<svg viewBox="0 0 24 24" width="16" height="16" aria-hidden="true"><circle cx="10.5" cy="10.5" r="6" stroke="currentColor" stroke-width="2.8" fill="none" /><path d="M15 15 L20 20" stroke="currentColor" stroke-width="3.2" stroke-linecap="round" /></svg>{/if}
              </button>
              {#if scanSlot === 2 && !scanBusy && scanResults}
                <select class="scan-list wrow-under" on:change={(e) => pickNetwork("externalSSID2", e)}>
                  <option value="">{scanResults.length ? $t("set.wifi.pick", { n: scanResults.length }) : $t("set.wifi.noneFound")}</option>
                  {#each scanResults as net}
                    <option value={net.ssid}>{net.ssid} · {signalText(net.rssi)}{net.secure ? " 🔒" : ""}</option>
                  {/each}
                </select>
              {/if}

              <label for="externalPW2">{$t("set.wifi.pw")}</label>
              <input autocomplete="off" type={pwFocus.externalPW2 ? "text" : "password"} id="externalPW2" value={$systemStore.externalPW2} placeholder={$t("set.wifi.optional")}
                on:focus={() => pwFocus.externalPW2 = true} on:blur={() => pwFocus.externalPW2 = false}
                on:input={(e) => handleFieldChange("externalPW2", e)} />
              <CheckButton title={$t("set.wifi.test")} dirty={dirty2} busy={testBusy && testSlot === 2}
                disabled={scanBusy || testBusy || viaHome || (!$systemStore.externalSSID2 && !dirty2) || !!pwProblem($systemStore.externalPW2)}
                on:click={() => checkExternal(2)} />
              {#if pwProblem($systemStore.externalPW2)}<small class="test-result bad wrow-under">{pwProblem($systemStore.externalPW2)}</small>{/if}
              {#if testSlot === 2 && testResult}
                <small class="test-result wrow-under {['ok', 'okSaved', 'removed'].includes(testResult) ? 'ok' : testResult === 'running' ? '' : 'bad'}">{testError || $t("set.wifi.result." + testResult)}</small>
              {/if}
            </div>
          </div>

          <!-- WLAN-Optimierung: Funkwerte fürs externe WLAN wählen und speichern; Messläufe als Entscheidungshilfe
               (Tabelle summiert über alle Läufe, löschbar), Empfehlung = beste Quote, dann schnellste, dann wenigste Leistung -->
          <div class="group">
            <div class="rubric">{$t("set.wifi.tuneTitle")}</div>
            <div class="wrow radio-rows">
              <label for="txPower">{$t("set.wifi.radioTx")}</label>
              <select id="txPower" value={$systemStore.txPower}
                on:change={(e) => systemStore.updateField("txPower", Number(e.target.value))}>
                {#each $limits.txLevels as q}
                  <option value={q}>{txText(q)} dBm{q === $limits.defaults.txPower ? " (" + $t("set.wifi.radioDefault") + ")" : ""}</option>
                {/each}
              </select>
              <span></span>
              <small class="net-info wrow-under">{$t("set.wifi.radioTxHint")}</small>

              <!-- Zwei Bandbreiten: Hotspot (Handy ↔ Lampe) und Heimnetz (Lampe ↔ Router); darunter je die Strecke
                   und was tatsächlich genutzt wird -->
              <label for="apBandwidth">{$t("set.wifi.radioBwAp")}</label>
              <select id="apBandwidth" value={$systemStore.apBandwidth}
                on:change={(e) => systemStore.updateField("apBandwidth", Number(e.target.value))}>
                <option value={0}>{bwDefaultText(net && net.ap, $t)}</option>
                <option value={20}>HT20</option>
                <option value={40}>HT40</option>
              </select>
              <span></span>
              <small class="net-info wrow-under">{bwInfoText("set.wifi.radioBwApPath", net && net.ap, net && net.ap.on, $t)}</small>

              <label for="staBandwidth">{$t("set.wifi.radioBwSta")}</label>
              <select id="staBandwidth" value={$systemStore.staBandwidth}
                on:change={(e) => systemStore.updateField("staBandwidth", Number(e.target.value))}>
                <option value={0}>{bwDefaultText(net && net.sta, $t)}</option>
                <option value={20}>HT20</option>
                <option value={40}>HT40</option>
              </select>
              <CheckButton title={$t("set.wifi.radioSave")} dirty={dirtyRadio} busy={radioBusy}
                disabled={radioBusy || !dirtyRadio} on:click={saveRadio} />
              <small class="net-info wrow-under">{bwInfoText("set.wifi.radioBwStaPath", net && net.sta, net && net.sta.connected, $t)}</small>
            </div>
            <div class="acc-actions">
              <button class="btn-small btn-blue" type="button" disabled={tuneBusy || scanBusy || testBusy || !$systemStore.externalSSID}
                on:click={startTune}>
                {tuneBusy ? $t("set.wifi.tuneRunning", { step: tune ? tune.step : 0, total: tune ? tune.total : "…" }) : $t("set.wifi.tuneBtn")}
              </button>
              <button class="btn-small" type="button" disabled={tuneBusy || !tune || !tune.runs} on:click={clearTune}>
                {$t("set.wifi.tuneClear")}
              </button>
            </div>
            {#if viaHome}
              <!-- Über das Heimnetz: Lauf trennt es für Minuten, danach kommt die Lampe zurück -->
              <small class="nrow-hint">{$t(tuneBusy ? "set.wifi.tuneViaHomeRunning" : "set.wifi.tuneViaHome")}</small>
            {/if}
            <!-- Kanal, auf dem der laufende bzw. letzte Lauf misst (Router-Kanal; Hotspot teilt ihn im Lauf) -->
            {#if tune && tune.ch}
              <small class="nrow-hint">{$t(tuneBusy ? "set.wifi.tuneChRunning" : "set.wifi.tuneChLast", { ch: tune.ch })}</small>
            {/if}
            {#if tuneError}
              <small class="test-result bad">{$t("set.wifi.tuneResult.error")}</small>
            {:else if tune && tune.result === "no_network"}
              <small class="test-result bad">{$t("set.wifi.tuneResult.no_network")}</small>
            {/if}
            {#if tune && tune.combos && tune.combos.length}
              <details class="tsf-aps" open>
                <summary>{$t("set.wifi.tuneTable", { n: tune.combos.length, runs: tune.runs })}</summary>
                <div class="tsf-aps-scroll">
                  <table class="tune-table">
                    <thead>
                      <!-- Zwei Kopfzeilen: Überkategorie je Gerät (Router = Heimnetz/STA, Handy = Hotspot/AP, immer
                           HT40), darunter kurze Spaltennamen; Erklärung im title (Tooltip) -->
                      <tr>
                        <th class="num" rowspan="2">{$t("set.wifi.tuneTx")}</th>
                        <th class="tune-grp" colspan="4">{$t("set.wifi.tuneGrpSta")}</th>
                        {#if tunePhoneCols}<th class="tune-grp tune-sep" colspan="4">{$t("set.wifi.tuneGrpAp")}</th>{/if}
                      </tr>
                      <tr>
                        <th>{$t("set.wifi.tuneBw")}</th>
                        <th class="num" title={$t("set.wifi.tuneOkTitle")}>{$t("set.wifi.tuneOk")}</th>
                        <th class="num" title={$t("set.wifi.tuneLossTitle")}>{$t("set.wifi.tuneLoss")}</th>
                        <th class="num" title={$t("set.wifi.tunePingTitle")}>{$t("set.wifi.tunePing")}</th>
                        {#if tunePhoneCols}
                          <th class="num tune-sep" title={$t("set.wifi.tuneApOkTitle")}>{$t("set.wifi.tuneOk")}</th>
                          <th class="num" title={$t("set.wifi.tuneLossTitle")}>{$t("set.wifi.tuneLoss")}</th>
                          <th class="num" title={$t("set.wifi.tunePingTitle")}>{$t("set.wifi.tunePing")}</th>
                          <th class="num" title={$t("set.wifi.tuneKbpsTitle")}>{$t("set.wifi.tuneKbps")}</th>
                        {/if}
                      </tr>
                    </thead>
                    <tbody>
                      {#each tune.combos as c}
                        <!-- HT20-Zeile beginnt ein Paar (dünne Linie darüber); fett hinterlegt = Empfehlung,
                             ausgegraut = Router nie erreicht; Handy-Spalten nur in der HT40-Zeile -->
                        <tr class:tune-best={c.best} class:tune-pair={c.bw === 20} class:tune-bad={!c.ok}>
                          <td class="num">{txText(c.tx * 4)}{#if isCurrentRadio(c)}<span class="tune-saved" title={$t("set.wifi.tuneSaved")}>●</span>{/if}</td>
                          <td>{bwText(c.bw)}</td>
                          <td class="num" title={c.ok ? $t("set.wifi.tuneMsCell", { ms: c.ms }) : ""}>{c.ok}/{c.tries}</td>
                          <td class="num">{c.ok ? pctText(c.loss) : c.reason ? "#" + c.reason : "–"}</td>
                          <td class="num">{c.ok && c.ping ? c.ping + " ms" : "–"}</td>
                          {#if tunePhoneCols}
                            {#if c.apTries}
                              <td class="num tune-sep">{c.apOk}/{c.apTries}</td>
                              <td class="num">{pctText(c.apLoss)}</td>
                              <td class="num">{c.apPing ? c.apPing + " ms" : "–"}</td>
                              <td class="num">{c.apKbps}</td>
                            {:else}
                              <td class="num tune-sep tune-na">–</td><td class="num tune-na">–</td>
                              <td class="num tune-na">–</td><td class="num tune-na">–</td>
                            {/if}
                          {/if}
                        </tr>
                      {/each}
                    </tbody>
                  </table>
                </div>
                <small class="tune-legend">{$t("set.wifi.tuneLegend")}</small>
              </details>
            {/if}
            <small class="nrow-hint">{$t("set.wifi.tuneHint")}</small>
          </div>

          <small class="hint">{$t("set.wifi.hint")}</small>
        </form>
        </fieldset>
      </div>
    {/if}
  </div>

  <!-- Accordion: Synchronisation — Stand der Uhr, dann je Quelle eine Rubrik: NTP (Server, Intervalle, Knopf),
       TSF-Fallback, RDS (Schalter, Intervall, Knopf), 32-kHz-Quarz; zum Schluss „Synchronisieren vom Gerät“ -->
  <div class="acc-item" class:open={openSection === "sync"}>
    <button class="acc-head" type="button" on:click={() => toggleSection("sync")}>
      <span class="acc-icon">{openSection === "sync" ? "▾" : "▸"}</span>
      {$t("set.acc.sync")}
    </button>
    {#if openSection === "sync"}
      <div class="acc-body">
        <fieldset class="plain" disabled={!$online}>
        <!-- Stand: worauf sich die Uhr stützt, seit wann, geschätzte Abweichung -->
        <div class="group">
          <small>{syncInfoText(clockInfo, $t)}</small>
        </div>

        <!-- NTP übers Heimnetz: Server, Intervalle nach Erfolg / Fehlschlag (speichern beim Verlassen), Knopf -->
        <section class="warnings-section group">
          <div class="rubric">{$t("set.clock.ntpTitle")}</div>
          <small>{$t("set.clock.ntpHint")}</small>
          <div class="nrow nrow-text">
            <label for="ntpServer">{$t("set.clock.ntpServer")}<small class="std">{stdText($limits.defaults.ntpServer, "", $t)}</small></label>
            <input type="text" id="ntpServer" maxlength={$limits.ntpServerMax} value={$systemStore.ntpServer}
              autocapitalize="off" autocomplete="off" spellcheck="false" on:change={saveNtpServer} />
          </div>
          <small class="nrow-hint">{$t("set.clock.ntpServerHint", { n: $limits.ntpServerCount })}</small>
          <div class="nrow nrow-unit">
            <label for="syncIntervalMin">{$t("set.wifi.syncInterval")}<small class="std">{stdText($limits.defaults.syncIntervalMin, "min", $t)}</small></label>
            <input type="number" id="syncIntervalMin" min={$limits.syncMin} max={$limits.syncMax} step="1" value={$systemStore.syncIntervalMin}
              on:change={(e) => saveMinutes("syncIntervalMin", $limits.syncMin, $limits.syncMax, $t("set.wifi.syncInterval"), e)} />
            <span class="unit">{$t("main.min")}</span>

            <label for="syncRetryMin">{$t("set.wifi.syncRetry")}<small class="std">{stdText($limits.defaults.syncRetryMin, "min", $t)}</small></label>
            <input type="number" id="syncRetryMin" min={$limits.syncMin} max={$limits.syncMax} step="1" value={$systemStore.syncRetryMin}
              on:change={(e) => saveMinutes("syncRetryMin", $limits.syncMin, $limits.syncMax, $t("set.wifi.syncRetry"), e)} />
            <span class="unit">{$t("main.min")}</span>

            <!-- Wiederholungen je WLAN innerhalb eines Abgleichs (Heimnetz, dann Ersatz-WLAN) -->
            <label for="staRetries">{$t("set.clock.staRetries")}<small class="std">{stdText($limits.defaults.staRetries, "", $t)}</small></label>
            <input type="number" id="staRetries" min="0" max={$limits.staRetriesMax} step="1" value={$systemStore.staRetries}
              on:change={(e) => saveCount("staRetries", 0, $limits.staRetriesMax, $t("set.clock.staRetries"), e)} />
            <span class="unit">×</span>
          </div>
          <small class="nrow-hint">{$t("set.clock.ntpIntervalHint")}</small>
          {#if clockInfo}<small>{ntpStateText(clockInfo, $t)}</small>{/if}
          <div class="acc-actions">
            <button class="btn-small btn-blue" type="button" disabled={syncBusy || clientTimeBusy || !syncHasWifi}
              on:click={handleNtpResync}>
              {syncPhase === "ntp" ? $t("set.clock.syncRunningNtp") : $t("set.clock.syncNtp")}
            </button>
          </div>
          {#if !syncHasWifi}<small class="sync-off">{$t("set.clock.ntpOff")}</small>{/if}
        </section>

        <section class="warnings-section group">
          <label class="warnings-label">
            <input type="checkbox" bind:checked={tsfFallbackEnabled} on:change={handleTsfToggle} />
            {$t("set.clock.tsf")}
          </label>
          <small>{$t("set.clock.tsfHint")}</small>
          {#if tsfFallbackEnabled && tsfStatus}
            <!-- Alle aktuellen Werte oben zusammengefasst: gespeicherte APs und letzter Snapshot, dann Restgültigkeit ohne NTP und letzte Berechnung. Je Angabe eine Zeile „Begriff: Wert“, wie die Beschreibung
                 unter der Tabelle. -->
            <small>
              {$t("set.clock.tsfStored", { n: tsfStatus.storedAps ?? 0, ntp: tsfStatus.storedNtpAps ?? 0, drift: tsfStatus.storedDriftAps ?? 0 })}<br />
              {tsfStatus.lastSnapshotMs > 0 ? $t("set.clock.tsfSnapshotAt", { at: formatAt(tsfStatus.lastSnapshotMs) }) : $t("set.clock.tsfNoSnapshot")}<br />
              <span title={$t("set.clock.tsfFitTitle", { err: TSF_OK_ERR_S })}>{$t("set.clock.tsfFit")} <strong>{tsfReachText(tsfStatus, $t)}</strong></span>
              {#if tsfStatus.lastCalcResult && tsfStatus.lastCalcResult !== "none"}
                <br />{tsfStatus.lastCalcResult === "success"
                  ? $t("set.clock.tsfOk", { aps: tsfStatus.lastCalcAps, dev: tsfStatus.lastCalcMaxDevMs ?? tsfStatus.lastCalcDeviationMs,
                      src: tsfStatus.lastCalcGen > 0 ? $t("set.clock.tsfSrcDerived", { g: tsfStatus.lastCalcGen }) : $t("set.clock.tsfSrcNtp") })
                  : $t("set.clock.tsfFail", { reason: statusText("tsf", tsfStatus.lastCalcResult) })}
              {/if}
            </small>
            <!-- Gespeicherte Router (aus dem Flash): Kanal, Bezug (NTP oder abgeleitete Stufe), Laufzeit des Routers beim
                 Bezug (= TSF-Zählerstand), verwendeter Gang in ppm und pro Tag, letzte Gangmessungen. Kopfzeilen zweizeilig
                 (\n im Text). Eine Zeile je Router; reicht die Breite nicht, scrollt nur die Tabelle. -->
            {#if tsfStatus.aps && tsfStatus.aps.length}
              <details class="tsf-aps">
                <summary>{$t("set.clock.tsfApsTitle", { n: tsfStatus.aps.length })}</summary>
                <div class="tsf-aps-scroll">
                  <table>
                    <thead>
                      <tr>
                        <th>Router</th><th class="num">{$t("set.clock.tsfApsCh")}</th><th>{$t("set.clock.tsfApsRef")}</th>
                        <th class="num">{$t("set.clock.tsfApsUp")}</th><th class="num">{$t("set.clock.tsfApsDrift")}</th>
                        <th class="num">{$t("set.clock.tsfApsDay")}</th><th class="num">{$t("set.clock.tsfApsSd")}</th>
                      </tr>
                    </thead>
                    <tbody>
                      {#each tsfStatus.aps as ap}
                        <tr>
                          <td>{ap.id}</td>
                          <td class="num">{ap.ch || "–"}</td>
                          <td>{ap.gen > 0 ? $t("set.clock.tsfApsGen", { g: ap.gen }) : "NTP"}</td>
                          <td class="num">{ap.up !== undefined ? fmtUptime(ap.up) : "–"}</td>
                          <td class="num">{ap.drift !== undefined ? fmtPpb(ap.drift) : "–"}</td>
                          <td class="num">{ap.drift !== undefined ? fmtPerDay(ap.drift) : "–"}</td>
                          <td class="num">{ap.sd !== undefined ? fmtSd(ap.sd) : "–"}</td>
                        </tr>
                      {/each}
                    </tbody>
                  </table>
                </div>
                <!-- Nur feste Beschreibung, im Stil der übrigen Hinweise; je Begriff eine Zeile (\n im Text) -->
                <small class="tsf-hint">{$t("set.clock.tsfApsHint")}</small>
              </details>
            {/if}
          {/if}
        </section>

        <section class="warnings-section group">
          <label class="warnings-label">
            <!-- Nur aktivierbar, wenn das Modul beim Einschalten gefunden wurde (ausschalten geht immer) -->
            <input
              type="checkbox"
              bind:checked={rdsClockEnabled}
              disabled={!rdsClockEnabled && (speakerOn || !(rdsStatus && rdsStatus.present))}
              on:change={handleRdsToggle}
            />
            {$t("set.clock.rds")}
          </label>
          <small>{$t("set.clock.rdsHint")}</small>
          {#if speakerOn && !rdsClockEnabled}
            <div class="fallback-status"><span>{$t("set.clock.rdsSpeakerOn")}</span></div>
          {/if}
          {#if rdsStatus && !rdsStatus.present}
            <div class="fallback-status"><span>{$t("set.clock.rdsNone")}</span></div>
          {/if}
          {#if rdsClockEnabled && rdsStatus}
            <div class="fallback-status">
              {#if rdsStatus.status !== "off"}
                <span>{$t("set.clock.rdsChannel", { mhz: rdsStatus.channelMhz })}</span>
                <span>· {statusText("rds", rdsStatus.status)}</span>
                {#if rdsStatus.status === "locked" || rdsStatus.status === "scanning"}
                  <span>{$t("set.clock.rdsRssi", { rssi: rdsStatus.rssi })}</span>
                {/if}
                {#if rdsStatus.lastSyncMs > 0}<span>{$t("set.clock.rdsSet", { at: formatAt(rdsStatus.lastSyncMs) })}</span>{/if}
              {:else}
                <span>{$t("set.clock.rdsReady")}</span>
              {/if}
            </div>
          {/if}
          <!-- Neuer Abgleich nach einem Erfolg (nach „kein Sender“ fest nach 1 h) -->
          {#if rdsClockEnabled}
            <div class="nrow nrow-unit">
              <label for="rdsIntervalMin">{$t("set.clock.rdsInterval")}<small class="std">{stdText($limits.defaults.rdsIntervalMin, "min", $t)}</small></label>
              <input type="number" id="rdsIntervalMin" min={$limits.rdsMin} max={$limits.rdsMax} step="1" value={$systemStore.rdsIntervalMin}
                on:change={(e) => saveMinutes("rdsIntervalMin", $limits.rdsMin, $limits.rdsMax, $t("set.clock.rdsInterval"), e)} />
              <span class="unit">{$t("main.min")}</span>
            </div>
            <small class="nrow-hint">{$t("set.clock.rdsIntervalHint")}</small>
          {/if}
          <div class="acc-actions">
            <button class="btn-small btn-blue" type="button" disabled={syncBusy || clientTimeBusy || !syncHasRds}
              on:click={handleRdsSync}>
              {syncPhase === "rds" ? $t("set.clock.syncRunningRds") : $t("set.clock.syncRdsBtn")}
            </button>
          </div>
          <!-- Ohne Modul steht der Grund schon oben („Kein RDS-Modul gefunden“) -->
          {#if rdsPresent && !rdsClockEnabled}<small class="sync-off">{$t("set.clock.rdsOffDisabled")}</small>{/if}
        </section>

        <!-- 32-kHz-Quarz: hält die Uhr zwischen den Abgleichen genau (v. a. im Deep Sleep) -->
        <section class="warnings-section group">
          <label class="warnings-label">
            <!-- Nur aktivierbar, wenn die Suche einen Quarz gefunden hat (ausschalten geht immer) -->
            <input
              type="checkbox"
              bind:checked={rtcCrystalEnabled}
              disabled={!rtcCrystalEnabled && !(rtcCrystalStatus && rtcCrystalStatus.available)}
              on:change={handleRtcCrystalToggle}
            />
            {$t("set.clock.rtc")}
          </label>
          <small>{$t("set.clock.rtcHint")}</small>
          {#if rtcCrystalStatus}
            <div class="fallback-status">
              {#if rtcCrystalStatus.available}
                <span style="color: #22c55e;">{$t("set.clock.rtcFound")}</span>
                {#if rtcCrystalStatus.freqHz > 0}<span>· {rtcCrystalStatus.freqHz} Hz</span>{/if}
              {:else}
                <span>{$t(rtcCrystalEnabled ? "set.clock.rtcMissing" : "set.clock.rtcNone")}</span>
              {/if}
              <!-- Suche nur, solange er nicht Taktquelle ist (aktiv wird er bei jedem Start geprüft) -->
              {#if !(rtcCrystalStatus.enabled && rtcCrystalStatus.available)}
                <button class="btn-tiny" type="button" on:click={searchRtcCrystal} disabled={rtcSearchBusy}>
                  {$t(rtcSearchBusy ? "set.clock.rtcSearching" : "set.clock.rtcSearch")}
                </button>
              {/if}
            </div>
          {/if}
          {#if rtcCrystalChanged}
            <div class="fallback-status">
              <small style="color: #f59e0b;">{$t("set.clock.rtcRestart")}</small>
              <button class="btn-tiny" type="button" on:click={applyRtcCrystal}>{$t("set.clock.rtcApply")}</button>
            </div>
          {/if}
        </section>


        <!-- Zum Schluss: Uhrzeit des verbundenen Geräts (Browser) übernehmen -->
        <section class="warnings-section group">
          <div class="acc-actions">
            <button class="btn-small btn-blue" type="button" disabled={syncBusy || clientTimeBusy} on:click={handleClientTime}>
              {clientTimeBusy ? $t("set.clock.clientTimeRunning") : $t("set.clock.clientTime")}
            </button>
          </div>
          <small>{$t("set.clock.clientTimeHint")}</small>
        </section>
        </fieldset>
      </div>
    {/if}
  </div>

  <!-- Accordion: LEDs (Anzahl LEDs, Warnungen, Status-LED) -->
  <div class="acc-item" class:open={openSection === "leds"}>
    <button class="acc-head" type="button" on:click={() => toggleSection("leds")}>
      <span class="acc-icon">{openSection === "leds" ? "▾" : "▸"}</span>
      {$t("set.acc.leds")}
    </button>
    {#if openSection === "leds"}
      <div class="acc-body">
        <fieldset class="plain" disabled={!$online}>
        <!-- Wie die anderen Zahlenfelder: Bezeichnung links, Feld rechts; speichert beim Verlassen -->
        <div class="group">
          <div class="nrow">
            <label for="ledCount">{$t("set.sys.ledCount")}<small class="std">{stdText($limits.defaults.ledCount, "", $t)}</small></label>
            <input id="ledCount" type="number" min="1" max={$limits.maxLeds} value={ledCount}
              on:change={handleLedCountChange} />
          </div>
          <!-- Animationstempo (Atmen, Flamme): ms je Durchlauf, kleiner = schneller -->
          <div class="nrow nrow-unit">
            <label for="animationSpeed">{$t("set.led.speed")}<small class="std">{stdText($limits.defaults.animationSpeed ?? 200, "ms", $t)}</small></label>
            <input id="animationSpeed" type="number" min="10" max="65535" value={animationSpeed}
              on:change={(e) => { const v = saveIntField("animationSpeed", e, 10, 65535, animationSpeed, $t("set.led.speed")); if (v !== null) animationSpeed = v; }} />
            <span>ms</span>
          </div>
        </div>

        <section class="warnings-section group">
          <label class="warnings-label">
            <input type="checkbox" bind:checked={warningsEnabled} on:change={handleWarningsToggle} />
            {$t("set.warn.label")}
          </label>
          <small>{$t("set.warn.hint")}</small>
        </section>

        <section class="warnings-section group">
          <label class="warnings-label">
            <input type="checkbox" bind:checked={statusLedEnabled}
              on:change={() => handleDebugToggle("statusLed", statusLedEnabled)} />
            {$t("set.debug.statusLed")}
          </label>
          <small>{$t("set.debug.statusLedHint")}</small>
        </section>
        </fieldset>
      </div>
    {/if}
  </div>

  <!-- Accordion: Töne (Lautsprecher an/aus, Lautstärke, 4/8 Ω, Belastbarkeit) -->
  <div class="acc-item" class:open={openSection === "sounds"}>
    <button class="acc-head" type="button" on:click={() => toggleSection("sounds")}>
      <span class="acc-icon">{openSection === "sounds" ? "▾" : "▸"}</span>
      {$t("set.acc.sounds")}
    </button>
    {#if openSection === "sounds"}
      <div class="acc-body">
        <fieldset class="plain" disabled={!$online}>
        <section class="warnings-section group">
          <label class="warnings-label">
            <!-- Einschalten nur bei ausgeschaltetem RDS (gleiche Pins); ausschalten geht immer -->
            <input type="checkbox" bind:checked={speakerOn}
              disabled={!speakerOn && rdsClockEnabled}
              on:change={handleSpeakerToggle} />
            {$t("set.sound.speaker")}
          </label>
          <small>{$t("set.sound.speakerHint")}</small>
          {#if rdsClockEnabled && !speakerOn}
            <div class="fallback-status"><span>{$t("set.sound.rdsOn")}</span></div>
          {/if}
        </section>

        <div class="group">
          <!-- Lautstärke der Szenen-Klänge, 8 Stufen; gespeichert beim Loslassen -->
          <div class="nrow nrow-text">
            <label for="volume">{$t("set.sound.volume")}<small class="std">{stdText($limits.defaults.volume + 1, "", $t)}</small></label>
            <span class="sound-level">{volume + 1} / {SPEAKER_WATTS.length}</span>
          </div>
          <!-- blaue Linie von links bis zum Regler -->
          <input id="volume" class="sound-range" type="range" min="0" max={SPEAKER_WATTS.length - 1} step="1"
            style="--fill-from: 0%; --fill-to: {pct(volume, SPEAKER_WATTS.length - 1)}%"
            bind:value={volume} on:change={() => saveSpeakerField("volume", volume)} />

          <!-- Ansagen gegenüber dem Klang (Szene, Wecker- und Gute-Nacht-Kurve): −12 … +12 dB, Mitte = gleich laut;
               blaue Linie von der Mitte bis zum Regler -->
          <div class="nrow nrow-text">
            <label for="voiceBoost">{$t("set.sound.voiceBoost")}<small class="std">{stdText(voiceDb($limits.defaults.voiceBoost ?? 6), "", $t)}</small></label>
            <span class="sound-level">{voiceDb(voiceBoost)}</span>
          </div>
          <input id="voiceBoost" class="sound-range" type="range" min="0" max={VOICE_BOOST_MAX} step="1"
            style="--fill-from: {Math.min(50, pct(voiceBoost, VOICE_BOOST_MAX))}%; --fill-to: {Math.max(50, pct(voiceBoost, VOICE_BOOST_MAX))}%"
            bind:value={voiceBoost} on:change={() => saveSpeakerField("voiceBoost", voiceBoost)} />
          <small class="nrow-hint">{$t("set.sound.voiceBoostHint")}</small>
        </div>

        <div class="group">

          <!-- Lautsprecher: Widerstand und Belastbarkeit ergeben die Obergrenze der Lautstärke -->
          <div class="nrow">
            <label for="speakerOhm">{$t("set.sound.ohm")}<small class="std">{stdText($limits.defaults.speaker4Ohm ? "4 Ω" : "8 Ω", "", $t)}</small></label>
            <select id="speakerOhm" value={speaker4Ohm ? 4 : 8}
              on:change={(e) => { speaker4Ohm = e.target.value === "4"; saveSpeakerField("speaker4Ohm", speaker4Ohm); }}>
              <option value={8}>8 Ω</option>
              <option value={4}>4 Ω</option>
            </select>
          </div>
          <div class="nrow">
            <label for="speakerPower">{$t("set.sound.power")}<small class="std">{stdText(wattText($limits.defaults.speakerPower, $lang), "", $t)}</small></label>
            <select id="speakerPower" value={speakerPower}
              on:change={(e) => { speakerPower = Number(e.target.value); saveSpeakerField("speakerPower", speakerPower); }}>
              {#each SPEAKER_WATTS as _, i}<option value={i}>{wattText(i, $lang)}</option>{/each}
            </select>
          </div>
          <small class="nrow-hint">{$t("set.sound.powerHint")}</small>
        </div>

        <!-- Klänge probehören und Ansagen: nur bei eingeschaltetem Lautsprecher (P4.3) -->
        {#if speakerOn}
          <SoundPreview />
          <SpeechAnnouncements />
        {/if}
        </fieldset>
      </div>
    {/if}
  </div>

  <!-- Accordion: System (Deep Sleep, Ereignisprotokoll, serielle Logs, Werksreset) -->
  <div class="acc-item" class:open={openSection === "system"}>
    <button class="acc-head" type="button" on:click={() => toggleSection("system")}>
      <span class="acc-icon">{openSection === "system" ? "▾" : "▸"}</span>
      {$t("set.acc.system")}
    </button>
    {#if openSection === "system"}
      <div class="acc-body">
        <fieldset class="plain" disabled={!$online}>
        <section class="warnings-section group">
          <label class="warnings-label">
            <input type="checkbox" bind:checked={deepSleepEnabled} on:change={handleDeepSleepToggle} />
            {$t("set.clock.deepSleep")}
          </label>
          <small>{$t("set.clock.deepSleepHint")}</small>
        </section>

        <section class="warnings-section group">
          <label class="warnings-label">
            <input type="checkbox" bind:checked={eventLogEnabled}
              on:change={() => handleDebugToggle("eventLog", eventLogEnabled)} />
            {$t("set.debug.eventLog")}
          </label>
          <small>{$t("set.debug.eventLogHint")}</small>
        </section>

        <section class="warnings-section group">
          <label class="warnings-label">
            <input type="checkbox" bind:checked={serialLogEnabled}
              on:change={() => handleDebugToggle("serialLog", serialLogEnabled)} />
            {$t("set.debug.serialLog")}
          </label>
          <small>{$t("set.debug.serialLogHint")}</small>
          <label for="logOutput" class="sub-label">{$t("set.debug.output")}</label>
          <select id="logOutput" disabled={!serialLogEnabled} value={logToUsb ? "usb" : "uart"}
            on:change={(e) => { logToUsb = e.target.value === "usb"; handleDebugToggle("logUsb", logToUsb); }}>
            <option value="uart">{$t("set.debug.uart")}</option>
            <option value="usb">{$t("set.debug.usb")}</option>
          </select>
          <small>{$t("set.debug.outputHint")}</small>
        </section>

        <section class="warnings-section group">
          <span class="sub-label">{$t("set.ota.title")}</span>
          <input type="file" accept=".bin" disabled={otaProgress >= 0} on:change={handleOtaFile} />
          {#if otaVersion}
            <small>{$t("set.ota.version", { v: otaVersion })}</small>
          {:else if otaFileError}
            <small class="test-result bad">{otaFileError}</small>
          {/if}
          <button class="btn-small" type="button" disabled={!otaFile || otaProgress >= 0 || !$online}
            on:click={handleOtaUpload}>
            {otaProgress >= 0 ? $t("set.ota.progress", { p: otaProgress }) : $t("set.ota.start")}
          </button>
          {#if otaStatus === "done"}
            <small class="test-result ok">{$t("set.ota.done")}</small>
          {:else if otaStatus}
            <small class="test-result bad">{$t("set.ota.failed", { msg: otaStatus })}</small>
          {/if}
          <small>{$t("set.ota.hint")}</small>
        </section>

        <div class="acc-actions group">
          <button class="btn-small btn-danger" type="button" disabled={restarting} on:click={handleFactoryReset}>
            {restarting ? $t("set.sys.resetting") : $t("set.sys.factory")}
          </button>
        </div>
        </fieldset>
      </div>
    {/if}
  </div>

  <!-- Accordion: Systemmonitor -->
  <div class="acc-item" class:open={openSection === "sysmon"}>
    <button class="acc-head" type="button" on:click={() => toggleSection("sysmon")}>
      <span class="acc-icon">{openSection === "sysmon" ? "▾" : "▸"}</span>
      {$t("set.acc.sysmon")}
    </button>
    {#if openSection === "sysmon"}
      <div class="acc-body">
        <SystemMonitor />
      </div>
    {/if}
  </div>

  <!-- Accordion: Event Log -->
  <div class="acc-item" class:open={openSection === "log"}>
    <button class="acc-head" type="button" on:click={() => toggleSection("log")}>
      <span class="acc-icon">{openSection === "log" ? "▾" : "▸"}</span>
      {$t("set.acc.log")}
    </button>
    {#if openSection === "log"}
      <div class="acc-body">
        <fieldset class="plain" disabled={!$online}>
        <EventLog />
        </fieldset>
      </div>
    {/if}
  </div>

  </div> <!-- /acc-scroll -->
</main>

<style>
  .settings-container {
    padding-bottom: 2rem;
  }

  /* Kopfzeile: Titel links, Zurück-Knopf rechts, beide mittig auf einer Linie; Abstand nach oben, damit der
     Knopf nicht am Bildschirmrand klebt */
  header {
    display: flex;
    justify-content: space-between;
    align-items: center;
    gap: 0.75rem;
    padding-top: 1rem;
    margin-bottom: 1rem;
  }

  header h2 {
    margin: 0;
    font-size: 1.6rem;
    line-height: 1.2;
    min-width: 0;
  }

  header button {
    flex-shrink: 0;
    margin: 0;
  }

  /* Header, Footer und alle Accordion-Köpfe fest;
     nur der Inhalt der offenen Section scrollt. */
  .acc-scroll {
    display: flex;
    flex-direction: column;
  }

  .acc-item {
    flex: none;
  }

  .acc-item.open {
    flex: 0 1 auto;
    min-height: 0;
    display: flex;
    flex-direction: column;
  }

  .acc-item.open > .acc-head {
    flex: none;
  }

  .acc-item.open > .acc-body {
    flex: 0 1 auto;
    min-height: 0;
    padding-right: 0.25rem; /* Platz für Fokus-Rahmen */
  }



  form {
    margin-bottom: 0;
  }

  /* Gliederung: Gruppen durch Linien getrennt (Breite = Textbreite) */
  .group {
    margin: 0 !important;
    padding: 0.75rem 0;
  }

  .group + .group {
    border-top: 1px solid var(--pico-muted-border-color, #ddd);
  }

  .optional {
    font-size: 0.75rem;
    font-weight: normal;
    color: var(--pico-muted-color, #888);
  }

  .group > label {
    margin-top: 0.75rem;
    margin-bottom: 0.35rem;
    display: block;
  }

  .group > label:first-child {
    margin-top: 0;
  }

  .tune-best td {
    font-weight: 600;
  }

  /* Messwerte-Tabelle: Überkategorie (Router / Handy) über ihren Spalten, Trennlinie vor den Handy-Spalten,
     dünne Linie vor jedem Paar (HT20/HT40 einer Sendeleistung) */
  .tsf-aps th.tune-grp {
    text-align: center;
    color: var(--pico-color);
    border-bottom: 1px solid var(--pico-muted-border-color);
  }

  .tsf-aps .tune-sep {
    border-left: 1px solid var(--pico-muted-border-color);
  }

  .tune-table tr.tune-pair td {
    border-top: 1px solid var(--pico-muted-border-color);
  }

  /* Empfehlung: kräftig fett, blau hinterlegt, Balken links */
  .tsf-aps .tune-table tr.tune-best td {
    font-weight: 700;
    font-size: 0.75rem;
    color: var(--pico-primary);
    background: color-mix(in srgb, var(--pico-primary) 14%, transparent);
  }

  .tsf-aps .tune-table tr.tune-best td:first-child {
    box-shadow: inset 3px 0 0 var(--pico-primary);
    padding-left: 0.35rem;
  }

  /* Router nie erreicht bzw. nichts gemessen: blasser */
  .tune-table tr.tune-bad td,
  .tune-table td.tune-na {
    opacity: 0.55;
  }

  /* Punkt hinter der Sendeleistung = gespeicherte Funkwerte */
  .tune-saved {
    margin-left: 0.15rem;
    font-size: 0.55rem;
    vertical-align: 0.1rem;
    color: var(--pico-primary);
  }

  .tune-legend {
    display: block;
    margin-top: 0.3rem;
    font-size: 0.7rem;
  }

  .warnings-section {
    margin-bottom: 0.5rem;
  }

  .warnings-label {
    display: flex;
    align-items: center;
    gap: 0.5rem;
    font-weight: 500;
    cursor: pointer;
  }

  .warnings-section small {
    display: block;
    margin-top: 0.25rem;
    font-size: 0.75rem;
    color: var(--secondary-text-color, #888);
  }

  .fallback-status {
    display: flex;
    align-items: center;
    flex-wrap: wrap;
    gap: 0.25rem 0.5rem;
    margin-top: 0.35rem;
    font-size: 0.75rem;
    color: var(--secondary-text-color, #888);
  }

  .btn-tiny {
    background: none;
    border: 1px solid currentColor;
    border-radius: 4px;
    cursor: pointer;
    font-size: 0.7rem;
    padding: 1px 6px;
    color: inherit;
    line-height: 1.4;
  }

  .btn-tiny:hover {
    opacity: 0.7;
  }

  :global(.btn-danger) {
    background-color: #dc2626 !important;
    border-color: #dc2626 !important;
    color: white !important;
  }

  :global(.btn-danger:hover) {
    background-color: #b91c1c !important;
    border-color: #b91c1c !important;
  }

  :global(.btn-danger:disabled) {
    background-color: #fca5a5 !important;
    border-color: #fca5a5 !important;
    cursor: not-allowed !important;
  }

  /* Accordion */
  .acc-item {
    border-bottom: 1px solid var(--pico-muted-border-color, #333);
  }

  .acc-head {
    width: 100%;
    background: none;
    border: none;
    padding: 0.65rem 0;
    text-align: left;
    cursor: pointer;
    font-size: 1.15rem;
    font-weight: 600;
    color: inherit;
    display: flex;
    align-items: center;
    gap: 0.4rem;
  }

  /* Kein Pico-Knopfstil am Rubrik-Kopf: kein grauer Hintergrund, kein Rand bei Hover/Fokus/Klick */
  .acc-head:is(:hover, :focus, :active) {
    background: none;
    border: none;
    box-shadow: none;
    color: inherit;
  }

  .acc-head:hover {
    opacity: 0.8;
  }

  /* Offene Rubrik: nur der Titel in der Primärfarbe (wechselt im Dark Mode selbst auf helleres Blau) */
  .acc-item.open > .acc-head,
  .acc-item.open > .acc-head:is(:hover, :focus, :active) {
    color: var(--pico-primary, #0172ad);
  }

  .acc-icon {
    font-size: 1.15rem;
    width: 1.3rem;
    flex-shrink: 0;
  }

  .acc-badge {
    margin-left: auto;
    color: #f59e0b;
    font-size: 0.7rem;
  }

  /* Wenig Einzug links: mehr Platz für Tabellen und Eingaben auf dem Handy */
  .acc-body {
    padding: 0.25rem 0 0.75rem 0.4rem;
  }

  .acc-actions {
    margin-top: 0.75rem;
    display: flex;
    gap: 0.5rem;
    flex-wrap: wrap;
  }


  /* Hinweistexte: überall wie unter den Schaltern (TSF, RDS, …) — klein, grau */
  .hint,
  .nrow-hint {
    display: block;
    margin-top: 0.25rem;
    font-size: 0.75rem;
    color: var(--secondary-text-color, #888);
  }
  /* Sprachauswahl steht außerhalb des fieldsets → Trennlinie nach unten statt über .group + .group */
  /* Eingabefeld mit quadratischem Icon-Knopf dahinter (Finden / Testen) */
  /* WLAN-Zeilen: Bezeichnung | Feld | Knopf (Finden/Testen) — alle Zeilen im selben Raster */
  .wrow {
    display: grid;
    grid-template-columns: 4.5rem minmax(0, 1fr) 2rem;
    gap: 0.5rem;
    align-items: center;
  }

  .wrow > label {
    margin: 0;
  }

  .wrow input,
  .wrow select {
    margin: 0;
  }

  /* Funkwerte: längere Bezeichnungen („Bandbreite Hotspot“) → breitere Bezeichnungsspalte, Umbruch nur an Leerzeichen */
  .wrow.radio-rows {
    grid-template-columns: 6.5rem minmax(0, 1fr) 2rem;
  }

  /* Hinweise und Netzauswahl unter Feld + Knopf (nicht unter der Bezeichnung) */
  .wrow-under {
    grid-column: 2 / -1;
    margin-top: -0.25rem !important;
  }

  .home-toggle {
    margin-top: 0.75rem;
  }

  /* Kanal und Adresse unter Hotspot-Name bzw. Heimnetz-SSID */
  .net-info {
    font-size: 0.75rem;
    color: var(--pico-muted-color, #888);
  }

  /* Rubrik innerhalb einer Sektion (Hotspot, Externes WLAN, …) */
  /* Minutenfelder: Bezeichnung links, schmales Zahlenfeld rechts */
  .nrow {
    display: grid;
    grid-template-columns: minmax(0, 1fr) 5.5rem;
    gap: 0.5rem;
    align-items: center;
    margin-top: 0.5rem;
  }

  /* Standardwert unter der Bezeichnung eines Felds („Standard: 300 min“) */
  .std {
    display: block;
    font-size: 0.72rem;
    font-weight: normal;
    color: var(--secondary-text-color, #888);
  }

  /* Textzeile: Bezeichnung | breites Feld (NTP-Server) */
  .nrow.nrow-text {
    grid-template-columns: auto minmax(0, 1fr);
  }
  /* Checkboxen „Aufstehen ansagen“ und „Uhrzeit nach Aufstehen“ mit Abstand zur Zeile darüber; gesperrt blass */
  .getup-time {
    margin-top: 0.5rem;
  }
  .getup-time.off {
    opacity: 0.5;
  }
  /* Szene von Wecker / Schlafen: dieselben Auswahllisten wie eine Szenen-Zeile auf der Startseite, eine Zeile */
  .scene-row {
    display: grid;
    grid-template-columns: minmax(0, 1fr) minmax(0, 1fr);
    align-items: center;
    gap: var(--row-gap, 0.4rem);
    margin-top: 0.5rem;
  }
  .scene-row.with-sound {
    grid-template-columns: minmax(0, 1.3fr) minmax(0, 1fr) minmax(0, 1fr); /* Farbe etwas breiter: längste Namen */
  }
  /* Auswahl mit längeren Namen (Klang): breiteres Feld */
  .nrow.nrow-wide {
    grid-template-columns: minmax(0, 1fr) 10rem;
  }

  /* Töne: Stufe rechtsbündig neben „Lautstärke“, Regler über die ganze Breite darunter */
  .sound-level {
    justify-self: end;
    font-variant-numeric: tabular-nums;
  }
  .sound-range {
    width: 100%;
    margin: 0.25rem 0 0;
  }
  /* Spur mit blauer Linie zwischen --fill-from und --fill-to (Szenen: 0 bis Regler, Ansagen: Mitte bis Regler) */
  .sound-range::-webkit-slider-runnable-track {
    background: linear-gradient(to right,
      var(--pico-range-border-color, var(--pico-muted-border-color)) var(--fill-from),
      var(--pico-primary) var(--fill-from), var(--pico-primary) var(--fill-to),
      var(--pico-range-border-color, var(--pico-muted-border-color)) var(--fill-to));
  }
  .sound-range::-moz-range-track {
    background: linear-gradient(to right,
      var(--pico-range-border-color, var(--pico-muted-border-color)) var(--fill-from),
      var(--pico-primary) var(--fill-from), var(--pico-primary) var(--fill-to),
      var(--pico-range-border-color, var(--pico-muted-border-color)) var(--fill-to));
  }

  /* Minutenzeile: Bezeichnung | Feld | Einheit (wie die Dauer auf der Startseite) */
  .nrow.nrow-unit {
    grid-template-columns: minmax(0, 1fr) 5.5rem auto;
  }

  .nrow > label,
  .nrow input {
    margin: 0;
  }

  .rubric {
    font-weight: 600;
    margin-bottom: 0.5rem;
  }

  .scan-list {
    margin: 0;
  }

  .test-result {
    display: block;
    margin-top: 0.3rem;
    font-size: 0.75rem;
    color: var(--pico-muted-color, #888);
  }

  .test-result.ok {
    color: #22c55e;
  }

  .test-result.bad {
    color: #ef4444;
  }

  /* Drehender Kreis im Knopf, solange gesucht/getestet wird */
  .spin {
    width: 14px;
    height: 14px;
    border: 2px solid currentColor;
    border-right-color: transparent;
    border-radius: 50%;
    animation: spin 0.8s linear infinite;
  }

  @keyframes spin {
    to {
      transform: rotate(360deg);
    }
  }

  .logout-row {
    display: flex;
    flex-direction: column;
    align-items: flex-start;
    gap: 0.25rem;
    margin-top: var(--pico-spacing);
  }

  /* Seitensperre während des Messlaufs: deckt alles ab und fängt jeden Klick */
  .busy-overlay {
    position: fixed;
    inset: 0;
    z-index: 1000;
    display: flex;
    align-items: center;
    justify-content: center;
    padding: 16px;
    background: rgba(0, 0, 0, 0.45);
  }
  .busy-box {
    display: flex;
    flex-direction: column;
    align-items: center;
    gap: 0.6rem;
    max-width: 22rem;
    padding: 1.25rem 1.5rem;
    border-radius: var(--pico-border-radius, 0.25rem);
    background: var(--pico-background-color, #fff);
    text-align: center;
  }
  .busy-spin {
    width: 36px;
    height: 36px;
    border-width: 4px;
    color: var(--pico-primary-background, #0172ad);
  }

  .lang-group {
    border-bottom: 1px solid var(--pico-muted-border-color, #ddd);
  }

  .group-title {
    display: block;
    font-weight: 500;
  }

  /* Party-Tag: Tag | Monat | Löschen in einer Zeile */
  .party-row {
    display: grid;
    grid-template-columns: 4.5rem minmax(0, 1fr) 2rem;
    gap: 0.5rem;
    align-items: center;
    margin-top: 0.5rem;
  }

  .party-row input,
  .party-row select {
    margin: 0;
    height: var(--control-h, 2.4rem);
  }

  .add-day {
    margin-top: 0.6rem;
  }

  /* Laufzeit im WLAN-Raster: schmal wie die anderen Zahlenfelder (5.5rem), rechts bündig mit SSID/Passwort */
  .wrow #apTimeoutMin {
    justify-self: end;
    width: 5.5rem;
  }

  /* „min“ in der Knopf-Spalte des WLAN-Rasters: mittig */
  .wunit {
    text-align: center;
    color: var(--pico-muted-color);
  }

  /* Gangverlauf je AP: kleine, aufklappbare Tabelle im Stil der Hinweistexte */
  .tsf-aps {
    margin-top: 0.35rem;
    font-size: 0.75rem;
    color: var(--secondary-text-color, #888);
  }

  .tsf-aps summary {
    cursor: pointer;
  }

  /* Grund für einen ausgegrauten Abgleich-Knopf */
  .sync-off {
    color: #f59e0b;
  }

  /* Eine Zeile je AP: nichts umbrechen; ist das Display zu schmal, scrollt nur die Tabelle seitlich */
  .tsf-aps-scroll {
    overflow-x: auto;
  }

  .tsf-aps table {
    width: 100%;
    margin: 0.35rem 0 0;
    font-size: 0.7rem;
  }

  .tsf-aps th,
  .tsf-aps td {
    padding: 0.15rem 0.2rem;
    color: inherit;
    background: none;
    white-space: nowrap;
    font-variant-numeric: tabular-nums;
  }

  /* Beschreibung unter der Router-Tabelle: Hinweistext, je Begriff eine Zeile */
  .tsf-hint {
    white-space: pre-line;
  }

  /* Spaltenköpfe dürfen umbrechen (Zeilenumbruch \n im Text), damit die Spalten schmal bleiben */
  .tsf-aps th {
    white-space: pre-line;
    vertical-align: bottom;
  }

  .tsf-aps th:first-child,
  .tsf-aps td:first-child {
    padding-left: 0;
  }

  .tsf-aps .num {
    text-align: right;
  }



  /* Einheit „min“ hinter Minutenfeldern */
  .nrow .unit {
    color: var(--pico-muted-color);
  }

  .sub-label {
    display: block;
    margin: 0.6rem 0 0.35rem;
    font-size: 0.85rem;
  }

</style>