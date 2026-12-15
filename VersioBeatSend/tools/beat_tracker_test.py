import sys; sys.path.insert(0, sys.argv[1])
from beat_tracker_model import *
D = 24
cases = []
for bpm in (128, 110, 95, 140, 174):
    y, tr, dn = drums(bpm, D); cases.append((f"drums {bpm}", y, tr, dn))
y, tr, dn = drums(120, D, swing=0.17); cases.append(("swing 120", y, tr, dn))
y, tr, dn = drums(126, D, level=0.15); cases.append(("dr126 quiet+pad", y + pad(D), tr, dn))
y, tr, dn = drums(124, D, level=0.3); cases.append(("dr124+bass+pad", y + bass(124, D) + pad(D) * 0.5, tr, dn))
y, tr, dn = drums(100, D, offset=0.13, kick_only_on_one=True); cases.append(("kick on 1 only 100", y, tr, dn))
y, tr, dn = drums(124, D, level=0.04); cases.append(("drums124 -34dB", y, tr, dn))
rng = np.random.default_rng(9)
cases.append(("noise", rng.standard_normal(int(D * SR)) * 0.1, [], None))
cases.append(("pad", pad(D), [], None))
y1, t1, _ = drums(120, 12); y2, t2, _ = drums(132, 12)
cases.append(("120->132 @12s", np.concatenate([y1, y2]), t1 + [t + 12 for t in t2], None))
y, tr, _ = drums(118, 12)
cases.append(("118 then 12s silence", np.concatenate([y, np.zeros(int(12 * SR))]), tr, None))

which = sys.argv[2] if len(sys.argv) > 2 else "all"
vs = [dict(JUMPR=1.5)]
if which != "all": vs = [vs[int(which)]]
print("case".ljust(22) + "".join(f"{'jump %.1f' % v['JUMPR']:>36s}" for v in vs))
for name, y, tr, dn in cases:
    row = name.ljust(22)
    for v in vs:
        det, lt, ok, dok, bt = run(type('V', (BT,), v), y, tr, dn)
        lk = f"lock {lt:4.1f}s" if lt is not None else "no lock  "
        if name.startswith("118 then"):
            lk += " end:" + ("L" if bt.lock else "U")
        row += f"   {det:6.1f} {lk} " + (f"ok{ok * 100:4.0f}%" if ok is not None else "      ") \
               + (f" d1 {dok * 100:3.0f}%" if dok is not None else "        ")
    print(row, flush=True)
