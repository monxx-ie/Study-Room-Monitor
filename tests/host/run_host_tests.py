#!/usr/bin/env python3
"""PC tests for the MQTT client and command logic (no board needed).

Builds src/mqtt_client.c + src/app_json.c with gcc (-DHOST_TEST), runs them as a
fake board against a tiny test broker, and checks telemetry, status, commands,
acknowledgments, rejection cases, the last will, and the response-time tool.

  python3 tests/host/run_host_tests.py
"""
import json
import os
import signal
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.path.insert(0, HERE)
from mini_broker import MiniBroker  # noqa: E402
from mqtt_lite import MqttLite, MqttError  # noqa: E402
import cmd_trials  # noqa: E402

PORT = 18830
BASE = "bca182/group1"
EXE = os.path.join("/tmp", "host_device_test")
fails = []


def check(name, cond, detail=""):
    print(("PASS  " if cond else "FAIL  ") + name + ((" -- " + str(detail)) if (detail and not cond) else ""))
    if not cond:
        fails.append(name)


def build():
    cmd = ["gcc", "-std=gnu99", "-DHOST_TEST", "-Wall", "-Wextra", "-Werror",
           "-I", os.path.join(ROOT, "include"), os.path.join(ROOT, "src", "app_json.c"),
           os.path.join(ROOT, "src", "mqtt_client.c"), os.path.join(HERE, "host_device.c"), "-o", EXE]
    r = subprocess.run(cmd, capture_output=True, text=True)
    check("C code compiles with -Wall -Wextra -Werror", r.returncode == 0, r.stderr[:800])
    return r.returncode == 0


def drain(cl, secs):
    out, end = [], time.monotonic() + secs
    while time.monotonic() < end:
        m = cl.wait_message(max(0.05, end - time.monotonic()))
        if m:
            out.append(m)
    return out


def send_cmd(cl, kind, payload, expect_id, wait=2.0):
    cl.publish(BASE + "/cmd/" + kind, payload)
    end = time.monotonic() + wait
    while time.monotonic() < end:
        m = cl.wait_message(max(0.05, end - time.monotonic()))
        if m and m[0] == BASE + "/ack":
            try:
                b = json.loads(m[1])
            except ValueError:
                check("ack is valid JSON", False, m[1])
                return None
            if b.get("command_id") == expect_id:
                return b
    return None


def main():
    if not build():
        return 1
    broker = MiniBroker(PORT, user="studyroom", password="secret")

    # wrong password is refused
    r = subprocess.run([EXE, "127.0.0.1", str(PORT), "studyroom", "WRONG", "1"], capture_output=True, text=True)
    check("wrong broker password is refused (open returns -6)", r.returncode == 16, r.stdout + str(r.returncode))

    dev = subprocess.Popen([EXE, "127.0.0.1", str(PORT), "studyroom", "secret", "30"], stdout=subprocess.PIPE, text=True)
    time.sleep(0.5)
    cl = MqttLite("127.0.0.1", PORT, "tester", "studyroom", "secret")
    for t in ("telemetry", "status", "ack"):
        cl.subscribe(BASE + "/" + t)
    cl.subscribe(BASE + "/test/lock")

    msgs = drain(cl, 5.5)
    st = [json.loads(p) for t, p in msgs if t == BASE + "/status"]
    check("retained status delivered on subscribe, online=true", bool(st) and st[0].get("online") is True, st[:1])
    tel = [json.loads(p) for t, p in msgs if t == BASE + "/telemetry"]
    check("telemetry arrives about once per second (5 s window)", 4 <= len(tel) <= 6, len(tel))
    if tel:
        t0 = tel[0]
        need = ["device_id", "seq", "uptime_s", "temperature_c", "humidity_pct", "light_lux", "proximity", "ir",
                "accel_x_mg", "accel_y_mg", "accel_z_mg", "accel_mag_mg", "gyro_x_dps", "gyro_y_dps",
                "gyro_z_dps", "motion", "aht10_ok", "ap3216c_ok", "icm20608_ok"]
        check("telemetry has every field", all(k in t0 for k in need), [k for k in need if k not in t0])
        check("negative temperature and units formatted", t0.get("temperature_c") == -1.05 and t0.get("light_lux") == 123.45
              and t0.get("gyro_x_dps") == -1.5, t0)
        seqs = [t["seq"] for t in tel]
        check("seq increases by 1", seqs == list(range(seqs[0], seqs[0] + len(seqs))), seqs)
        bad = [t for t in tel if t["seq"] == 3]
        check("failed sensor read: no fake values, flag false",
              bool(bad) and "temperature_c" not in bad[0] and bad[0]["aht10_ok"] is False and "light_lux" in bad[0], bad)

    key = "test-key"
    a = send_cmd(cl, "indicator", json.dumps({"command_id": "c1", "mode": "ON", "key": key}), "c1")
    check("valid LED ON accepted, actual LED ON", bool(a) and a["result"] == "accepted" and a["led"] == "ON"
          and a["led_mode"] == "ON", a)
    a = send_cmd(cl, "buzzer", json.dumps({"command_id": "c2", "state": "on", "key": key}), "c2")
    check("valid buzzer ON (lowercase value) accepted, actual buzzer ON", bool(a) and a["result"] == "accepted"
          and a["buzzer"] == "ON", a)
    a = send_cmd(cl, "buzzer", json.dumps({"command_id": "c3", "state": "OFF", "key": key}), "c3")
    check("buzzer OFF accepted", bool(a) and a["result"] == "accepted" and a["buzzer"] == "OFF", a)
    a = send_cmd(cl, "indicator", json.dumps({"command_id": "c4", "mode": "AUTO", "key": key}), "c4")
    check("LED AUTO accepted, LED back OFF", bool(a) and a["result"] == "accepted" and a["led"] == "OFF"
          and a["led_mode"] == "AUTO", a)

    a = send_cmd(cl, "indicator", json.dumps({"command_id": "r1", "mode": "BLINK", "key": key}), "r1")
    check("unknown mode rejected: bad_value", bool(a) and a["result"] == "rejected" and a["reason"] == "bad_value", a)
    a = send_cmd(cl, "indicator", json.dumps({"command_id": "r2", "mode": "ON"}), "r2")
    check("missing key rejected: unauthorized, LED unchanged", bool(a) and a["reason"] == "unauthorized"
          and a["led"] == "OFF", a)
    a = send_cmd(cl, "indicator", json.dumps({"command_id": "r3", "mode": "ON", "key": "wrong"}), "r3")
    check("wrong key rejected: unauthorized", bool(a) and a["reason"] == "unauthorized", a)
    a = send_cmd(cl, "indicator", "this is not json", "")
    check("malformed payload rejected: malformed", bool(a) and a["reason"] == "malformed", a)
    a = send_cmd(cl, "indicator", json.dumps({"mode": "ON", "key": key}), "")
    check("missing command_id rejected: malformed", bool(a) and a["reason"] == "malformed", a)
    a = send_cmd(cl, "buzzer", '{"command_id":"r4\\"x","state":"ON","key":"%s"}' % key, "")
    check("quote/backslash in command_id rejected (no JSON injection)", bool(a) and a["reason"] == "malformed", a)
    a = send_cmd(cl, "indicator", json.dumps({"command_id": "c5", "mode": "ON", "key": key, "mode2": "x"}), "c5")
    check("extra unknown fields ignored", bool(a) and a["result"] == "accepted", a)

    cl.publish(BASE + "/test/lock", "1")
    time.sleep(0.3)
    a = send_cmd(cl, "indicator", json.dumps({"command_id": "l1", "mode": "OFF", "key": key}), "l1")
    check("button lock active: remote command rejected local_lock, LED unchanged", bool(a)
          and a["reason"] == "local_lock" and a["led"] == "ON", a)
    cl.publish(BASE + "/test/lock", "0")
    time.sleep(0.3)
    a = send_cmd(cl, "indicator", json.dumps({"command_id": "l2", "mode": "OFF", "key": key}), "l2")
    check("after the lock ends the command is accepted", bool(a) and a["result"] == "accepted" and a["led"] == "OFF", a)

    drain(cl, 0.3)
    cl.close()
    rows = cmd_trials.run_trials("127.0.0.1", PORT, "studyroom", "secret", "group1", key, 10, 0.2, 3.0)
    times = [r["response_ms"] for r in rows if r["response_ms"] is not None]
    check("10 command-response trials all acked and passed", len(times) == 10 and all(r["pass"] for r in rows), rows)
    if times:
        print("      response times: min %.0f ms, max %.0f ms" % (min(times), max(times)))

    # last will: kill the board abruptly, the broker publishes offline
    watcher = MqttLite("127.0.0.1", PORT, "watcher", "studyroom", "secret")
    watcher.subscribe(BASE + "/status")
    time.sleep(0.3)
    drain(watcher, 0.4)
    dev.send_signal(signal.SIGKILL)
    m = None
    end = time.monotonic() + 3
    while time.monotonic() < end and m is None:
        x = watcher.wait_message(0.5)
        if x and x[0] == BASE + "/status" and json.loads(x[1]).get("online") is False:
            m = x
    check("abrupt disconnect: broker publishes the last will (online=false)", m is not None)
    watcher.close()
    broker.stop()

    print()
    print("%d check(s) failed" % len(fails) if fails else "all checks passed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
