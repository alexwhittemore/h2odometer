#!/usr/bin/env python3
"""Watch the Heltec's USB-UART log and surface the power-test schedule markers.

Reads the CP2102 (ESPHome logger, UART0 @115200), host-timestamps each line, and
prints POWERTEST transition markers plus a periodic mode/current heartbeat so the
power-test schedule can be validated while USB is attached.

    python3 watch_serial.py --seconds 740
"""
import argparse
import re
import time

import serial
import serial.tools.list_ports

CP2102_VID = 0x10C4


def find_cp2102():
    for p in serial.tools.list_ports.comports():
        if p.vid == CP2102_VID:
            return p.device
    raise SystemExit("no CP2102 (Heltec) serial port found")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=float, default=740)
    ap.add_argument("--port")
    ap.add_argument("--all", action="store_true", help="print every line, not just POWERTEST/boot")
    args = ap.parse_args()
    port = args.port or find_cp2102()
    print(f"watching {port} @115200 for {args.seconds:.0f} s", flush=True)
    p = serial.Serial(port, 115200, timeout=0.5)
    t0 = time.monotonic()
    buf = ""
    keep = re.compile(r"POWERTEST|Booting|boot|reset|wake_cause|resume=", re.I)
    while time.monotonic() - t0 < args.seconds:
        d = p.read(4096).decode("ascii", "replace")
        if not d:
            continue
        buf += d
        while "\n" in buf:
            line, buf = buf.split("\n", 1)
            line = line.rstrip("\r")
            if not line:
                continue
            if args.all or keep.search(line):
                print(f"[{time.monotonic()-t0:7.1f}s] {line}", flush=True)
    p.close()


if __name__ == "__main__":
    main()
