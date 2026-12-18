"""V3 battery-terminal capture. Requires ppk2-api==0.9.2 and numpy.
Source mode power cycles the target and turns it off when finished.
Never use source mode with another supply or sensor USB attached.
"""
import argparse
import json
import time
from pathlib import Path

import numpy as np
from ppk2_api.ppk2_api import PPK2_API

RATE = 100_000


def capture(path, mode, mv, seconds):
    port, = PPK2_API.list_devices()
    p = PPK2_API(port, timeout=1, exclusive=True)
    if not p.get_modifiers():
        raise RuntimeError("No calibration response")
    with path.open("xb") as stream:
        if mode == "source":
            p.toggle_DUT_power("OFF")
            p.use_source_meter()
            time.sleep(.3)
            p.set_source_voltage(mv)
            time.sleep(.3)
        else:
            p.use_ampere_meter()
            p.current_vdd = mv  # external voltage for ADC correction only
        p.ser.reset_input_buffer()
        start = time.monotonic()
        try:
            p.start_measuring()
            time.sleep(.05)
            p.toggle_DUT_power("ON")
            while stream.tell() < seconds * RATE * 4:
                data = p.ser.read(min(40000, seconds * RATE * 4 - stream.tell()))
                if not data:
                    raise RuntimeError("PPK2 stream stalled")
                stream.write(data)
                # Finish early at a whole second after a variable-length OTA run.
                if stream.tell() % (RATE * 4) == 0 and Path(str(path) + ".stop").exists():
                    seconds = stream.tell() // (RATE * 4)
                    break
        finally:
            elapsed = time.monotonic() - start
            p.stop_measuring()
            time.sleep(.1)
            if mode == "source":
                p.toggle_DUT_power("OFF")
            time.sleep(.1)
            p.ser.close()
            meta = dict(port=port, mode=mode, mv=mv, elapsed_s=elapsed,
                        samples=stream.tell() // 4, rate=RATE, calibration=p.modifiers)
            Path(str(path) + ".json").write_text(json.dumps(meta, indent=2))
    print(f"{seconds} s of samples in {elapsed:.3f} s wall time")
    if abs(elapsed - seconds) > max(.35, seconds * .002):
        raise RuntimeError("Check USB sample loss before integrating")
    with path.open("rb") as raw, open(str(path) + ".csv", "x") as out:
        out.write("t_s,mean_mA,min_mA,max_mA\n")
        ms = 0
        while data := raw.read(400000):
            samples, _ = p.get_samples(data)
            if len(samples) * 4 != len(data):
                raise RuntimeError("ADC decode failed")
            x = np.asarray(samples).reshape(-1, 100) / 1000
            np.savetxt(out, np.column_stack(((ms + np.arange(len(x))) / 1000,
                       x.mean(1), x.min(1), x.max(1))), delimiter=",", fmt="%.7f")
            ms += len(x)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    parser.add_argument("mode", choices=["source", "ammeter"])
    parser.add_argument("mv", type=int, choices=range(3000, 4201), metavar="3000-4200mV")
    parser.add_argument("seconds", type=int)
    args = parser.parse_args()
    if args.seconds < 1:
        parser.error("Duration must be positive")
    capture(**vars(args))
