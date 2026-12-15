# Clean model of the final common/BeatTracker.h (audio path). Mirrors C++.
import math, numpy as np, sys
SR = 48000.0; HOP = 128; HIST = 4096; HM = HIST - 1; LMIN = 112; LMAX = 375; EVERY = 32
GAMMA = 100.0
def onepole(hz): return min(1.0, 1 - math.exp(-2 * math.pi * hz / SR))

class BT:
    NJ = 8; DEC = 0.85; G = 0.15; LOWW = 1.0; GOODN = 12; BARR = 1.6; JUMPR = 1.5
    LOCK_C = 0.007; LOCK_K = 0.74; UNL_C = 0.004; UNL_K = 0.65
    def __init__(s):
        s.fr = SR / HOP; s.hist = np.zeros(HIST); s.histL = np.zeros(HIST); s.barN = 0; s.barBest = 0; s.jumpN = 0; s.acf = np.zeros(LMAX + 2)
        l120 = s.fr * 0.5; s.w = np.zeros(LMAX + 2)
        for L in range(1, LMAX + 2):
            x = math.log2(L / l120) / 0.8; s.w[L] = math.exp(-0.5 * x * x)
        s.dec = math.exp(-1 / (s.fr * 5)); s.acf0 = 0
        s.c = [onepole(150), onepole(800), onepole(4000)]; s.f = [0.0] * 4
        s.acc = [0.0] * 4; s.prev = [0.0] * 4; s.bm = [0.0] * 4; s.lowOn = 0
        s.hop = 0; s.fn = 0; s.sil = 0
        s.P = s.fr * 0.5; s.candF = 0; s.candN = 0; s.lock = False; s.emit = False
        s.badN = 0; s.goodN = 0; s.cS = 0; s.kS = 0
        s.phase = 0; s.pll = 1; s.beat = 0; s.bar = [0] * 4
        s.beats = []; s.t = 0

    def A(s, L): return s.acf[L] + 0.5 * (s.acf[L - 1] + s.acf[L + 1])
    def score(s, L): return s.A(L) * s.w[L]

    def eval(s):
        sc = np.array([s.score(L) for L in range(LMIN, LMAX + 1)])
        bi = int(np.argmax(sc)); best = sc[bi]; bestL = LMIN + bi; mean = sc.mean()
        conf = (best - mean) / (2 * s.acf0 + 1e-9)
        cand = float(bestL)
        if LMIN < bestL < LMAX:
            y0 = s.score(bestL - 1); y2 = s.score(bestL + 1); dn = y0 - 2 * best + y2
            if dn < 0: cand += max(-.5, min(.5, 0.5 * (y0 - y2) / dn))
        if not s.lock: s.P = cand
        elif abs(cand - s.P) < 0.04 * s.P: s.P += 0.25 * (cand - s.P); s.candN = 0
        else:
            if abs(cand - s.candF) < 0.04 * cand: s.candN += 1
            else: s.candF = cand; s.candN = 1
            if s.candN >= 6: s.P = cand; s.candN = 0
        P = s.P; Pi = int(P + 0.5); ks = np.arange(Pi); tot = np.zeros(Pi)
        for j in range(s.NJ):
            ix = (s.fn - 1 - (ks + int(j * P + 0.5))) & HM
            tot += (s.DEC ** j) * (s.hist[ix] + s.LOWW * s.histL[ix])
        if s.lock:
            # follow the beat we have: only look near the predicted spot
            kp = s.phase * P; win = 0.15 * P
            dist = np.abs(((ks - kp) + P / 2) % P - P / 2)
            masked = np.where(dist <= win, tot, -1.0)
            bk = int(np.argmax(masked))
            bg = int(np.argmax(tot))
            # the beat moved (tempo jump): a much better spot elsewhere for
            # a while -> jump there
            if tot[bg] > s.JUMPR * tot[bk]:
                s.jumpN += 1
            else:
                s.jumpN = 0
            if s.jumpN >= 4:
                s.jumpN = 0
                est = (bg + 0.5) / P; s.phase = est - math.floor(est); s.pll = 1
                s.badN = 0; s.kS = max(s.kS, s.LOCK_K)
                return
        else:
            bk = int(np.argmax(tot))
        bs = tot[bk]
        comb = (bs - tot.mean()) / (bs + 1e-9) if bs > 1e-9 else 0
        s.cS += (conf - s.cS) / 12; s.kS += (comb - s.kS) / 12
        sig = s.sil < s.fr * 3
        if sig and s.cS > s.LOCK_C and s.kS > s.LOCK_K: s.goodN += 1; s.badN = 0
        elif (not sig) or s.cS < s.UNL_C or s.kS < s.UNL_K: s.badN += 1; s.goodN = 0
        if not s.lock and s.goodN >= s.GOODN and s.fn > s.fr * 2: s.lock = True
        if s.lock and s.badN >= 24: s.lock = False; s.emit = False
        if bs <= 1e-9: return
        est = (bk + 0.5) / P; est -= math.floor(est)
        e = s.phase - est
        if e >= 0.5: e -= 1
        if e < -0.5: e += 1
        if not s.lock: s.phase = est; s.pll = 1
        else: s.pll = max(0.8, min(1.2, 1 - s.G * e * P / EVERY))

    def frame(s):
        tot = sum(s.acc); o = 0
        for b in range(4):
            e = math.log1p(GAMMA * math.sqrt(s.acc[b] / HOP))
            d = max(0.0, e - s.prev[b]); s.prev[b] = e
            if b == 0: s.lowOn = d
            s.bm[b] += (d - s.bm[b]) * 0.01; o += max(0.0, d - s.bm[b])
        s.acc = [0.0] * 4
        s.sil = s.sil + 1 if tot / HOP < 1e-6 else 0
        s.hist[s.fn & HM] = o
        s.histL[s.fn & HM] = s.lowOn
        idx = (s.fn - np.arange(LMIN - 1, LMAX + 2)) & HM
        s.acf[LMIN - 1:LMAX + 2] = s.acf[LMIN - 1:LMAX + 2] * s.dec + o * s.hist[idx]
        s.acf0 = s.acf0 * s.dec + o * o
        if s.phase < 0.08 or s.phase > 0.96:
            bb = s.beat + 1 if s.phase > 0.5 else s.beat; s.bar[bb & 3] += s.lowOn
        s.bar = [x * 0.9995 for x in s.bar]
        s.fn += 1
        if s.fn % EVERY == 0: s.eval()

    def onbeat(s):
        s.beat += 1
        if s.lock and (s.beat & 3) == 0:
            best = int(np.argmax(s.bar))
            # beat 1 moves only if another beat is clearly and repeatedly
            # stronger (kicks on 1 and 3 alike: stays put)
            if best != 0 and s.bar[best] > s.BARR * s.bar[0]:
                s.barN = s.barN + 1 if best == s.barBest else 1; s.barBest = best
            else: s.barN = 0
            if s.barN >= 2:
                r = [0] * 4
                for b in range(4): r[(b - best) & 3] = s.bar[b]
                s.bar = r; s.beat += 4 - best; s.barN = 0
            else: s.emit = True
        s.beats.append((s.t / SR, s.beat & 3, s.lock, s.emit))

    def process(s, x):
        c150, c800, c4k = s.c; f = s.f; a = s.acc
        for v in x:
            f[0] += c150 * (v - f[0]); f[1] += c150 * (f[0] - f[1])
            f[2] += c800 * (v - f[2]); f[3] += c4k * (v - f[3])
            b0 = f[1]; b1 = f[2] - f[1]; b2 = f[3] - f[2]; b3 = v - f[3]
            a[0] += b0 * b0; a[1] += b1 * b1; a[2] += b2 * b2; a[3] += b3 * b3
            s.hop += 1
            if s.hop >= HOP: s.hop = 0; s.frame(); a = s.acc
        per = s.P * HOP; inc = s.pll / per
        s.phase += inc * len(x); s.t += len(x)
        if s.phase >= 1: s.phase -= 1; s.onbeat()

# ---------------------------------------------------------------- tests ----
def drums(bpm, secs, seed=1, swing=0.0, offset=0.0, level=0.5, kick_only_on_one=False):
    rng = np.random.default_rng(seed); n = int(secs * SR); y = np.zeros(n); spb = 60 / bpm
    t = np.arange(int(0.25 * SR)) / SR
    kick = np.sin(2 * np.pi * (50 * t + 60 * (1 - np.exp(-t * 30)) / 30)) * np.exp(-t * 12)
    sn = rng.standard_normal(len(t)) * np.exp(-t * 25) * 0.6 + np.sin(2 * np.pi * 190 * t) * np.exp(-t * 20) * 0.4
    hat = np.diff(rng.standard_normal(len(t)), prepend=0) * np.exp(-t * 90) * 0.25
    k = 0; truth = []; downs = []
    def add(sig, at, g):
        i = int(at * SR); m = min(len(sig), n - i)
        if m > 0: y[i:i + m] += sig[:m] * g
    while offset + k * spb < secs:
        tb = offset + k * spb; pos = k % 4
        if pos == 0: downs.append(tb)
        if pos == 0 or (pos == 2 and not kick_only_on_one): add(kick, tb, 1.0)
        if pos in (1, 3): add(sn, tb, 0.8)
        truth.append(tb)
        add(hat, tb, 1); add(hat, tb + spb * (0.5 + swing), 0.7); k += 1
    return y * level, truth, downs

def bass(bpm, secs):
    t = np.arange(int(secs * SR)) / SR; spb = 60 / bpm; y = np.zeros(len(t)); notes = [55, 55, 65.4, 49]; k = 0
    while k * spb / 2 < secs:
        i = int(k * spb / 2 * SR); n = min(int(spb / 2 * SR), len(t) - i); tt = np.arange(n) / SR
        y[i:i + n] += 0.25 * np.sign(np.sin(2 * np.pi * notes[(k // 4) % 4] * tt)) * np.exp(-tt * 6); k += 1
    return y

def pad(secs, seed=5):
    rng = np.random.default_rng(seed); t = np.arange(int(secs * SR)) / SR
    return sum(0.05 * np.sin(2 * np.pi * f * t + rng.random() * 6)
               for f in (110, 110.7, 164.8, 165.6, 220.3, 261.6, 262.9)) * (0.7 + 0.3 * np.sin(2 * np.pi * 0.2 * t))

def run(cls, y, truth, downs=None, after=8):
    bt = cls()
    for i in range(0, len(y), 8): bt.process(y[i:i + 8])
    det = 60 / (bt.P * HOP / SR)
    lockT = next((t for t, _, l, _ in bt.beats if l), None)
    if not truth: return det, lockT, None, None, bt
    tr = np.array(truth); late = [(t, b) for t, b, l, em in bt.beats if l and t > after]
    if not late: return det, lockT, 0.0, None, bt
    err = np.array([(t - tr[np.argmin(abs(tr - t))]) * 1000 for t, _ in late])
    ok = (abs(err) < 15).mean()
    dok = None
    if downs:
        dn = np.array(downs); d = [b for t, b in late if abs(dn - t).min() < 0.02]
        dok = np.mean([b == 0 for b in d]) if d else 0.0
    return det, lockT, ok, dok, bt
