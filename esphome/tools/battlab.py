#!/usr/bin/env python3
"""Drive a BattLab-One to source a battery voltage and log the sensor's current.

A macOS/Linux CLI replacement for the vendor's Windows-oriented Tkinter GUI. It
emulates a battery for the device under test (DUT): the BattLab-One sources a
fixed voltage and measures the current the DUT draws from it.

For this project, emulate a ~50%-charged single-cell LiPo with the 3.7 V preset
(nominal LiPo voltage, sitting on the discharge plateau near 50% state of
charge). Wire the BattLab-One output to the Heltec board's LiPo/battery
terminals in place of the cell, mind polarity, and leave the Heltec's USB
UNPLUGGED while measuring so the BattLab-One is the only power source.

    # Full report cycle at 3.7 V, high range (forced), 120 s, logged to CSV:
    python3 battlab.py --range high --duration 120 --csv run.csv

    # Deep-sleep current only (low range, 10 uA - 800 uA), 60 s:
    python3 battlab.py --range low --duration 60 --csv sleep.csv

    # Panic / cleanup -- force the output off:
    python3 battlab.py --off

Pick the range deliberately for a full wake/sleep cycle: --range high (auto can
probe during sleep, choose the low range, and then clip every active peak).

Protocol reverse-engineered from petersdw1/Battlab-One BattLab-Release_V1.2.1.py.
Depends only on pyserial. The BattLab-One tops out at 500 mA; Wi-Fi (the sensor's
development mode) can burst past that and clip, so profile the normal deep-sleep
report cycle for battery-life numbers.
"""
import argparse
import csv as csvmod
import struct
import sys
import time

import serial
import serial.tools.list_ports

BAUD = 115200
LSB = 0.0025          # volts per ADC count (from the vendor source)
SENSE_LO = 99.0       # low-range sense resistor (ohms), vendor nominal
SAMPLE_HZ = 1000.0    # the device streams at ~1 ksps

VOLT_CMD = {
    "1.2": "a", "1.5": "b", "2.4": "c", "3.0": "d", "3.2": "o",
    "3.6": "n", "3.7": "e", "4.2": "f", "4.5": "g",
}
CANON = ["1.2", "1.5", "2.4", "3.0", "3.6", "3.7", "4.2", "4.5"]
CAL_SRC = {"3.2": "3.0"}          # 3.2 V borrows the 3.0 V calibration
DEV_SPEC = {
    "1.2": 0.0, "1.5": 0.0006, "2.4": 0.001, "3.0": 0.0,
    "3.6": 0.0073, "3.7": 0.001, "4.2": 0.0016, "4.5": 0.002,
}
AVG_CMD = {1: "s", 4: "t", 16: "u", 64: "v"}

# Serial/termios errors differ by platform; catch them all as "device hiccup".
PORT_ERRORS = (serial.SerialException, OSError)


def find_port():
    for p in serial.tools.list_ports.comports():
        if p.vid == 0x0403 and p.pid == 0x6001 and (p.serial_number or "").startswith("BB"):
            return p.device
    return None


def open_serial(port, timeout):
    return serial.Serial(port, BAUD, timeout=timeout)


def quiet(fn, *a):
    try:
        fn(*a)
        return True
    except PORT_ERRORS:
        return False


def send(ser, byte):
    ser.write(byte.encode())


def read_word(ser):
    b = ser.read(2)
    if len(b) < 2:
        return None
    return struct.unpack(">H", b)[0]


def read_firmware(ser):
    quiet(ser.reset_input_buffer)
    send(ser, "p")
    w = read_word(ser)
    return None if w is None else w / 1000.0


def read_calibration(ser):
    quiet(ser.reset_input_buffer)
    send(ser, "j")
    cal, offset = {}, {}
    for v in CANON:
        w = read_word(ser)
        cal[v] = (w / 1000.0) if w is not None else 0.165
    for v in CANON:
        w = read_word(ser)
        offset[v] = ((w / 100000.0) if w is not None else 0.0) + DEV_SPEC[v]
    return cal, offset


def configure(ser, voltage, low_range, avg):
    send(ser, "k" if low_range else "l")
    time.sleep(0.2)
    if avg in AVG_CMD:
        send(ser, AVG_CMD[avg])
        time.sleep(0.1)
    send(ser, VOLT_CMD[voltage])
    time.sleep(0.5)
    send(ser, "h")                 # PSU on
    time.sleep(0.2)


def stream(st, sense, offset_ma, duration, on_sample=None):
    """Capture for `duration` s (None = until Ctrl-C). `st` is a dict with
    'ser','port','timeout'; on a USB drop the port is reopened and the stream
    re-armed, so a transient disconnect does not lose the whole run. Returns a
    list of (t_seconds, current_mA). Drop count is left in st['drops']."""
    def arm():
        quiet(st["ser"].reset_input_buffer)
        quiet(st["ser"].reset_output_buffer)
        quiet(send, st["ser"], "z")

    def reopen():
        quiet(st["ser"].close)
        for _ in range(12):
            try:
                st["ser"] = open_serial(st["port"], st["timeout"])
            except PORT_ERRORS:
                time.sleep(0.5)
                continue
            arm()
            return True
        return False

    arm()
    out, n, drops = [], 0, 0
    t0 = time.monotonic()
    try:
        while True:
            if duration is not None and (time.monotonic() - t0) >= duration:
                break
            try:
                raw = read_word(st["ser"])
            except PORT_ERRORS:
                drops += 1
                if not reopen():
                    break
                continue
            if raw is None or raw in (0x0000, 0xFFFF):
                continue
            out.append((n / SAMPLE_HZ, raw * LSB / sense - offset_ma))
            n += 1
            if on_sample and n % 200 == 0:
                on_sample(n, out[-1][1], out)
    except KeyboardInterrupt:
        pass
    finally:
        quiet(send, st["ser"], "y")
    st["drops"] = drops
    return out


def summarize(samples, elapsed):
    if not samples:
        return None
    cur = [c for _, c in samples]
    n = len(cur)
    return {"n": n, "avg": sum(cur) / n, "min": min(cur), "max": max(cur),
            "rate": n / elapsed if elapsed > 0 else float("nan")}


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", help="serial device (default: autodetect FTDI 'BB')")
    ap.add_argument("--voltage", default="3.7", choices=sorted(VOLT_CMD),
                    help="sourced voltage preset (default 3.7 = ~50%% LiPo)")
    ap.add_argument("--range", choices=["high", "low", "auto"], default="auto",
                    help="high=800uA-500mA, low=10uA-800uA, auto=probe then pick")
    ap.add_argument("--avg", type=int, choices=sorted(AVG_CMD), default=16,
                    help="on-device sample averaging (default 16)")
    ap.add_argument("--duration", type=float, default=None,
                    help="capture seconds (default: until Ctrl-C)")
    ap.add_argument("--csv", help="write per-sample t_seconds,current_mA here")
    ap.add_argument("--timeout", type=float, default=2.0, help="serial read timeout s")
    ap.add_argument("--off", action="store_true",
                    help="just turn the PSU output off and exit")
    args = ap.parse_args()

    port = args.port or find_port()
    if not port:
        sys.exit("No BattLab-One found. Plug it in (FTDI 'BB...' serial port) "
                 "or pass --port /dev/cu.usbserial-XXXX.")
    # macOS can leave the FTDI tty momentarily wedged (termios EINVAL); retry a
    # few times before asking for a replug.
    ser, last_err = None, None
    for _ in range(8):
        try:
            ser = open_serial(port, args.timeout)
            break
        except Exception as e:
            last_err = e
            time.sleep(1.0)
    if ser is None:
        sys.exit(f"Could not open {port} after retries: {last_err!r}\n"
                 "Unplug the BattLab-One USB for ~30 s, replug, then retry.")
    st = {"ser": ser, "port": port, "timeout": args.timeout, "drops": 0}

    if args.off:
        quiet(send, st["ser"], "i")
        quiet(st["ser"].close)
        print("PSU off.")
        return

    samples = []
    try:
        fw = read_firmware(st["ser"])
        cal, offset = read_calibration(st["ser"])
        calv = CAL_SRC.get(args.voltage, args.voltage)
        sense_hi, lo_offset = cal[calv], offset[calv]
        print(f"Connected {port}  firmware {fw}  V={args.voltage}  "
              f"CAL={sense_hi:.4f} offset={lo_offset*1000:.1f}uA")
        print("Check: DUT battery terminals, correct polarity, Heltec USB unplugged.")

        low_range = args.range == "low"
        if args.range == "auto":
            configure(st["ser"], args.voltage, low_range=False, avg=args.avg)
            probe = stream(st, sense_hi, 0.0, 0.5)
            s = summarize(probe, 0.5)
            low_range = bool(s and s["avg"] < 0.8)
            print(f"Auto-range: probe avg {(s['avg']*1000 if s else 0):.1f} uA -> "
                  f"{'low' if low_range else 'high'} range")
        configure(st["ser"], args.voltage, low_range=low_range, avg=args.avg)

        sense = SENSE_LO if low_range else sense_hi
        off = lo_offset if low_range else 0.0
        rng = "10uA-800uA" if low_range else "800uA-500mA"
        print(f"Streaming on {rng}. "
              + (f"Capturing {args.duration}s..." if args.duration else "Ctrl-C to stop..."))

        def progress(n, ma, out):
            avg = sum(c for _, c in out) / len(out)
            sys.stdout.write(f"\r  n={n:>7}  now {ma:8.3f} mA  avg {avg:8.3f} mA")
            sys.stdout.flush()

        t0 = time.monotonic()
        samples = stream(st, sense, off, args.duration, on_sample=progress)
        elapsed = time.monotonic() - t0
        sys.stdout.write("\n")
        if st["drops"]:
            print(f"[warn] recovered from {st['drops']} USB drop(s) during capture; "
                  "the DUT may have power-cycled -- inspect the trace.")

        s = summarize(samples, elapsed)
        if s:
            print(f"Samples {s['n']}  effective {s['rate']:.0f} S/s  over {elapsed:.1f}s")
            print(f"Average current : {s['avg']:.4f} mA  ({s['avg']*1000:.1f} uA)")
            print(f"Min / Max       : {s['min']:.4f} / {s['max']:.4f} mA")
            print(f"Charge          : {s['avg']*elapsed/3600:.4f} mAh over the run")
        else:
            print("No samples captured.")
    finally:
        if args.csv and samples:
            with open(args.csv, "w", newline="") as f:
                w = csvmod.writer(f)
                w.writerow(["t_seconds", "current_mA"])
                w.writerows((f"{t:.6f}", f"{c:.6f}") for t, c in samples)
            print(f"Wrote {len(samples)} samples to {args.csv}")
        quiet(send, st["ser"], "i")     # PSU off, best effort
        quiet(st["ser"].close)
        print("PSU off, port closed.")


if __name__ == "__main__":
    main()
