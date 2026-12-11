"""Simulation der Gangmessung eines Routers (TSF-Fallback) über Wochen — Grundlage von doc/plan-gangmessung.md.

Start:  python3 test/sim/tsf_gang_sim.py          (Szenarien 1–10)
        python3 test/sim/tsf_gang_sim.py hart     (Szenarien 11–14: Ausrutscher, Zählersprung, 120 Tage)
Verfahren: "heute" (Firmware-Stand 11/2026), "Anker" (verworfen), "Kalman+" (gewählt; Parameter im Plan:
Kalman2(0.010, q=0.04, h=3, kappa=0.25), infl = 0,5 ppm). "ideal" = Untergrenze.

Wahre Welt: Router-Zähler c(t) läuft mit Gang d(t) (ppm), NTP liefert t + Rauschen (σ) und gelegentlich
grob falsche Zeit. Die Lampe gleicht im Intervall ab (mit Lücken, Doppel-Abgleichen, Neustarts).
Bewertet wird der Fallback: Nach jedem Abgleich t0 NTP weg — wie weit liegt die Uhr nach H daneben?
"""
import math, random, sys

H = 3600.0
DAY = 86400.0

# ---------------------------------------------------------------- Welt
class World:
    def __init__(self, seed, days=42, interval_h=5, sigma_ms=3.0, base_ppm=-12.0, temp_ppm=0.0,
                 step=None, ramp=None, restart_day=None, bad=None, outage=None, doubles=0.05, walk=0.0,
                 jump=None, glitch_p=0.0):
        self.rng = random.Random(seed)
        self.days, self.sigma = days, sigma_ms / 1000
        self.base, self.temp, self.step, self.ramp, self.walk = base_ppm, temp_ppm, step, ramp, walk
        self.restart_day, self.bad, self.outage = restart_day, bad, outage
        self.jump, self.glitch_p = jump, glitch_p
        # Gang-Verlauf in 10-min-Schritten integrieren (Zähler in s)
        self.dt = 600.0
        n = int(days * DAY / self.dt) + 2
        self.d = []
        rw = 0.0
        for i in range(n):
            t = i * self.dt
            v = base_ppm + temp_ppm * math.sin(2 * math.pi * (t / DAY - 0.3))
            if step and t >= step[0] * DAY: v += step[1]
            if ramp and t >= ramp[0] * DAY: v += ramp[1] * min(1.0, (t - ramp[0] * DAY) / (ramp[2] * DAY))
            rw += self.rng.gauss(0, walk) * math.sqrt(self.dt / DAY)
            self.d.append(v + rw)
        self.c = [1e6]
        for i in range(1, n):
            self.c.append(self.c[-1] + self.dt * (1 + self.d[i - 1] * 1e-6))
        # Abgleich-Zeitpunkte
        self.snaps = []
        t = 0.5 * H
        while t < days * DAY:
            if not (outage and outage[0] * DAY <= t < outage[1] * DAY):
                self.snaps.append(t)
                if self.rng.random() < doubles:  # zweiter Abgleich von Hand kurz danach
                    self.snaps.append(t + self.rng.uniform(10, 120))
            t += interval_h * H * self.rng.uniform(0.9, 1.1)

    def counter(self, t):
        i = int(t / self.dt)
        c = self.c[i] + (t - i * self.dt) * (1 + self.d[i] * 1e-6)
        if self.restart_day and t >= self.restart_day * DAY:
            c -= self.counter_at_restart()
        if self.jump and t >= self.jump[0] * DAY:
            c += self.jump[1]
        return c

    def counter_at_restart(self):
        if not hasattr(self, "_cr"):
            tr = self.restart_day * DAY
            i = int(tr / self.dt)
            self._cr = self.c[i] + (tr - i * self.dt) * (1 + self.d[i] * 1e-6) - 5.0
        return self._cr

    def ntp(self, t):
        e = self.rng.gauss(0, self.sigma)
        if self.bad and any(a * DAY <= t < b * DAY for a, b in [self.bad[:2]]):
            e += self.bad[2]
        if self.glitch_p and self.rng.random() < self.glitch_p:
            e += self.rng.choice([-1, 1]) * self.rng.uniform(0.05, 2.0)
        return t + e

# ---------------------------------------------------------------- Verfahren
class Current:
    """Heute: Messpunkt ≥ 2 h, dann rückt er vor; Gang = (alt + neu) / 2."""
    name = "heute"
    def __init__(self, sigma): self.ref = self.mp = None; self.D = None
    def snap(self, c, tm):
        if self.mp and c < self.mp[0]: self.mp = None
        if self.mp is None:
            self.mp = (c, tm)
        elif tm - self.mp[1] >= 2 * H:
            m = ((c - self.mp[0]) / (tm - self.mp[1]) - 1) * 1e6
            if abs(m) <= 200:
                self.D = m if self.D is None else (self.D + m) / 2
            self.mp = (c, tm)
        self.ref = (c, tm)
    def predict(self, c):
        D = self.D or 0.0
        return self.ref[1] + (c - self.ref[0]) / (1 + D * 1e-6)

class Anchor:
    """Anker mit Änderungserkennung: Gang über Anker→jetzt; kurze Strecke (letzter Abgleich→jetzt) prüft
    Gültigkeit. Abweichung > Schwelle: 1× Verdacht (nicht einrechnen), 2× gleiche Richtung = Änderung
    (neuer Anker), entgegengesetzt = Ausrutscher an einem Endpunkt."""
    name = "Anker"
    MAXL = 49 * DAY
    def __init__(self, sigma, k=5.0, margin=0.3, maxw=20 * DAY):
        self.sig, self.k, self.m, self.maxw = sigma, k, margin, maxw
        self.ref = self.anc = None; self.D = None; self.Ds = None; self.W = 0.0
        self.susp = 0; self.changes = 0; self.glitches = 0; self.refbad = False
    def _new_anchor(self, c, tm):
        if self.D is not None:
            L = tm - self.anc[1] if self.anc else 0
            self.Ds = self.D; self.W = min(math.hypot(L, self.W), self.maxw)
        self.anc = (c, tm)
    def snap(self, c, tm):
        if self.ref is None:
            self.ref = self.anc = (c, tm); return
        if c < self.ref[0]:  # Neustart: gleicher Quarz → Gang bleibt, Anker neu
            self._new_anchor(c, tm); self.ref = (c, tm); self.susp = 0; return
        ds = tm - self.ref[1]
        if self.D is not None and ds >= 2 * H:
            dsh = ((c - self.ref[0]) / ds - 1) * 1e6
            thr = self.k * math.sqrt(2) * self.sig / ds * 1e6 + self.m
            dev = dsh - self.D
            if abs(dev) > thr:
                if self.susp == 0:
                    self.susp = 1 if dev > 0 else -1; self.suspref = self.ref
                    self.ref = (c, tm); return
                if (dev > 0) == (self.susp > 0):  # zweimal gleiche Richtung → echte Änderung
                    self.changes += 1; self.susp = 0
                    self.Ds = dsh; self.W = ds; self.D = dsh   # neuer Gang aus der kurzen Strecke
                    self.anc = self.ref; self.ref = (c, tm); return
                # entgegengesetzt: der Punkt dazwischen war falsch (Zeit-Ausrutscher)
                self.glitches += 1; self.susp = 0
                if self.anc == self.ref: self.anc = self.suspref  # Anker lag auf dem falschen Punkt
            else:
                self.susp = 0
        elif ds < 2 * H and self.susp:
            pass  # zu kurz für eine Aussage
        L = tm - self.anc[1]
        if L >= 2 * H:
            dl = ((c - self.anc[0]) / L - 1) * 1e6
            if abs(dl) <= 200:
                if self.Ds is None or self.W == 0: self.D = dl
                else: self.D = (dl * L * L + self.Ds * self.W * self.W) / (L * L + self.W * self.W)
        if L >= self.MAXL: self._new_anchor(c, tm)
        self.ref = (c, tm)
    def predict(self, c):
        D = self.D or 0.0
        return self.ref[1] + (c - self.ref[0]) / (1 + D * 1e-6)

class Kalman:
    """2 Zustände: Phase φ = Zähler − Zeit (s) und Gang d. Prozessrauschen: Gang-Zufallsweg q (ppm/√Tag).
    Innovationstest: > k·√S → Verdacht (nicht einrechnen); 2× gleiche Richtung → Änderung (Kovarianz
    aufweiten und einrechnen)."""
    name = "Kalman"
    def __init__(self, sigma, q=0.05, k=5.0):
        self.R = sigma ** 2; self.q = (q * 1e-6) ** 2 / DAY; self.k = k
        self.x = None; self.susp = 0; self.changes = 0; self.glitches = 0
    def snap(self, c, tm):
        z = c - tm
        if self.x is None or c < self.c0:
            d = self.x[1] if self.x else 0.0
            pd = self.P[1][1] if self.x else (100e-6) ** 2
            self.x = [z, d]; self.P = [[self.R, 0], [0, pd]]; self.t = tm; self.c0 = c; return
        dt = tm - self.t
        phi, d = self.x[0] + self.x[1] * dt, self.x[1]
        P = self.P; q = self.q
        p00 = P[0][0] + 2 * dt * P[0][1] + dt * dt * P[1][1] + q * dt ** 3 / 3
        p01 = P[0][1] + dt * P[1][1] + q * dt * dt / 2
        p11 = P[1][1] + q * dt
        nu = z - phi; S = p00 + self.R
        if abs(nu) > self.k * math.sqrt(S) and dt > 60:
            sgn = 1 if nu > 0 else -1
            if self.susp == 0 or self.susp != sgn:
                if self.susp and self.susp != sgn: self.glitches += 1; self.susp = 0
                else: self.susp = sgn; return   # Messung verwerfen, Zustand nicht fortschreiben
            else:
                self.changes += 1; self.susp = 0
                p11 += (abs(nu) / dt) ** 2; p00 += nu * nu   # Unsicherheit aufweiten → schnell nachführen
                S = p00 + self.R
        else:
            self.susp = 0
        K0, K1 = p00 / S, p01 / S
        self.x = [phi + K0 * nu, d + K1 * nu]
        self.P = [[(1 - K0) * p00, (1 - K0) * p01], [(1 - K0) * p01, p11 - K1 * p01]]
        self.t = tm; self.c0 = c
    def predict(self, c):
        # c − t = φ + d·(t − t0) → t = (c − φ + d·t0) / (1 + d)
        phi, d = self.x
        return (c - phi + d * self.t) / (1 + d)

class Ideal:
    """Untergrenze: kennt Phase exakt und den wahren mittleren Gang der letzten 24 h (keine Vorhersage der Zukunft)."""
    name = "ideal"
    def __init__(self, world): self.w = world
    def snap(self, c, tm): pass
    def at(self, t0):
        self.t0 = t0; self.c0 = self.w.counter(t0)
        c1 = self.w.counter(max(0.0, t0 - DAY)); dt = t0 - max(0.0, t0 - DAY)
        self.D = ((self.c0 - c1) / dt - 1) * 1e6 if dt > 0 else self.w.base
    def predict(self, c): return self.t0 + (c - self.c0) / (1 + self.D * 1e-6)

class Kalman2:
    """Kalman (Phase, Gang) mit kleinem Prozessrauschen (langes Gedächtnis) und zwei Prüfungen:
    - Ausrutscher: Innovation > k·√S → verwerfen. Erst wenn G Abgleiche hintereinander verworfen wurden und
      untereinander zusammenpassen (neue Phase), wird die Phase neu gesetzt (Zählersprung), Gang bleibt.
    - Gangänderung: CUSUM der normierten Innovationen (beide Richtungen); Alarm → Gang-Unsicherheit aufweiten."""
    name = "Kalman+"
    def __init__(self, sigma, q=0.01, k=6.0, kappa=0.5, h=5.0, G=3, adapt=False):
        self.adapt = adapt; self.R = sigma ** 2; self.q = (q * 1e-6) ** 2 / DAY; self.k, self.kappa, self.h, self.G = k, kappa, h, G
        self.x = None; self.rej = []; self.gp = self.gn = 0.0; self.changes = 0; self.glitches = 0
    def _init(self, z, tm, c, keep_d, pd_min=0.0):
        d = self.x[1] if (self.x and keep_d) else 0.0
        pd = max(self.P[1][1], pd_min) if (self.x and keep_d) else (100e-6) ** 2
        self.x = [z, d]; self.P = [[self.R, 0], [0, pd]]; self.t = tm; self.c0 = c; self.rej = []; self.nrej = 0
    def snap(self, c, tm):
        z = c - tm
        if self.x is None: self._init(z, tm, c, False); return
        if c < self.c0: self._init(z, tm, c, True); return     # Neustart: Gang bleibt
        dt = tm - self.t
        phi, d = self.x[0] + self.x[1] * dt, self.x[1]
        P = self.P; q = self.q
        p00 = P[0][0] + 2 * dt * P[0][1] + dt * dt * P[1][1] + q * dt ** 3 / 3
        p01 = P[0][1] + dt * P[1][1] + q * dt * dt / 2
        p11 = P[1][1] + q * dt
        nu = z - phi; S = p00 + self.R
        implausible = dt > 0 and abs(nu) > 200e-6 * dt + 0.05   # mehr als 200 ppm (+50 ms) → nie echt
        if abs(nu) > self.k * math.sqrt(S) or implausible:
            # gemerkt wird nur die erste verworfene Abweichung (Zeit, Innovation) — 4 Byte in der Firmware
            if self.adapt and not implausible:
                self.v = getattr(self, "v", S) * 1.3          # vielleicht ist nur die Unschärfe zu klein geschätzt
                self.R = min(max(self.v - p00, 0.002 ** 2), 0.2 ** 2)
            if not self.rej: self.rej = [(tm, round(nu, 3))]   # auf ms gerundet wie gespeichert
            self.nrej = getattr(self, "nrej", 0) + 1
            if self.nrej < self.G: return                        # verwerfen, Zustand bleibt
            t1, nu1 = self.rej[0]
            self.nrej = 0
            slope = (nu - nu1) / (tm - t1) if tm - t1 > 3600 else 0.0
            # Abweichung gleich geblieben → Phase gesprungen (Gang bleibt); gewachsen → Gang falsch
            if abs(nu - nu1) < 6 * math.sqrt(2 * self.R) + 5e-6 * (tm - t1):
                self.glitches += 1; self._init(z, tm, c, True); return
            self.changes += 1
            self._init(z, tm, c, True)
            self.x[1] = d + slope; self.P[1][1] = (1e-6) ** 2 + (6 * math.sqrt(2 * self.R) / (tm - t1)) ** 2
            return
        self.rej = []; self.nrej = 0
        if self.adapt:
            # NTP-Unschärfe lernen: geglättetes ν² (auf 3σ begrenzt gegen Ausreißer) minus Filteranteil
            lim = 3 * math.sqrt(S); v = min(nu * nu, lim * lim)
            self.v = 0.9 * getattr(self, "v", S) + 0.1 * v
            self.R = min(max(self.v - p00, 0.002 ** 2), 0.2 ** 2)
            S = p00 + self.R
        u = nu / math.sqrt(S)
        self.gp = max(0.0, self.gp + u - self.kappa); self.gn = max(0.0, self.gn - u - self.kappa)
        if self.gp > self.h or self.gn > self.h:
            self.changes += 1; self.gp = self.gn = 0.0
            p11 += getattr(self, "infl", 0.5e-6) ** 2              # Gang wieder offen: schnell nachführen
        K0, K1 = p00 / S, p01 / S
        self.x = [phi + K0 * nu, d + K1 * nu]
        self.P = [[(1 - K0) * p00, (1 - K0) * p01], [(1 - K0) * p01, p11 - K1 * p01]]
        self.t = tm; self.c0 = c
    def predict(self, c):
        phi, d = self.x
        return (c - phi + d * self.t) / (1 + d)

# ---------------------------------------------------------------- Bewertung
HORIZ = [1 * DAY, 7 * DAY, 30 * DAY]

def run(world, algos, warmup_days=3):
    errs = {a.name: {h: [] for h in HORIZ} for a in algos}
    for t in world.snaps:
        c = world.counter(t); tm = world.ntp(t)
        for a in algos:
            a.snap(c, tm)
        if t < warmup_days * DAY:
            continue
        for a in algos:
            if hasattr(a, "at"): a.at(t)
            for h in HORIZ:
                t2 = t + h
                if t2 >= world.days * DAY: continue
                if world.restart_day and t < world.restart_day * DAY <= t2: continue
                e = a.predict(world.counter(t2)) - t2
                errs[a.name][h].append(abs(e))
    return errs

def pct(v, p):
    if not v: return float("nan")
    v = sorted(v); return v[min(len(v) - 1, int(p * len(v)))]

def scenario(title, n_seeds=20, **kw):
    agg = {}
    extra = {}
    for s in range(n_seeds):
        w = World(seed=s, **kw)
        algos = [Ideal(w)] + [mk(w) for mk in MAKERS]
        e = run(w, algos)
        for a in algos:
            for h in HORIZ:
                agg.setdefault((a.name, h), []).extend(e[a.name][h])
            if hasattr(a, "changes"):
                extra.setdefault(a.name, [0, 0]); extra[a.name][0] += a.changes; extra[a.name][1] += a.glitches
    print(f"\n### {title}")
    print("| Verfahren | nach 1 Tag (95 %) | nach 7 Tagen (95 %) | nach 30 Tagen (95 %) | Änderungen / Ausrutscher erkannt (Summe über Läufe) |")
    print("|---|---|---|---|---|")
    for name in ["ideal"] + [mk(World(0, days=1)).name for mk in MAKERS]:
        cells = []
        for h in HORIZ:
            v = agg[(name, h)]
            cells.append(f"{pct(v, 0.95) * 1000:.0f} ms" if v else "–")
        ex = extra.get(name)
        print(f"| {name} | " + " | ".join(cells) + f" | {ex[0]} / {ex[1]} |" if ex else f"| {name} | " + " | ".join(cells) + " | – |")

def chosen():
    """Die für die Firmware gewählte Einstellung (feste Annahme 10 ms NTP-Unschärfe, siehe Plan)."""
    k = Kalman2(0.010, q=0.04, h=3, kappa=0.25); k.infl = 0.5e-6; return k

MAKERS = [lambda w: Current(w.sigma), lambda w: Anchor(w.sigma), lambda w: chosen()]

if __name__ == "__main__":
    which = sys.argv[1:] or ["all"]
    S = dict(n_seeds=20)
    if "hart" in which:
        scenario("11 falsche Zeitquelle 2 Tage lang (Testsitzung): Tag 12–14 NTP um 0,9 s daneben", bad=(12, 14, 0.9), temp_ppm=0.1, **S)
        scenario("12 einzelne Ausrutscher: 3 % der Abgleiche 50 ms–2 s daneben", glitch_p=0.03, temp_ppm=0.1, **S)
        scenario("13 Zählersprung +50 ms an Tag 18 (Router stellt TSF nach)", jump=(18, 0.05), temp_ppm=0.1, **S)
        scenario("14 Dauerlauf 120 Tage, alles gemischt: Temp ±0,2, Zufallsweg 0,03, 1 % Ausrutscher, Lücke Tag 50–55",
                 days=120, temp_ppm=0.2, walk=0.03, glitch_p=0.01, outage=(50, 55), n_seeds=10)
        sys.exit()
    scenario("1 stabil: Gang −12 ppm konstant, NTP ±3 ms, alle 5 h", **S)
    scenario("2 Tag/Nacht: ±0,2 ppm Temperaturschwankung", temp_ppm=0.2, **S)
    scenario("3 Sprung: +0,5 ppm ab Tag 15 (Heizung an)", step=(15, 0.5), temp_ppm=0.1, **S)
    scenario("4 Jahreszeit: +1 ppm schleichend über 20 Tage ab Tag 10", ramp=(10, 1.0, 20), temp_ppm=0.1, **S)
    scenario("5 falsche Zeitquelle: Tag 12–12,3 NTP um 0,9 s daneben", bad=(12, 12.3, 0.9), temp_ppm=0.1, **S)
    scenario("6 Router-Neustart an Tag 20", restart_day=20, temp_ppm=0.1, **S)
    scenario("7 Internet 6 Tage weg (Tag 14–20), danach weiter", outage=(14, 20), temp_ppm=0.1, **S)
    scenario("8 Zufallsweg des Gangs 0,1 ppm/√Tag (Alterung, Unruhe)", walk=0.1, temp_ppm=0.1, **S)
    scenario("9 schlechteres NTP: ±10 ms", sigma_ms=10, temp_ppm=0.1, **S)
    scenario("10 seltener Abgleich: alle 12 h", interval_h=12, temp_ppm=0.1, **S)
