"""Drive the player's car along a saved route's recorded line with the virtual pad (testing only).

python tools/test/autopilot.py <layout> [laps] [max_seconds]

Reads the car's position from `fh2mod EventLab status` about ten times a second, works out its heading from how it
moved, and steers at a point on the route's line about 18 m ahead; throttle eases off in bends and brakes over
~90 km/h. Stops after `laps` times round the line (a sprint: once) or `max_seconds`. Needs `pad.py serve` running.
"""
import json
import math
import re
import socket
import subprocess
import sys
import time

ROOT = __file__.replace('\\', '/').rsplit('/tools/', 1)[0]
LAYOUTS = sys.argv[4] if len(sys.argv) > 4 else 'D:/Games/FH2/azimuth-windows/fh2-mods/EventLab/layouts'
PORT = 47811


def pad(*words):
    with socket.create_connection(('127.0.0.1', PORT), timeout=10) as c:
        c.sendall(' '.join(str(w) for w in words).encode())
        c.recv(64)


def car():
    out = subprocess.run([ROOT + '/build/tools/fh2mod.exe', 'EventLab', 'status'], capture_output=True, text=True).stdout
    m = re.search(r'player at \(([-0-9.]+), ([-0-9.]+), ([-0-9.]+)\)', out)
    return (float(m.group(1)), float(m.group(3))) if m else None


def main():
    name = sys.argv[1]
    laps = int(sys.argv[2]) if len(sys.argv) > 2 else 1
    limit = float(sys.argv[3]) if len(sys.argv) > 3 else 600
    r = json.load(open(f'{LAYOUTS}/{name}.json', encoding='utf-8'))['route']
    flat = r['line']
    line = [(flat[i], flat[i + 2]) for i in range(0, len(flat) - 2, 3)]
    circuit = r['type'] == 'circuit'
    n = len(line)
    total = n * (laps if circuit else 1)
    idx = 0          # progress along the line (unwrapped, in points)
    last = None
    heading = None
    t0 = time.time()
    print(f'{name}: {n} points, {"circuit" if circuit else "sprint"}, {laps if circuit else 1} lap(s)')
    resume = '--resume' in sys.argv   # from where the car is now (a race under way), not from the start
    # wait for the car at the start (the race loads first): within 120 m of the line's first point
    while not resume and time.time() - t0 < limit:
        p = car()
        if p and math.hypot(p[0] - line[0][0], p[1] - line[0][1]) < 120:
            break
        time.sleep(0.5)
    # a grid past the start line: begin at the line point nearest the car, among the first 80
    p = car()
    idx = min(range(n if resume else 80), key=lambda k: (line[k][0] - p[0]) ** 2 + (line[k][1] - p[1]) ** 2)
    stuck_since = None
    try:
        while time.time() - t0 < limit:
            p = car()
            if not p:
                time.sleep(0.1)
                continue
            speed = 0.0
            if last:
                dx, dz = p[0] - last[0][0], p[1] - last[0][1]
                dt = max(time.time() - last[1], 1e-3)
                d = math.hypot(dx, dz)
                speed = d / dt
                if d > 0.4:
                    heading = math.atan2(dx, dz)
            last = (p, time.time())
            # progress: the nearest line point within the next 60 points
            best, bi = 1e18, idx
            for k in range(idx, min(idx + 60, total)):
                q = line[k % n]
                dd = (q[0] - p[0]) ** 2 + (q[1] - p[1]) ** 2
                if dd < best:
                    best, bi = dd, k
            idx = bi
            if idx >= total - 2:
                print(f'end of the line after {time.time() - t0:.0f} s')
                break
            look = 7 + int(speed * 0.3)           # points (~2 m each) ahead
            tgt = line[min(idx + look, total - 1) % n]
            want = math.atan2(tgt[0] - p[0], tgt[1] - p[1])
            if heading is None:
                pad('set', 0.6, 0, 0)
                time.sleep(0.1)
                continue
            # stuck (against a wall): back out, steering the other way, then on
            if speed < 1.0:
                stuck_since = stuck_since or time.time()
            else:
                stuck_since = None
            if stuck_since and time.time() - stuck_since > 2.0:
                err0 = (want - (heading or want) + math.pi) % (2 * math.pi) - math.pi
                pad('set', 0, 1.0, -1.0 if err0 > 0 else 1.0)
                time.sleep(1.8)
                pad('set', 0, 0, 0)
                stuck_since = None
                last = None
                continue
            err = (want - heading + math.pi) % (2 * math.pi) - math.pi
            steer = max(-1.0, min(1.0, err * 2.2))
            # bends ahead: the line's turn over the next ~40 m
            a = line[(idx + 5) % n]
            b = line[min(idx + 25, total - 1) % n]
            c = line[min(idx + 45, total - 1) % n]
            bend = abs((math.atan2(c[0] - b[0], c[1] - b[1]) - math.atan2(b[0] - a[0], b[1] - a[1]) + math.pi) % (2 * math.pi) - math.pi)
            target_speed = 26 - min(bend, 1.2) * 14          # m/s: ~94 km/h straight, ~33 in a hairpin
            if math.sqrt(best) > 12:
                target_speed = min(target_speed, 12)          # off the line: slowly back to it
            if speed > target_speed + 2:
                pad('set', 0, min(1.0, (speed - target_speed) / 8), steer)
            else:
                pad('set', 0.75 if speed < target_speed else 0.3, 0, steer)
            if idx % 50 == 0:
                print(f'{time.time() - t0:5.0f} s  point {idx}/{total}  {speed * 3.6:4.0f} km/h  off {math.sqrt(best):4.1f} m', flush=True)
            time.sleep(0.05)
    finally:
        pad('reset')


if __name__ == '__main__':
    main()
