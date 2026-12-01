// Store für die Lampen-Konfiguration (Szenen, Alarme, Dauer) inkl. Laden/Speichern über lib/api.js.
// Speichern: Teil-Updates nur der geänderten Felder, nacheinander gesendet (siehe post()).
import { get, writable } from "svelte/store";
import { getJson, postJson } from "../lib/api.js";
import { messageStore } from "./messageStore.js";
import { t } from "../lib/i18n.js";
import { limits, applyLimits } from "./limitsStore.js";

// Startwert bis zur ersten Antwort der Lampe; danach gilt limits.maxAlarms (limitsStore.js)
const DEFAULT_MAX_ALARMS = 16;

// Freier Wecker-Platz: weder wöchentlich (day > 0) noch einmalig (once)
const EMPTY_ALARM = { day: 0, hour: 0, minute: 0, active: false, once: false };

// Neues Set beim Hinzufügen: Neutralweiß, statisch, ohne Klang
const NEW_SET = { colorMode: 1, animationMode: 0, sound: 0, color: { r: 255, g: 255, b: 255 } };

// Startwerte bis die Konfiguration vom Gerät geladen ist (entsprechen den Firmware-Standardwerten)
const defaultConfig = {
  sets: [
    { colorMode: 1, animationMode: 0, sound: 0, color: { r: 255, g: 255, b: 255 } },
    { colorMode: 2, animationMode: 1, sound: 0, color: { r: 255, g: 255, b: 255 } },
    { colorMode: 4, animationMode: 2, sound: 0, color: { r: 255, g: 255, b: 255 } },
  ],
  activeSet: 1,
  alarms: Array(DEFAULT_MAX_ALARMS)
    .fill(null)
    .map(() => ({
      ...EMPTY_ALARM,
    })),
  goodNightDuration: 30,
  alarmDuration: 30,
  goodNightSound: 0, // Klang für Gute Nacht / Wecker (0 = keiner), nur bei Lautsprecher an wählbar
  alarmAnnounceMin: 0, // Wecker: „Aufstehen“ + Uhrzeit ansagen nach so vielen Minuten (0 = aus)
  melody: "", // eigenes Stück als Notentext (Klang „Eigenes Stück“)
  alarmSound: 0,
  animationSpeed: 200,
};

function createConfigStore() {
  const configStoreData = writable(defaultConfig);
  const { subscribe, set, update } = configStoreData;
  let originalConfig = JSON.parse(JSON.stringify(defaultConfig));

  // --- Speichern ohne Rennen ---
  // Jede Änderung schickt nur die geänderten Felder (Teil-Update, die Lampe behält den Rest). Die POSTs laufen
  // nacheinander (sendChain), damit sie in der richtigen Reihenfolge ankommen. Neu geladen wird erst, wenn
  // nichts mehr unterwegs ist und kurz Ruhe war (RELOAD_DELAY_MS): Die Lampe übernimmt Aufträge in loop(),
  // ein sofortiges GET könnte noch den alten Stand liefern und die Eingabe „zurückspringen“ lassen.
  // editGen zählt lokale Änderungen: Ein Laden, während dessen sich etwas geändert hat, wird verworfen.
  const RELOAD_DELAY_MS = 300;
  let sendChain = Promise.resolve();
  let pendingPosts = 0;
  let editGen = 0;
  let reloadTimer = null;

  // Lädt neu, sobald keine POSTs mehr laufen (nach kurzer Ruhe)
  function scheduleReload(store) {
    clearTimeout(reloadTimer);
    reloadTimer = setTimeout(() => {
      if (pendingPosts === 0) store.load();
    }, RELOAD_DELAY_MS);
  }

  const store = {
    subscribe,

    // Lädt die Konfiguration vom Gerät. Wurde währenddessen lokal etwas geändert oder läuft noch ein POST,
    // wird das Ergebnis verworfen (der Ladevorgang nach dem letzten POST bringt den richtigen Stand).
    async load() {
      const gen = editGen;
      try {
        const { limits: deviceLimits, ...config } = await getJson("/get_config");
        applyLimits(deviceLimits);
        if (gen !== editGen || pendingPosts > 0) return;
        originalConfig = JSON.parse(JSON.stringify(config));
        set(config);
      } catch (error) {
        messageStore.show("error", get(t)("config.loadFailed", { msg: error.message }));
      }
    },

    // Sendet die Felder `keys` des aktuellen Stands als Teil-Update (nie brightnessMode – der Drehknopf ist
    // Master). Die Werte werden sofort festgehalten, gesendet wird der Reihe nach.
    post(keys) {
      const current = get(configStoreData);
      const payload = {};
      for (const key of keys) payload[key] = current[key];
      editGen++;
      pendingPosts++;
      sendChain = sendChain.then(async () => {
        try {
          await postJson("/set_config", payload);
        } catch (error) {
          messageStore.show("error", get(t)("config.saveFailed", { msg: error.message }));
        } finally {
          pendingPosts--;
          // Auch nach einem Fehler neu laden, damit die UI den Gerätezustand zeigt
          if (pendingPosts === 0) scheduleReload(store);
        }
      });
      return sendChain;
    },

    // Übernimmt nur das aktive Set vom Gerät (z. B. nach Wechsel per Drehknopf), ohne andere Felder
    // anzufassen — so wird nichts überschrieben, was gerade bearbeitet wird. Während gespeichert wird oder
    // sich lokal etwas ändert, wird das Ergebnis verworfen.
    async syncActiveSet() {
      if (pendingPosts > 0) return;
      const gen = editGen;
      try {
        const remote = await getJson("/get_config", { background: true });
        if (gen !== editGen || pendingPosts > 0) return;
        update((config) =>
          remote.activeSet !== undefined && remote.activeSet !== config.activeSet
            ? { ...config, activeSet: remote.activeSet }
            : config
        );
      } catch {}
    },

    // Übernimmt die aktive Szene aus einer Push-Nachricht der Lampe (lib/events.js); während eigene POSTs
    // laufen, wird sie ignoriert (das Neuladen danach bringt den richtigen Stand)
    applyRemoteActiveSet(activeSet) {
      if (pendingPosts > 0 || typeof activeSet !== "number") return;
      update((config) => (activeSet !== config.activeSet ? { ...config, activeSet } : config));
    },

    // Macht Set i zum aktiven Set
    setActiveSet(i) {
      update((config) => ({ ...config, activeSet: i }));
      this.post(["activeSet"]);
    },

    // Ändert Felder von Set i (z. B. { colorMode: 3 } oder { color: {r,g,b} })
    updateSet(i, patch) {
      update((config) => {
        const sets = config.sets.map((s, idx) => (idx === i ? { ...s, ...patch } : s));
        return { ...config, sets };
      });
      this.post(["sets"]);
    },

    // Hängt ein neues Set an (höchstens limits.maxSets)
    addSet() {
      update((config) => {
        if (config.sets.length >= get(limits).maxSets) return config;
        return { ...config, sets: [...config.sets, { ...NEW_SET, color: { ...NEW_SET.color } }] };
      });
      this.post(["sets"]);
    },

    // Löscht Set i (mindestens eines bleibt); das aktive Set rückt bei Bedarf nach
    removeSet(i) {
      update((config) => {
        if (config.sets.length <= 1) return config;
        const sets = config.sets.filter((_, idx) => idx !== i);
        let activeSet = config.activeSet;
        if (i < activeSet || activeSet >= sets.length) activeSet = Math.max(0, activeSet - 1);
        return { ...config, sets, activeSet };
      });
      this.post(["sets", "activeSet"]);
    },

    setAnimationSpeed(speed) {
      update((config) => ({
        ...config,
        animationSpeed: speed,
      }));
      this.post(["animationSpeed"]);
    },

    // type: "goodNightDuration", "alarmDuration", "goodNightSound", "alarmSound" oder "alarmAnnounceMin"
    updateDuration(type, value) {
      update((config) => ({
        ...config,
        [type]: value,
      }));
      this.post([type]);
    },

    // Eigenes Stück (Notentext); die Lampe prüft ihn und lehnt Fehler mit Zeichenposition ab
    updateMelody(text) {
      update((config) => ({ ...config, melody: text }));
      return this.post(["melody"]);
    },

    // Neuer wöchentlicher Wecker (Montag 7:00) im ersten freien Platz
    // (zum Termin wird er über die Auswahl "Datum" in der Zeile)
    addAlarm(date = null) {
      update((config) => {
        const alarms = [...config.alarms];
        for (let i = 0; i < alarms.length; i++) {
          if (alarms[i].day === 0 && !alarms[i].once) {
            alarms[i] = date
              ? { day: 0, hour: 7, minute: 0, active: true, once: true, date }
              : { day: 1, hour: 7, minute: 0, active: true, once: false };
            return { ...config, alarms };
          }
        }
        messageStore.show("error", get(t)("config.maxAlarms"));
        return config;
      });
      this.post(["alarms"]);
    },

    updateAlarm(index, alarm) {
      update((config) => {
        const alarms = [...config.alarms];
        alarms[index] = alarm;
        return { ...config, alarms };
      });
      this.post(["alarms"]);
    },

    removeAlarm(index) {
      update((config) => {
        const alarms = [...config.alarms];
        alarms[index] = { ...EMPTY_ALARM };
        return { ...config, alarms };
      });
      this.post(["alarms"]);
    },

    hasChanges() {
      const currentConfig = get(configStoreData);
      return JSON.stringify(currentConfig) !== JSON.stringify(originalConfig);
    },
  };
  return store;
}

export const configStore = createConfigStore();
