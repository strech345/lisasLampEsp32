// Schneidet ein Stylesheet (Pico) auf die Regeln zu, die die Oberfläche tatsächlich braucht.
// Ein Selektor bleibt, wenn jede Klasse, jedes Attribut (samt Wert) und jedes HTML-Element darin irgendwo im
// Quelltext (Markup und Skripte aus src/, index.prod.html – ohne <style>-Blöcke) vorkommt. Bewusst großzügig:
// lieber eine Regel zu viel behalten als eine benötigte verlieren. Genutzt von build-esp32.js für Pico.
import fs from 'fs';
import path from 'path';
import postcss from 'postcss';

// Pseudo-Argumente, die wie Elementnamen aussehen, aber keine sind (z. B. :nth-child(odd))
const NOT_TAGS = new Set(['odd', 'even', 'n', 'of', 'ltr', 'rtl', 'html', 'body']);
// Pseudo-Funktionen mit Selektorliste, die "eine der Alternativen" bedeuten
const ANY_OF = new Set(['is', 'where', 'has', '-moz-any', '-webkit-any']);

// Liest alle Quelldateien der Oberfläche als einen Text; withStyles=false lässt CSS-Blöcke weg, damit z. B. ein
// [data-theme="dark"] in einer Komponenten-Regel nicht als "wird benutzt" zählt
function readSources(dir, extra, withStyles = false) {
  const files = [...extra];
  for (const entry of fs.readdirSync(dir, { withFileTypes: true, recursive: true })) {
    if (entry.isFile() && /\.(svelte|js)$/.test(entry.name) && !entry.name.endsWith('.test.js')) {
      files.push(path.join(entry.parentPath, entry.name));
    }
  }
  const texts = files.map((f) => fs.readFileSync(f, 'utf8'));
  return (withStyles ? texts : texts.map((t) => t.replace(/<style[\s\S]*?<\/style>/g, ''))).join('\n');
}

// Teilt einen Text an Kommas auf oberster Klammerebene
function splitTop(text) {
  const parts = [];
  let depth = 0, start = 0;
  for (let i = 0; i < text.length; i++) {
    if (text[i] === '(') depth++;
    else if (text[i] === ')') depth--;
    else if (text[i] === ',' && depth === 0) { parts.push(text.slice(start, i)); start = i + 1; }
  }
  parts.push(text.slice(start));
  return parts.map((p) => p.trim());
}

// true, wenn der Selektor im Quelltext vorkommende Bestandteile hat (siehe Dateikopf)
function selectorUsed(selector, src) {
  if (/^(:where\()?:host/.test(selector)) return false; // Shadow-DOM gibt es in der Oberfläche nicht
  // Pseudo-Funktionen auflösen: :not(..) ignorieren, :is/:where/:has(..) = mindestens eine Alternative
  let flat = '';
  for (let i = 0; i < selector.length; i++) {
    const m = selector.slice(i).match(/^::?([\w-]+)\(/);
    if (!m) { flat += selector[i]; continue; }
    let depth = 1, j = i + m[0].length;
    for (; j < selector.length && depth; j++) depth += selector[j] === '(' ? 1 : selector[j] === ')' ? -1 : 0;
    const inner = selector.slice(i + m[0].length, j - 1);
    if (ANY_OF.has(m[1]) && !splitTop(inner).some((alt) => selectorUsed(alt, src))) return false;
    flat += ' ';
    i = j - 1;
  }
  const has = (word) => new RegExp(`(^|[^\\w-])${word.replace(/-/g, '\\-')}($|[^\\w-])`).test(src);
  // Attribute: Name muss vorkommen, ein fester Wert als "wert"/'wert' oder attr=wert
  for (const m of flat.matchAll(/\[\s*([\w-]+)\s*(?:[~|^$*]?=\s*["']?([^"'\]\s]+)["']?)?/g)) {
    if (!has(m[1])) return false;
    const v = m[2];
    if (v && !src.includes(`"${v}"`) && !src.includes(`'${v}'`) && !src.includes(`${m[1]}=${v}`)) return false;
  }
  let rest = flat.replace(/\[[^\]]*\]/g, ' ');
  for (const m of rest.matchAll(/\.([\w-]+)/g)) if (!has(m[1])) return false;
  // Klassen, IDs, Pseudo-Klassen/-Elemente entfernen; übrig bleiben Elementnamen
  rest = rest.replace(/[.#][\w-]+/g, ' ').replace(/::?[\w-]+/g, ' ');
  for (const m of rest.matchAll(/(?<![\w-])([a-z][a-z0-9]*)(?![\w-])/g)) {
    if (!NOT_TAGS.has(m[1]) && !new RegExp(`<${m[1]}[\\s>/]`).test(src)) return false;
  }
  return true;
}

// Entfernt Pico-Variablen (--pico-…), die weder im übrigen CSS noch in den Komponenten per var() gelesen
// werden. Wiederholt, bis nichts mehr wegfällt (Variablen verweisen aufeinander).
function removeUnusedVars(root, componentSrc) {
  for (let changed = true; changed; ) {
    changed = false;
    const used = new Set([...(root.toString() + componentSrc).matchAll(/var\(\s*(--[\w-]+)/g)].map((m) => m[1]));
    root.walkDecls(/^--/, (decl) => {
      if (!used.has(decl.prop)) { decl.remove(); changed = true; }
    });
  }
  root.walkRules((rule) => { if (rule.nodes.length === 0) rule.remove(); });
  root.walkAtRules((at) => { if (at.nodes && at.nodes.length === 0) at.remove(); });
}

// Gibt das zugeschnittene CSS zurück (Text); srcDir = Svelte-Quellen, extraFiles = weitere HTML-Dateien
export function purgeCss(css, srcDir, extraFiles = []) {
  const src = readSources(srcDir, extraFiles);
  const root = postcss.parse(css);
  root.walkRules((rule) => {
    if (rule.parent.type === 'atrule' && /keyframes/.test(rule.parent.name)) return; // from/to/50% unberührt
    const keep = rule.selectors.filter((s) => selectorUsed(s, src));
    if (keep.length) rule.selectors = keep;
    else rule.remove();
  });
  // Leer gewordene @media/@supports-Blöcke und ungenutzte @keyframes entfernen
  root.walkAtRules((at) => {
    if (at.nodes && at.nodes.length === 0) at.remove();
  });
  const css2 = root.toString();
  root.walkAtRules(/keyframes$/, (at) => {
    if (!new RegExp(`animation[\\w-]*:[^;}]*\\b${at.params}\\b`).test(css2)) at.remove();
  });
  removeUnusedVars(root, readSources(srcDir, extraFiles, true));
  return root.toString();
}
