// Vite-Plugin: ersetzt beim Produktions-Build die langen Übersetzungsschlüssel ("set.wifi.hint") im fertigen
// Bundle durch Kurzkennungen ("a7"). Spart Platz auf der Lampe, ohne den Quelltext unleserlich zu machen.
// Schlüssel, die zur Laufzeit zusammengesetzt werden ("ev." + nr, `status.${art}.${wert}`), bleiben unverändert:
// Das Plugin erkennt solche Präfixe im Bundle selbst und lässt alle Schlüssel mit diesem Präfix aus.
import de from './src/lib/i18n/de.js';

// Zeichenketten-Literal mit Punkt-Schlüssel in "…", '…' oder `…` (ohne ${} darin)
const KEY_LITERAL = /(["'`])([A-Za-z]\w*(?:\.\w+)+)\1/g;
// Präfix eines zusammengesetzten Schlüssels: "praefix." + x  bzw.  `praefix.${x}`
const DYNAMIC_PREFIX = /(["'`])((?:\w+\.)+)(?:\1\s*\+|\$\{)/g;

export default function i18nKeys() {
  return {
    name: 'i18n-kurzschluessel',
    apply: 'build',
    // Läuft auf dem fertigen Bundle, damit Schlüssel in Wörterbüchern, Komponenten und Stores gleich ersetzt werden
    renderChunk(code) {
      const keys = Object.keys(de);
      const prefixes = [...code.matchAll(DYNAMIC_PREFIX)].map((m) => m[2]);
      const fixed = keys.filter((k) => !prefixes.some((p) => k.startsWith(p)));
      // Kurzkennung = laufende Nummer zur Basis 36; Präfix "_" verhindert Zahlen-Schlüssel im Objekt
      const ids = new Map(fixed.map((k, i) => [k, '_' + i.toString(36)]));
      const out = code.replace(KEY_LITERAL, (lit, q, key) => (ids.has(key) ? q + ids.get(key) + q : lit));
      // Kontrolle: kein ersetzbarer Schlüssel darf übrig bleiben (sonst stimmen Wörterbuch und Aufruf nicht überein)
      for (const [key] of ids) {
        if (out.includes(`"${key}"`) || out.includes(`'${key}'`) || out.includes('`' + key + '`')) {
          this.error(`i18n-Schlüssel nicht ersetzt: ${key}`);
        }
      }
      this.info?.(`${ids.size} Schlüssel gekürzt, ${keys.length - ids.size} dynamische behalten (${[...new Set(prefixes)].join(' ')})`);
      return { code: out, map: null };
    }
  };
}
