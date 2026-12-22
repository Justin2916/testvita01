"""A model of capped frame pacing at 40 on the Vita's 59.94 Hz screen: #29's (platform/vita/gxm.cpp: each frame up on the
refresh its pattern names, counted from the last one's, the game's clock stepping with the pattern) against #28's (each
frame held a count of refreshes from whenever it arrived, the clock the wall's). It prints how long frames stayed up and
how far what a frame shows is from when it is seen. A model only: the Vita's own display line is the measurement.

    python3 tools/perf/pace_sim.py
"""
import random
V = 1/59.94
def hold(k, cap): k %= cap; return ((k+1)*60)//cap - (k*60)//cap
def run(cap, work, frames=600, seed=1):
    random.seed(seed)
    up_at, h, had = 0, 0, False
    vcount_time = lambda v: v*V
    t = 0.0           # wall time
    queue_ready = []  # time each frame is ready for the display
    held = {}; late = 0
    # main loop: builds frame k; display blocks so main can't get >2 frames ahead
    off = 0.0; last_start = 0.0; sim = 0.0; shown = []
    disp_free = 0.0
    up_times = []
    for k in range(frames):
        # main may start frame k once frame k-2 is up (queue of 2)
        start = max(t, up_times[k-2] if k >= 2 else 0.0)
        measured = start - last_start if k else V
        last_start = start
        step = hold(k-1, cap)*V if k else measured
        off += measured - step
        if abs(off) > 0.05: off = 0; dt = measured
        else:
            take = max(-0.002, min(0.002, off*0.25)); off -= take; dt = step + take
        sim += dt
        ready = start + work()
        t = ready
        # display callback for frame k: runs when ready and the previous callback is done
        cb = max(ready, disp_free)
        now = int(cb / V)
        target = up_at + h
        if had and target - now > 1: now = target - 1
        up = now + 1
        if had:
            d = up - up_at; held[d] = held.get(d, 0) + 1
            if up > target: late += 1
        up_at, h, had = up, hold(k, cap), True
        disp_free = up*V
        up_times.append(up*V)
        shown.append((up*V, sim))
    # judder: content time vs display time, after removing the constant offset
    errs = [s - u for u, s in shown[50:]]
    m = sum(errs)/len(errs)
    worst = max(abs(e - m) for e in errs)
    return held, late, worst*1000
print("#29's method:")
for name, w in [("steady 15 ms", lambda: 0.015), ("15-23 ms", lambda: random.uniform(0.015, 0.023)),
                ("over budget now and then", lambda: 0.040 if random.random() < 0.03 else random.uniform(0.012, 0.022))]:
    held, late, worst = run(40, w)
    print(f"{name:28s} held {dict(sorted(held.items()))} late {late}  content off its display time by at most {worst:.1f} ms")

def run_old(cap, work, frames=600, seed=1):
    random.seed(seed)
    owed = 0.0; t = 0.0; disp_free = 0.0; up_times = []; last_start = 0.0; sim = 0.0; shown = []; held = {}; prev_up = None
    for k in range(frames):
        start = max(t, up_times[k-2] if k >= 2 else 0.0)
        dt = start - last_start if k else V; last_start = start; sim += dt
        ready = start + work(); t = ready
        cb = max(ready, disp_free)
        up = int(cb / V) + 1               # SetFrameBuf NEXTFRAME
        owed += 60/cap; every = max(1, int(owed + 0.001)); owed = max(0, owed - every)
        disp_free = (int(cb / V) + every) * V   # waits `every` vblanks from now
        if prev_up is not None: d = up - prev_up; held[d] = held.get(d, 0) + 1
        prev_up = up
        up_times.append(up*V); shown.append((up*V, sim))
    errs = [s - u for u, s in shown[50:]]; m = sum(errs)/len(errs)
    return held, max(abs(e - m) for e in errs)*1000
print("#28's method:")
for name, w in [("steady 15 ms", lambda: 0.015), ("15-23 ms", lambda: random.uniform(0.015, 0.023)),
                ("over budget now and then", lambda: 0.040 if random.random() < 0.03 else random.uniform(0.012, 0.022))]:
    held, worst = run_old(40, w)
    print(f"{name:28s} held {dict(sorted(held.items()))}  content off its display time by at most {worst:.1f} ms")
