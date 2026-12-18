import argparse
import base64
import csv
import http.client
import io
import json
import re
import time
from pathlib import Path


def capture(host, seconds, output):
    header = Path(__file__).parent / "main" / "wifi_secrets.h"
    secrets = dict(re.findall(r'^#define OTA_HTTP_(USER|PASSWORD) (".*")$', header.read_text(), re.M))
    credentials = ":".join(json.loads(secrets[key]) for key in ("USER", "PASSWORD"))
    auth = "Basic " + base64.b64encode(credentials.encode()).decode()
    cursor = 0
    last_ms = -1
    stop = time.monotonic() + seconds
    with output.open("x", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(["received_unix", "seq", "boot_ms", "x_raw", "y_raw", "z_raw"])
        while time.monotonic() < stop:
            connection = http.client.HTTPConnection(host, timeout=6)
            try:
                connection.request("GET", f"/field.csv?from={cursor}", headers={"Authorization": auth})
                response = connection.getresponse()
                if response.status != 200:
                    raise SystemExit(f"Capture failed: HTTP {response.status}")
                rows = csv.reader(io.StringIO(response.read().decode()))
                if next(rows, []) != ["seq", "boot_ms", "x_raw", "y_raw", "z_raw"]:
                    raise SystemExit("Unexpected field format")
                received = time.time()
                for row in rows:
                    seq, boot_ms, raw_x, raw_y, raw_z = map(int, row)
                    if seq < cursor or boot_ms < last_ms:
                        print("Sensor restarted")
                    elif seq > cursor:
                        print(f"Missing {seq - cursor} samples")
                    writer.writerow([received, seq, boot_ms, raw_x, raw_y, raw_z])
                    cursor, last_ms = seq + 1, boot_ms
                stream.flush()
            except (OSError, http.client.HTTPException) as error:
                print(f"Retrying: {error}")
            finally:
                connection.close()
            time.sleep(2)
    if not cursor:
        raise SystemExit("No samples received")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Record LIS2MDL samples from a trusted V4 over local HTTP")
    parser.add_argument("host")
    parser.add_argument("output", type=Path)
    parser.add_argument("--seconds", type=int, default=300)
    args = parser.parse_args()
    capture(args.host, args.seconds, args.output)
