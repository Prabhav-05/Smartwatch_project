#!/usr/bin/env python3
"""Capture ESP32 Serial JSON debug lines into the Cursor debug log + ingest."""
import glob
import json
import sys
import time
import urllib.request

INGEST = "http://127.0.0.1:7434/ingest/5a12a7f1-c134-4870-979b-3f61f6877253"
LOG_PATH = "/Users/prabhavuppoor/Downloads/Smartwatch project/.cursor/debug-12f26f.log"


def find_port():
    if len(sys.argv) > 1:
        return sys.argv[1]
    patterns = [
        "/dev/cu.usbmodem*",
        "/dev/cu.usbserial*",
        "/dev/cu.wchusbserial*",
        "/dev/cu.SLAB_USBtoUART*",
        "/dev/cu.usb*",
    ]
    ports = []
    for p in patterns:
        ports.extend(glob.glob(p))
    ports = sorted(set(ports))
    if not ports:
        print("No serial port found. Close Arduino Serial Monitor and pass the port.")
        sys.exit(1)
    return ports[0]


def main():
    try:
        import serial
    except ImportError:
        print("Need pyserial: python3 -m pip install pyserial")
        sys.exit(1)

    port = find_port()
    print(f"Listening on {port} at 115200. Press Ctrl+C to stop.")
    ser = serial.Serial(port, 115200, timeout=1)
    time.sleep(0.2)
    while True:
        raw = ser.readline()
        if not raw:
            continue
        try:
            line = raw.decode("utf-8", errors="replace").strip()
        except Exception:
            continue
        if not line:
            continue
        print(line)
        if not line.startswith("{") or "12f26f" not in line:
            continue
        try:
            obj = json.loads(line)
        except json.JSONDecodeError:
            continue
        obj.setdefault("sessionId", "12f26f")
        payload = json.dumps(obj).encode("utf-8")
        with open(LOG_PATH, "a") as f:
            f.write(payload.decode("utf-8") + "\n")
        req = urllib.request.Request(
            INGEST,
            data=payload,
            headers={
                "Content-Type": "application/json",
                "X-Debug-Session-Id": "12f26f",
            },
        )
        try:
            urllib.request.urlopen(req, timeout=1).read()
        except Exception:
            pass


if __name__ == "__main__":
    main()
