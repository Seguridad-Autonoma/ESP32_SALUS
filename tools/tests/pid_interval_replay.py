"""Replay recorded Nav2 targets into the SALUS discrete PI/motor, without ROS."""
import csv
import math
import statistics
import sys
from collections import deque
from pathlib import Path


def clip(value, limit):
    return min(limit, max(-limit, value))


def replay(rows, params, period, spike, fixed):
    start, drag, gain, alpha, lag = params
    queue = deque([0] * int(lag))
    x = v = integral = elapsed = squared = travel = 0.
    t = 0
    # Integrate over the current step; a fixed transport delay is independent
    # of the controller clock. The two-cycle variant reproduces the bench.
    pending = deque()
    applied = 0
    previous = period
    for n in range(len(rows)):
        if t >= len(rows)*30000:
            break
        row = rows[t//30000]
        step = 71895 if spike is not None and n % 100 == spike else period
        error = float(row["target_deg"]) - x
        integral = clip(integral + 6*error*previous/1e6, 50)
        u = int(clip(6*error + integral, 100))
        if not float(row["command_pct"]) and abs(error) <= .6:
            integral = u = 0
        if fixed:
            pending.append((t + 60000, u))
        else:
            queue.append(u)
            applied = queue.popleft()
        end = t + step
        while t < end:
            while pending and pending[0][0] <= t:
                applied = pending.popleft()[1]
            dt = (min(end, pending[0][0]) if pending else end) - t
            if abs(v) < .6 and abs(applied) < start:
                v = 0
            else:
                desired = math.copysign(max(0, abs(applied)-drag)*gain, applied)
                v += (1-(1-alpha)**(dt/30000))*(desired-v)
            old = x
            x = clip(x + v*dt/1e6, 30)
            if abs(float(row["speed"])) > .1:
                elapsed += dt/1e6
                squared += error**2*dt/1e6
                travel += abs(x-old)
            t += dt
        previous = step
    return math.sqrt(squared/elapsed), travel/elapsed


def main(root):
    with (root/'modelos.csv').open() as f:
        params = list(map(float, list(csv.reader(f))[1][1:6]))
    for kind in ('fija', 'curvas'):
        runs = []
        for path in sorted(root.glob(kind+'-original-base10-*/steering.csv')):
            with path.open() as f:
                runs.append(list(csv.DictReader(f)))
        assert len(runs) == 3
        for fixed in (False, True):
            for period, phases in [(30000,[None]), (30783,[None]), (30783,range(0,100,10))]:
                data = [replay(r, params, period, phase, fixed) for r in runs for phase in phases]
                print(kind, '60ms' if fixed else '2cycles', period, len(phases)>1,
                      *(round(statistics.mean(col), 3) for col in zip(*data)))


if __name__ == '__main__':
    main(Path(sys.argv[1]))
