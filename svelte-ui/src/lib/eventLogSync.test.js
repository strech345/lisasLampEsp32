// Tests für eventLogSync.js (Abgleich des Ereignisprotokolls). Start: npm test (in svelte-ui/)
// (läuft auch in test/native/run.sh mit). Die Lampe wird durch FakeLamp nachgebildet — mit genau dem Vertrag
// von src/event_log.cpp: lastSeq = neuester Eintrag, next = lastSeq + 1, ?since=n liefert nur seq > n.
import { test } from "node:test";
import assert from "node:assert/strict";
import { initialLogState, logUrl, applyLogResponse, MAX_EVENTS } from "./eventLogSync.js";

// Nachbau von GET /get_event_log der Lampe
class FakeLamp {
  constructor() {
    this.log = []; // ältester zuerst
    this.seq = 0;
  }
  add(ev) {
    this.log.push({ seq: ++this.seq, ev });
  }
  get(url) {
    const since = Number(new URL(url, "http://lampe").searchParams.get("since") || 0);
    const entries = this.log.filter((e) => e.seq > since).reverse().map((e) => ({ seq: e.seq, ago: 0, ev: e.ev }));
    return { next: this.seq + 1, lastSeq: this.seq, entries };
  }
}

// Ein Abruf wie in EventLog.svelte (inkl. Neuladen bei reload)
function load(lamp, state, now = 1_000_000) {
  const r = applyLogResponse(state, lamp.get(logUrl(state)), now);
  return r.reload ? load(lamp, initialLogState(), now) : r.state;
}

const seqs = (state) => state.entries.map((e) => e.seq);

test("erster Abruf holt alles, ohne since", () => {
  const lamp = new FakeLamp();
  lamp.add(1);
  lamp.add(30);
  const s0 = initialLogState();
  assert.equal(logUrl(s0), "/get_event_log");
  const s = load(lamp, s0);
  assert.deepEqual(seqs(s), [2, 1]);
  assert.equal(s.lastSeq, 2);
});

test("neuer Eintrag nach dem ersten Abruf erscheint beim nächsten Abruf (Szenenwechsel am Gerät)", () => {
  // Regression: die UI fragte mit since=next — der nächste Eintrag fehlte, bis die Anzeige neu geladen wurde
  const lamp = new FakeLamp();
  lamp.add(1);
  let s = load(lamp, initialLogState());
  assert.equal(logUrl(s), "/get_event_log?since=1");
  lamp.add(42); // Ev::SCENE_CHANGED
  s = load(lamp, s);
  assert.deepEqual(seqs(s), [2, 1]);
  assert.equal(s.entries[0].ev, 42);
  lamp.add(42);
  lamp.add(30);
  s = load(lamp, s);
  assert.deepEqual(seqs(s), [4, 3, 2, 1]);
});

test("Abruf ohne Neues ändert nichts", () => {
  const lamp = new FakeLamp();
  lamp.add(1);
  let s = load(lamp, initialLogState());
  s = load(lamp, s);
  s = load(lamp, s);
  assert.deepEqual(seqs(s), [1]);
});

test("doppelte Antwort (zwei Abrufe mit demselben since) erzeugt keine doppelten Einträge", () => {
  const lamp = new FakeLamp();
  lamp.add(1);
  const s1 = load(lamp, initialLogState());
  lamp.add(42);
  const resp = lamp.get(logUrl(s1));
  const s2 = applyLogResponse(s1, resp, 0).state;
  const s3 = applyLogResponse(s2, resp, 0).state; // gleiche Antwort noch einmal
  assert.deepEqual(seqs(s3), [2, 1]);
});

test("leeres Protokoll: lädt weiter vollständig, bis etwas da ist", () => {
  const lamp = new FakeLamp();
  let s = load(lamp, initialLogState());
  assert.deepEqual(s.entries, []);
  assert.equal(logUrl(s), "/get_event_log");
  lamp.add(1);
  s = load(lamp, s);
  assert.deepEqual(seqs(s), [1]);
});

test("Lampe nummeriert neu (lastSeq kleiner) → komplett neu laden", () => {
  const lamp = new FakeLamp();
  for (let i = 0; i < 5; i++) lamp.add(1);
  let s = load(lamp, initialLogState());
  const fresh = new FakeLamp();
  fresh.add(3);
  const r = applyLogResponse(s, fresh.get(logUrl(s)), 0);
  assert.equal(r.reload, true);
  s = load(fresh, s);
  assert.deepEqual(seqs(s), [1]);
});

test("ago → Zeitpunkt at; null bleibt null", () => {
  const s = applyLogResponse(initialLogState(), {
    next: 3, lastSeq: 2, entries: [{ seq: 2, ago: 5, ev: 1 }, { seq: 1, ago: null, ev: 1 }],
  }, 10_000_000).state;
  assert.equal(s.entries[0].at, 10_000_000 - 5 * 60000);
  assert.equal(s.entries[1].at, null);
});

test("höchstens MAX_EVENTS Einträge", () => {
  const lamp = new FakeLamp();
  for (let i = 0; i < MAX_EVENTS; i++) lamp.add(1);
  let s = load(lamp, initialLogState());
  lamp.add(42);
  s = load(lamp, s);
  assert.equal(s.entries.length, MAX_EVENTS);
  assert.equal(s.entries[0].seq, MAX_EVENTS + 1);
});
