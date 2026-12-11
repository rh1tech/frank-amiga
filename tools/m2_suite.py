#!/usr/bin/env python3
"""
m2_suite.py - boot each disk on a one-chip board, read its PERF lines, grab frames.

frank-amiga (one chip). The bench build's console (~C boot PATH~, ~C perf on~):
for every disk, `boot` it, read the PERF line (perf_log.c) every second for
SECS seconds, keep the frames per second, the frames skipped and the
emulation time, and grab the HDMI capture at a few moments. Prints one line
per disk: min / average fps, skipped frames, average / worst emu ms, last PC.

  tools/m2_suite.py [--port P] [--secs 60] [--out DIR] [--kick PATH] DISK...
  tools/m2_suite.py /amiga/demos/sota.adf /amiga/demos/arte.adf

SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse, glob, re, subprocess, sys, time
sys.path.insert(0, "/Volumes/1TB/Repositories/frank-sdk/mcp/.venv/lib/python3.14/site-packages")
import serial  # noqa: E402

PROBE = "/dev/cu.usbmodem2134102"


def port():
    p = [x for x in glob.glob("/dev/cu.usbmodem*") if x != PROBE]
    if not p:
        sys.exit("no console")
    return p[0]


def shot(path):
    subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "avfoundation", "-framerate", "30",
                    "-video_size", "640x480", "-pixel_format", "uyvy422", "-i", "USB Video",
                    "-vf", "select=gte(n\\,10)", "-frames:v", "1", "-update", "1", "-y", path], check=False)


def cmd(s, line):
    s.write(f"~C {line}~".encode())
    s.flush()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port")
    ap.add_argument("--secs", type=int, default=60)
    ap.add_argument("--out", default="/tmp")
    ap.add_argument("--kick")
    ap.add_argument("--machine")
    ap.add_argument("--shots", default="15,45")
    ap.add_argument("disks", nargs="+")
    a = ap.parse_args()
    s = serial.Serial(a.port or port(), 115200, timeout=0.2)
    if a.machine:
        cmd(s, f"machine {a.machine}"); time.sleep(1)
    if a.kick:
        cmd(s, f"kick {a.kick}"); time.sleep(1)
    cmd(s, "perf on")
    shots = [int(x) for x in a.shots.split(",") if x]
    for disk in a.disks:
        # "a.adf+b.adf": the second disk in DF1 (two drives)
        name = disk.split("+")[0].rsplit("/", 1)[-1].rsplit(".", 1)[0]
        cmd(s, "boot " + " ".join(f'"{p}"' for p in disk.split("+")))
        t0 = time.time()
        buf = b""
        fps, emu, skips, pcs = [], [], 0, ""
        taken = set()
        while time.time() - t0 < a.secs:
            buf += s.read(4096)
            *lines, buf = buf.split(b"\n")
            for ln in lines:
                m = re.search(rb"PERF fps ([\d.]+) emu ([\d.]+) ms \(\d+%, \d+ slow, (\d+) skip\)", ln)
                if m and time.time() - t0 > 8:          # past the boot
                    fps.append(float(m.group(1))); emu.append(float(m.group(2))); skips += int(m.group(3))
            el = time.time() - t0
            for t in shots:
                if el >= t and t not in taken:
                    taken.add(t)
                    shot(f"{a.out}/{name}_{t:03d}.png")
        cmd(s, "stat")
        time.sleep(0.5)
        st = s.read(4096).decode(errors="replace")
        m = re.search(r"pc ([0-9a-f]+)", st)
        pcs = m.group(1) if m else "?"
        if fps:
            print(f"{name:28s} fps min {min(fps):5.1f} avg {sum(fps)/len(fps):5.1f}  skip {skips:4d}  "
                  f"emu avg {sum(emu)/len(emu):5.1f} max {max(emu):5.1f} ms  pc {pcs}", flush=True)
        else:
            print(f"{name:28s} no PERF lines  pc {pcs}", flush=True)
    cmd(s, "perf off")


if __name__ == "__main__":
    main()
