#!/usr/bin/env python3
"""Send ONE command to the board and print its acknowledgment.

Examples (run from the project folder):
  python tools\\send_cmd.py --host 192.168.0.153 --user studyroom --password <BROKER_PASSWORD> --group Wolves --key <CMD_KEY> buzzer ON
  python tools\\send_cmd.py ... buzzer OFF
  python tools\\send_cmd.py ... indicator AUTO        (AUTO, ON or OFF)
  python tools\\send_cmd.py ... --bad-key buzzer ON   (must be rejected: unauthorized)
  python tools\\send_cmd.py ... --raw "not json" buzzer   (must be rejected: malformed)
"""
import argparse
import json
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mqtt_lite import MqttLite  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", required=True)
    ap.add_argument("--port", type=int, default=1883)
    ap.add_argument("--user", default=None)
    ap.add_argument("--password", default=None)
    ap.add_argument("--group", default="group1")
    ap.add_argument("--key", default=None, help="CMD_KEY from secrets.h")
    ap.add_argument("--bad-key", action="store_true", help="send a wrong key on purpose")
    ap.add_argument("--timeout", type=float, default=5.0)
    ap.add_argument("--raw", default=None,
                    help="send this exact text instead of a JSON command (e.g. to test malformed input); "
                         "prints the first acknowledgment that arrives")
    ap.add_argument("target", choices=["indicator", "buzzer"])
    ap.add_argument("value", nargs="?", default="", help="indicator: AUTO|ON|OFF   buzzer: ON|OFF")
    a = ap.parse_args()

    base = "bca182/%s" % a.group
    cid = "s%d" % int(time.time())
    cmd = {"command_id": cid}
    cmd["mode" if a.target == "indicator" else "state"] = a.value
    if a.bad_key:
        cmd["key"] = "wrong-key"
    elif a.key:
        cmd["key"] = a.key

    client = MqttLite(a.host, a.port, "send-%d" % int(time.time()), a.user, a.password)
    client.subscribe(base + "/ack")
    time.sleep(0.3)
    t0 = time.perf_counter()
    client.publish(base + "/cmd/" + a.target, a.raw if a.raw is not None else json.dumps(cmd))
    end = t0 + a.timeout
    ack = None
    while time.perf_counter() < end:
        msg = client.wait_message(end - time.perf_counter())
        if msg is None:
            break
        try:
            body = json.loads(msg[1])
        except ValueError:
            continue
        if a.raw is not None or body.get("command_id") == cid:
            ack = body                                  # raw mode: the board cannot echo an id
            break
    client.close()
    if ack is None:
        print("NO ACK within %.0f s" % a.timeout)
        return 1
    print("response: %.0f ms" % ((time.perf_counter() - t0) * 1000.0))
    print(json.dumps(ack, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
