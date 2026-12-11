// Verbindungszustand zur Lampe: true = erreichbar. Wird in App.svelte per /ping geprüft
// (beim Start, alle 10 s solange die Seite sichtbar ist, und schnell nachgefasst beim Zurückkommen und bei einem
// Abbruch). Ohne Verbindung sind alle Eingaben deaktiviert.
import { writable } from "svelte/store";

export const online = writable(true);

// true = ein Verbindungsausfall ist gerade erwartet (Messlauf über das Heimnetz: die Lampe trennt es für Minuten
// und verbindet danach wieder) → App.svelte zeigt dann keine Meldung „Verbindung verloren“
export const expectedOffline = writable(false);
