#!/usr/bin/env python3
"""
game_check.py - boot games on a one-chip board, get them going, measure.

frank-amiga (one chip). For each disk: `boot` it, wait, press what most title
screens take (fire, a left click, Space, Return), wait, then read the PERF
lines (perf_log.c) for a few seconds and grab a frame. Prints drawn fps
(emulated less skipped), emu ms and the last PC per game.

  tools/game_check.py [--out DIR] [--boot-wait 40] DISK[|DF1]...

SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse, glob, re, subprocess, sys, time
sys.path.insert(0, "/Volumes/1TB/Repositories/frank-sdk/mcp/.venv/lib/python3.14/site-packages")
import serial  # noqa: E402

PROBE = "/dev/cu.usbmodem2134102"


def shot(path):
    subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "avfoundation", "-framerate", "30",
                    "-video_size", "640x480", "-pixel_format", "uyvy422", "-i", "USB Video",
                    "-vf", "select=gte(n\\,10)", "-frames:v", "1", "-update", "1", "-y", path], check=False)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="/tmp")
    ap.add_argument("--boot-wait", type=int, default=40)
    ap.add_argument("--secs", type=int, default=10)
    ap.add_argument("disks", nargs="+")
    a = ap.parse_args()
    s = serial.Serial([x for x in glob.glob("/dev/cu.usbmodem*") if x != PROBE][0], 115200, timeout=0.2)

    def cmd(line, wait=0.4):
        s.write(f"~C {line}~".encode()); time.sleep(wait)

    for disk in a.disks:
        name = disk.split("|")[0].rsplit("/", 1)[-1].rsplit(".", 1)[0]
        cmd("boot " + " ".join(f'"{p}"' for p in disk.split("|")))
        time.sleep(a.boot_wait)
        for c in ("joy 1 16", "joy 1 0", "mouse 0 0 1", "mouse 0 0 0", "key space", "key enter"):
            cmd(c, 0.5)
        time.sleep(15)
        s.read(1 << 16)
        cmd("perf on", 0.1)
        t0, buf, rows = time.time(), b"", []
        while time.time() - t0 < a.secs:
            buf += s.read(8192)
            *ls, buf = buf.split(b"\n")
            for l in ls:
                m = re.search(rb"PERF fps ([\d.]+) emu ([\d.]+) ms \(\d+%, \d+ slow, (\d+) skip\)", l)
                if m:
                    rows.append((float(m.group(1)), float(m.group(2)), int(m.group(3))))
        cmd("perf off")
        rows = rows[1:] if len(rows) > 1 else rows   # the first line counts from before `perf on`
        shot(f"{a.out}/{name}.png")
        s.read(1 << 16)
        cmd("stat", 0.6)
        st = s.read(4096).decode(errors="replace")
        pc = re.search(r"pc ([0-9a-f]+)", st)
        if rows:
            fps = sum(r[0] for r in rows) / len(rows); sk = sum(r[2] for r in rows) / len(rows)
            emu = sum(r[1] for r in rows) / len(rows)
            print(f"{name:40s} drawn {fps - sk:5.1f} emulated {fps:5.1f}  emu {emu:5.1f} ms (max {max(r[1] for r in rows):5.1f})"
                  f"  pc {pc.group(1) if pc else '?'}", flush=True)
        else:
            print(f"{name:40s} no PERF  pc {pc.group(1) if pc else '?'}", flush=True)


if __name__ == "__main__":
    main()
