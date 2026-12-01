#!/usr/bin/env python3
"""Command-response trials for the verification matrix.

Sends N commands to the board one at a time, waits for the acknowledgment
with the same command_id, and reports min / median / max response time.
The time covers: publish -> broker -> board -> output change -> ack -> broker -> here.

Example:
  python tools/cmd_trials.py --host 192.168.1.50 --user studyroom --password SECRET \
      --group group1 --key put-a-command-key-here --trials 10 --csv trials.csv
"""
import argparse
import csv
import json
import statistics
import sys
import time
import os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mqtt_lite import MqttLite  # noqa: E402


def run_trials(host, port, user, password, group, key, trials, gap, timeout):
    base = "bca182/%s" % group
    client = MqttLite(host, port, "trials-%d" % int(time.time()), user, password)
    client.subscribe(base + "/ack")
    time.sleep(0.3)
    rows = []
    for i in range(trials):
        cid = "t%d-%d" % (int(time.time()), i)
        mode = "ON" if i % 2 == 0 else "OFF"           # alternate so every command changes the LED
        cmd = {"command_id": cid, "mode": mode}
        if key:
            cmd["key"] = key
        t0 = time.perf_counter()
        client.publish(base + "/cmd/indicator", json.dumps(cmd))
        ack = None
        end = t0 + timeout
        while time.perf_counter() < end:
            msg = client.wait_message(end - time.perf_counter())
            if msg is None:
                break
            try:
                body = json.loads(msg[1])
            except ValueError:
                continue
            if body.get("command_id") == cid:
                ack = body
                break
        ms = (time.perf_counter() - t0) * 1000.0 if ack else None
        ok = bool(ack) and ack.get("result") == "accepted" and ack.get("led") == mode
        rows.append({"trial": i + 1, "command": "indicator " + mode, "response_ms": ms,
                     "result": ack.get("result") if ack else "no ack",
                     "actual_led": ack.get("led") if ack else "", "pass": ok})
        print("trial %2d  %-14s %s" % (i + 1, "indicator " + mode,
                                       ("%.0f ms, led=%s, %s" % (ms, ack.get("led"), ack.get("result")))
                                       if ack else "NO ACK"))
        time.sleep(gap)
    client.publish(base + "/cmd/indicator", json.dumps({"command_id": "end", "mode": "AUTO",
                                                         **({"key": key} if key else {})}))
    client.close()
    return rows


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", required=True)
    ap.add_argument("--port", type=int, default=1883)
    ap.add_argument("--user", default=None)
    ap.add_argument("--password", default=None)
    ap.add_argument("--group", default="group1")
    ap.add_argument("--key", default=None, help="CMD_KEY from secrets.h")
    ap.add_argument("--trials", type=int, default=10)
    ap.add_argument("--gap", type=float, default=1.5, help="seconds between trials")
    ap.add_argument("--timeout", type=float, default=5.0, help="seconds to wait for each ack")
    ap.add_argument("--csv", default=None)
    a = ap.parse_args()

    rows = run_trials(a.host, a.port, a.user, a.password, a.group, a.key, a.trials, a.gap, a.timeout)
    times = [r["response_ms"] for r in rows if r["response_ms"] is not None]
    print()
    print("trials: %d, acked: %d, passed: %d" % (len(rows), len(times), sum(r["pass"] for r in rows)))
    if times:
        print("min %.0f ms   median %.0f ms   max %.0f ms" % (min(times), statistics.median(times), max(times)))
    if a.csv:
        with open(a.csv, "w", newline="") as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
            w.writeheader()
            w.writerows(rows)
        print("saved", a.csv)
    return 0 if times and len(times) == len(rows) else 1


if __name__ == "__main__":
    sys.exit(main())
