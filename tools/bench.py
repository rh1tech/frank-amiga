#!/usr/bin/env python3
"""
bench.py - a repeatable measurement on a one-chip board: load a snapshot, let
it settle, read the PERF lines (perf_log.c) for SECS seconds, optionally take
a core-0 PC profile (frank-sdk's ~C prof~) and name its hottest functions.

  tools/bench.py [--slot 9] [--secs 20] [--prof] [--elf build/m2.../m2_frank-amiga.elf]

Prints: drawn fps (emulated less skipped), emu ms, the PERF buckets averaged,
and with --prof the top functions by samples.

SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse, collections, glob, re, subprocess, sys, time
sys.path.insert(0, "/Volumes/1TB/Repositories/frank-sdk/mcp/.venv/lib/python3.14/site-packages")
import serial  # noqa: E402

PROBE = "/dev/cu.usbmodem2134102"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--slot", type=int, default=9)
    ap.add_argument("--secs", type=int, default=20)
    ap.add_argument("--settle", type=int, default=4)
    ap.add_argument("--prof", action="store_true")
    ap.add_argument("--core1", action="store_true", help="profile core 1 (the scan-out and Denise)")
    ap.add_argument("--elf")
    ap.add_argument("--top", type=int, default=30)
    a = ap.parse_args()
    port = [x for x in glob.glob("/dev/cu.usbmodem*") if x != PROBE][0]
    s = serial.Serial(port, 115200, timeout=0.2)
    s.write(b"~C perf on~"); time.sleep(0.5)
    if a.slot:
        s.write(f"~C state load {a.slot}~".encode())
    t0 = time.time()
    buf = b""
    rows = []
    while time.time() - t0 < a.settle + a.secs:
        buf += s.read(8192)
        *ls, buf = buf.split(b"\n")
        for l in ls:
            if time.time() - t0 < a.settle or not l.startswith(b"PERF"):
                continue
            nums = {}
            for k, v in re.findall(rb"(fps|emu|cpu|ren|bpl|rd|cop|blt|aud|line|dsk|oth|wait|render) ([\d.]+)", l):
                nums.setdefault(k, v)          # the first: "cpu" is the 68000's, not the clock
            sk = re.search(rb"(\d+) skip", l)
            d = {k.decode(): float(v) for k, v in nums.items()}
            d["skip"] = float(sk.group(1)) if sk else 0
            rows.append(d)
    if rows:
        avg = {k: sum(r.get(k, 0) for r in rows) / len(rows) for k in rows[0]}
        drawn = avg["fps"] - avg["skip"]
        print(f"drawn {drawn:5.1f} fps  (emulated {avg['fps']:.1f}, skip {avg['skip']:.1f}/s)  emu {avg['emu']:.1f} ms  "
              + " ".join(f"{k} {avg[k]:.1f}" for k in ("cpu", "ren", "bpl", "rd", "cop", "blt", "aud", "line", "oth", "render")
                         if k in avg))
    if a.prof:
        s.write(b"~C perf off~"); time.sleep(0.3); s.read(65536)
        s.write(b"~C prof1 97~" if a.core1 else b"~C prof 97~")
        t1 = time.time(); buf = b""; pcs = []; on = False
        while time.time() - t1 < 30:
            buf += s.read(8192)
            *ls, buf = buf.split(b"\n")
            for l in ls:
                if l.startswith(b"PROF BEGIN"): on = True; continue
                if l.startswith(b"PROF END"): on = False; t1 = 0; break
                if on: pcs += [int(x, 16) for x in l.split()]
        if pcs and a.elf:
            uniq = sorted(set(p & ~1 for p in pcs))
            out = subprocess.run(["arm-none-eabi-addr2line", "-f", "-e", a.elf] + [hex(p) for p in uniq],
                                 capture_output=True, text=True).stdout.split("\n")
            fn = {p: out[2 * i] for i, p in enumerate(uniq)}
            c = collections.Counter(fn[p & ~1] for p in pcs)
            print(f"profile: {len(pcs)} samples of core {1 if a.core1 else 0}")
            for f, n in c.most_common(a.top):
                print(f"  {100.0 * n / len(pcs):5.1f}%  {f}")
    s.write(b"~C perf off~")


if __name__ == "__main__":
    main()
