#!/usr/bin/env python3
"""Capture sensor current from a CurrentRanger (fast point samples) and an
HP 34401A (slow, integrated 1-2 s averages) simultaneously, on one clock.

The CurrentRanger (LowPowerLab, USB CDC @230400) streams current readings; its
analog OUT is wired to the HP 34401A (RS-232 via a Prolific adapter) which reads
that OUT as a DC voltage. Both are timestamped against one monotonic clock so a
trace can be sliced the same way for both instruments.

Setup enforced on the CurrentRanger (so the low states aren't lost in autorange
noise, and it won't nap mid-run):
  * force mA range (disables autoranging)   -- command '1'
  * USB logging on                          -- command 'u' (only if off)
  * EXPONENT logging format                 -- command 'f' (cycled to 0)
  * auto-off DISABLED                        -- command 'a' (cycled)

HP 34401A: DC volts, fixed 1 V range (covers the ~176 mA / 176 mV peaks without
clipping, 6.5-digit resolution ~0.01 mA), NPLC 100 (~1.67 s true integration).

Writes two CSVs: <out>.cr.csv (t_s,mA) and <out>.hp.csv (t_s,volts).

    python3 power_capture.py --seconds 240 --out data/normal_active
    python3 power_capture.py --seconds 900 --out data/powertest_run1
"""
import argparse
import threading
import time

import serial
import serial.tools.list_ports

CR_BAUD = 230400
HP_BAUD = 9600
# USB vendor IDs (ports renumber when replugged / through a hub, so match on
# identity, not device name): CurrentRanger M0 = Microchip 0x04D8, HP 34401A on
# its Prolific RS-232 adapter = 0x067B.
CR_VID = 0x04D8
HP_VID = 0x067B


def find_port(vid, name_hint):
    for p in serial.tools.list_ports.comports():
        if p.vid == vid:
            return p.device
    for p in serial.tools.list_ports.comports():
        if name_hint in (p.device or ""):
            return p.device
    raise SystemExit(f"no serial port for VID {vid:#06x} / '{name_hint}' found")


CR_PORT = find_port(CR_VID, "usbmodem")
HP_PORT = find_port(HP_VID, "usbserial")


def cr_drain(p, sec):
    t0 = time.time()
    buf = b""
    while time.time() - t0 < sec:
        d = p.read(8192)
        if d:
            buf += d
    return buf.decode("ascii", "replace")


def cr_configure(p):
    """Idempotently put the CurrentRanger into the capture configuration."""
    p.dtr = True
    p.rts = True
    time.sleep(0.3)
    # Force mA range (absolute command, safe to repeat).
    p.write(b"1")
    p.flush()
    time.sleep(0.3)
    # Read the menu to learn current toggle states.
    p.reset_input_buffer()
    p.write(b"?")
    p.flush()
    menu = cr_drain(p, 1.0)

    def want_toggle(key, good, cmd, tries=4):
        for _ in range(tries):
            p.write(b"?")
            p.flush()
            m = cr_drain(p, 0.8)
            line = next((ln.strip() for ln in m.split("\n") if ln.strip().startswith(key)), "")
            if good(line):
                return True
            p.write(cmd)
            p.flush()
            time.sleep(0.3)
        return False

    ok_log = want_toggle("USB Logging:", lambda l: l.endswith("1"), b"u")
    ok_fmt = want_toggle("LoggingFormat=", lambda l: l.endswith("0"), b"f")
    ok_off = want_toggle("AutoOff=", lambda l: "DISABLED" in l, b"a")
    print(f"CR config: usb_logging={ok_log} exponent_fmt={ok_fmt} autooff_disabled={ok_off}")
    p.reset_input_buffer()


def cr_thread(out_path, t0, stop_evt):
    p = serial.Serial(CR_PORT, CR_BAUD, timeout=0.3)
    cr_configure(p)
    n = 0
    buf = ""
    with open(out_path, "w") as f:
        f.write("t_s,mA\n")
        p.reset_input_buffer()
        while not stop_evt.is_set():
            d = p.read(8192).decode("ascii", "replace")
            if not d:
                continue
            ts = time.monotonic() - t0
            buf += d
            while "\n" in buf or "\r" in buf:
                buf = buf.replace("\r", "\n")
                line, buf = buf.split("\n", 1)
                line = line.strip()
                if not line or "E" not in line.upper():
                    continue
                try:
                    m, e = line.lower().split("e")
                    amps = float(m) * (10 ** int(e))
                except ValueError:
                    continue
                f.write(f"{ts:.4f},{amps * 1000.0:.5f}\n")
                n += 1
    p.close()
    print(f"CR: wrote {n} samples -> {out_path}")


def hp_cmd(p, c, wait=0.1):
    p.write((c + "\r\n").encode())
    p.flush()
    time.sleep(wait)


def hp_thread(out_path, t0, stop_evt):
    p = serial.Serial(HP_PORT, HP_BAUD, bytesize=8, parity="N", stopbits=2, timeout=4.0)
    p.dtr = True
    p.rts = True
    time.sleep(0.2)
    hp_cmd(p, "*CLS")
    hp_cmd(p, "SYST:REM")
    hp_cmd(p, "CONF:VOLT:DC 1")     # DC volts, fixed 1 V range
    hp_cmd(p, "VOLT:DC:NPLC 100")   # ~1.67 s integration @60 Hz
    hp_cmd(p, "TRIG:SOUR IMM")
    n = 0
    with open(out_path, "w") as f:
        f.write("t_s,volts\n")
        while not stop_evt.is_set():
            p.reset_input_buffer()
            p.write(b"READ?\r\n")
            p.flush()
            line = p.readline().decode("ascii", "replace").strip()
            ts = time.monotonic() - t0
            try:
                v = float(line)
            except ValueError:
                continue
            f.write(f"{ts:.4f},{v:.8f}\n")
            n += 1
    p.close()
    print(f"HP: wrote {n} readings -> {out_path}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seconds", type=float, required=True)
    ap.add_argument("--out", required=True, help="output basename (writes .cr.csv and .hp.csv)")
    args = ap.parse_args()

    t0 = time.monotonic()
    stop = threading.Event()
    cr = threading.Thread(target=cr_thread, args=(args.out + ".cr.csv", t0, stop))
    hp = threading.Thread(target=hp_thread, args=(args.out + ".hp.csv", t0, stop))
    cr.start()
    hp.start()
    try:
        time.sleep(args.seconds)
    except KeyboardInterrupt:
        pass
    stop.set()
    cr.join()
    hp.join()
    print(f"done: {args.seconds:.0f} s capture -> {args.out}.cr.csv / .hp.csv")


if __name__ == "__main__":
    main()
