#!/usr/bin/env python3
"""Capture local watch diagnostics; content and network ingestion are opt-in.

Examples:
  python tools/capture_debug_serial.py --port /dev/cu.usbmodem123 --seconds 20
  python tools/capture_debug_serial.py --output diagnostics/run.jsonl

No data is forwarded unless --ingest URL is explicitly supplied. Notification,
caller and media content is redacted unless --include-content is also supplied.
"""
import argparse
import json
import re
import time
import urllib.request
import urllib.parse
from pathlib import Path

SENSITIVE = {"message", "text", "title", "artist", "caller", "body", "payload", "content", "contact", "phone", "data"}


def redact(value):
    if isinstance(value, dict):
        return {key: "[redacted]" if str(key).lower() in SENSITIVE else redact(item) for key, item in value.items()}
    if isinstance(value, list):
        return [redact(item) for item in value]
    if isinstance(value, str):
        return redact_line(value)
    return value


def redact_line(line):
    return re.sub(r"(\[BLE\]\s+(?:RX|TX)[ :]+).*", r"\1[redacted]", line)


def find_port(explicit=None, available_ports=None):
    if explicit:
        return explicit
    if available_ports is None:
        from serial.tools import list_ports
        available_ports = list_ports.comports()
    ports = sorted({port.device for port in available_ports if port.vid is not None or "usb" in (port.hwid + port.description).lower()})
    if len(ports) != 1:
        raise SystemExit("Pass --port explicitly (no unique USB serial device found)")
    return ports[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port")
    parser.add_argument("--output", type=Path, default=Path("diagnostics/debug-capture.jsonl"))
    parser.add_argument("--seconds", type=float, default=0, help="0 captures until Ctrl+C")
    parser.add_argument("--include-content", action="store_true", help="Include potentially private notification/caller/media content")
    parser.add_argument("--ingest", help="Explicit optional HTTP(S) endpoint; disabled by default")
    args = parser.parse_args()
    if args.ingest:
        url = urllib.parse.urlparse(args.ingest)
        if url.scheme not in ("http", "https") or not url.netloc or url.username or url.password:
            parser.error("--ingest must be an HTTP(S) URL without embedded credentials")
    try:
        import serial
    except ImportError:
        raise SystemExit("Install pyserial first: pip install pyserial")
    port = find_port(args.port)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    started = time.monotonic()
    device = serial.Serial(port=None, baudrate=115200, timeout=0.5)
    device.port = port
    device.dtr = False
    device.rts = False
    with device, args.output.open("a", encoding="utf-8") as output:
        print(f"Capturing {port} to {args.output}; content {'included' if args.include_content else 'redacted'}")
        while not args.seconds or time.monotonic() - started < args.seconds:
            line = device.readline().decode("utf-8", errors="replace").strip()
            if not line:
                continue
            try:
                record = json.loads(line)
            except ValueError:
                record = {"line": line if args.include_content else redact_line(line)}
            if not args.include_content:
                record = redact(record)
            encoded = json.dumps(record, ensure_ascii=False)
            print(encoded)
            output.write(encoded + "\n")
            output.flush()
            if args.ingest:
                request = urllib.request.Request(args.ingest, data=encoded.encode("utf-8"), headers={"Content-Type": "application/json"})
                try:
                    urllib.request.urlopen(request, timeout=1).close()
                except Exception as error:
                    print(f"Optional ingest failed: {type(error).__name__}")


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
