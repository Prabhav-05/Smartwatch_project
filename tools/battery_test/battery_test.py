"""Battery-life test for the DIY smartwatch, run from a PC over Bluetooth.

The PC stands in for the phone (time, weather, battery, notifications) and
for the wearer (raise to wake, button browsing, steps) in a repeating 3-hour
cycle: 2 h worn and active, then 1 h resting. Every minute it asks the watch
for its power stats (PWR|) and appends them to a CSV.

usage: battery_test.py [--minutes N] [--tag NAME]
  --minutes N   stop after N minutes (default: run until the watch dies or
                you close the window)
  --tag NAME    label for the output files (default: v3)
Unplug the watch's USB first: on USB it charges and never sleeps.
"""
import argparse
import asyncio
import csv
import ctypes
import datetime as dt
import os
import random
import struct
import time

from bleak import BleakClient, BleakScanner

SERVICE = "4fafc201-1fb5-459e-8fcc-c5c9c331914b"
RX = "beb5483e-36e1-4688-b7f5-ea07361b26a8"   # phone -> watch (write)
TX = "c0b8e722-1d54-47b2-859a-1dc4638794c4"   # watch -> phone (notify)
OUT_DIR = os.path.dirname(os.path.abspath(__file__))

ACTIVE_S, REST_S = 2 * 3600, 1 * 3600         # one cycle = 3 h
STATS_EVERY_S = 60

NOTIFS = [("WhatsApp", "Rahul: are we still on for cricket at 5?"),
          ("Gmail", "Your order has been shipped"),
          ("Messages", "OTP 482913 is your login code"),
          ("WhatsApp", "Mom: did you eat?"),
          ("Instagram", "priya liked your photo"),
          ("Telegram", "Class moved to room 4102")]


def now():
    return dt.datetime.now()


class Test:
    def __init__(self, tag, minutes):
        self.t0 = time.time()
        self.end = self.t0 + minutes * 60 if minutes else None
        stamp = now().strftime("%Y%m%d_%H%M")
        self.csv_path = os.path.join(OUT_DIR, f"{tag}_{stamp}.csv")
        self.log_path = os.path.join(OUT_DIR, f"{tag}_{stamp}.log")
        new = not os.path.exists(self.csv_path)
        self.csv_file = open(self.csv_path, "a", newline="")
        self.csv = csv.writer(self.csv_file)
        if new:
            self.csv.writerow(["time", "elapsed_h", "phase", "battery_mv", "battery_pct", "uptime_s",
                               "screen_on_s", "aod_min", "off_min", "loop_wakes", "conn_interval_ms",
                               "glances", "notifications"])
        self.log_file = open(self.log_path, "a", encoding="utf-8")
        self.last_uptime = None
        self.glances = 0
        self.notifications = 0
        self.connected = False

    def log(self, msg):
        line = f"{now():%Y-%m-%d %H:%M:%S}  [{(time.time() - self.t0) / 3600:6.2f} h]  {msg}"
        print(line, flush=True)
        self.log_file.write(line + "\n")
        self.log_file.flush()

    def phase(self):
        return "worn" if (time.time() - self.t0) % (ACTIVE_S + REST_S) < ACTIVE_S else "resting"

    def on_notify(self, _char, data: bytearray):
        if not data:
            return
        cmd = data[0]
        if cmd == 104 and len(data) >= 20:
            mv, pct, up, scr, aod, off, wakes, eff = struct.unpack_from("<HBIHHHIH", data, 1)
            if self.last_uptime is not None and up < self.last_uptime:
                self.log(f"WATCH REBOOTED (uptime {self.last_uptime}s -> {up}s)")
            self.last_uptime = up
            row = [f"{now():%Y-%m-%d %H:%M:%S}", f"{(time.time() - self.t0) / 3600:.3f}", self.phase(),
                   mv, "" if pct == 255 else pct, up, scr, aod, off, wakes, f"{eff * 1.25:.0f}",
                   self.glances, self.notifications]
            self.csv.writerow(row)
            self.csv_file.flush()
            self.log(f"battery {mv} mV {pct}% | up {up}s | screen on {scr}s aod {aod}m off {off}m"
                     f" | wakes {wakes} | link {eff * 1.25:.0f} ms")
        elif cmd == 100 and len(data) >= 3:
            self.log(f"watch battery report: {data[1]}% charging={data[2]}")

    async def write(self, client, msg):
        await client.write_gatt_char(RX, msg.encode("utf-8"), response=True)

    async def phone_sync(self, client):
        utc = int(time.time())
        offset = int(dt.datetime.now().astimezone().utcoffset().total_seconds())
        await self.write(client, f"TIME|{utc}|{offset}")
        await self.write(client, "BATT|76|0")
        await self.write(client, "WX|27|1|0|31|22|70|Partly cloudy|Hyderabad")

    async def session(self, client):
        """Run until disconnect or the end time. Schedules use absolute times,
        so a reconnect picks up where it left off."""
        await self.phone_sync(client)
        sched = {"stats": 0, "glance": time.time() + 60, "notif": time.time() + 120,
                 "browse": time.time() + 600, "steps": time.time() + 300,
                 "weather": time.time() + 1800, "phone_batt": time.time() + 1200,
                 "time": time.time() + 6 * 3600}
        while client.is_connected and (not self.end or time.time() < self.end):
            t = time.time()
            worn = self.phase() == "worn"
            if t >= sched["stats"]:
                sched["stats"] = t + STATS_EVERY_S
                await self.write(client, "PWR|")
            if worn and t >= sched["glance"]:
                sched["glance"] = t + random.uniform(300, 600)
                self.glances += 1
                await self.write(client, "SIM|raise")
            if worn and t >= sched["notif"]:
                sched["notif"] = t + random.uniform(600, 1200)
                app, text = random.choice(NOTIFS)
                self.notifications += 1
                await self.write(client, f"NOTIF|{app}|{text}")
            if worn and t >= sched["browse"]:
                sched["browse"] = t + random.uniform(2400, 3000)
                for cmd in ["SIM|raise", "SIM|press|top", "SIM|press|top", "SIM|press|top", "SIM|hold|bottom"]:
                    await self.write(client, cmd)
                    await asyncio.sleep(2.5)
            if worn and t >= sched["steps"]:
                sched["steps"] = t + 600
                await self.write(client, f"SIM|steps|{random.randint(150, 700)}")
            if t >= sched["weather"]:
                sched["weather"] = t + 1800
                await self.write(client, f"WX|{random.randint(24, 31)}|1|1|31|22|70|Partly cloudy|Hyderabad")
            if t >= sched["phone_batt"]:
                sched["phone_batt"] = t + 1200
                await self.write(client, f"BATT|{random.randint(40, 90)}|0")
            if t >= sched["time"]:
                sched["time"] = t + 6 * 3600
                await self.phone_sync(client)
            await asyncio.sleep(1)

    async def run(self):
        # Keep the PC awake (not the screen) while the test runs.
        ctypes.windll.kernel32.SetThreadExecutionState(0x80000000 | 0x00000001)
        self.log(f"battery test started, logging to {self.csv_path}")
        while not self.end or time.time() < self.end:
            dev = await BleakScanner.find_device_by_filter(
                lambda d, adv: SERVICE in [u.lower() for u in adv.service_uuids]
                or (adv.local_name or "").startswith("Prabhav"), timeout=20)
            if not dev:
                self.log("watch not found (asleep, out of range, or connected to the phone?) - retrying")
                await asyncio.sleep(10)
                continue
            try:
                async with BleakClient(dev, timeout=20) as client:
                    self.log(f"connected to {dev.address}")
                    await client.start_notify(TX, self.on_notify)
                    await self.session(client)
            except Exception as e:
                self.log(f"link lost: {type(e).__name__}: {e}")
            await asyncio.sleep(5)
        self.log("battery test finished")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--minutes", type=float, default=0)
    ap.add_argument("--tag", default="v3")
    a = ap.parse_args()
    asyncio.run(Test(a.tag, a.minutes).run())


if __name__ == "__main__":
    main()
