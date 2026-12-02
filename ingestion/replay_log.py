import os
import sys
import json
from datetime import datetime, timedelta, timezone
from dotenv import load_dotenv
from influxdb_client import InfluxDBClient, WritePrecision
from influxdb_client.client.write_api import SYNCHRONOUS

from ingest import (
    validate_and_build_telemetry,
    validate_and_build_status,
    validate_and_build_ack,
    last_commanded,
)

load_dotenv()

INFLUX_URL = os.getenv("INFLUX_URL", "http://localhost:8086")
INFLUX_TOKEN = os.getenv("INFLUX_TOKEN", "")
INFLUX_ORG = os.getenv("INFLUX_ORG", "Wolves")
INFLUX_BUCKET = os.getenv("INFLUX_BUCKET", "study_room")


def replay_file(filepath: str):
    if not os.path.exists(filepath):
        print(f"File not found: {filepath}")
        sys.exit(1)

    client = InfluxDBClient(url=INFLUX_URL, token=INFLUX_TOKEN, org=INFLUX_ORG)
    write_api = client.write_api(write_options=SYNCHRONOUS)

    raw_bytes = open(filepath, "rb").read()
    text = raw_bytes.decode("utf-16") if raw_bytes.startswith((b"\xff\xfe", b"\xfe\xff")) else raw_bytes.decode("utf-8", errors="ignore")
    lines = [line.strip() for line in text.splitlines() if line.strip()]

    print(f"Found {len(lines)} telemetry messages in {filepath}")

    now = datetime.now(timezone.utc)
    start_time = now - timedelta(seconds=len(lines) * 5)

    points = []
    for idx, line in enumerate(lines):
        # Format: bca182/Wolves/telemetry {...json...}
        parts = line.split(" ", 1)
        if len(parts) != 2:
            continue
        topic, raw_json = parts
        data = json.loads(raw_json)
        ts = start_time + timedelta(seconds=idx * 5)
        pt = validate_and_build_telemetry(data, ts)
        points.append(pt)

    # Also write the real status and ack messages captured by Person 1 during testing
    status_samples = [
        {"device_id": "Nasty Wolves", "online": True, "uptime_s": 263, "led_mode": "AUTO", "led": "OFF", "buzzer": "OFF", "alert": "", "aht10_ok": True, "ap3216c_ok": True, "icm20608_ok": True},
        {"device_id": "Nasty Wolves", "online": False},
        {"device_id": "Nasty Wolves", "online": True, "uptime_s": 35, "led_mode": "AUTO", "led": "ON", "buzzer": "OFF", "alert": "HUMID HIGH", "aht10_ok": True, "ap3216c_ok": True, "icm20608_ok": True},
    ]
    for i, s in enumerate(status_samples):
        points.append(validate_and_build_status(s, now - timedelta(minutes=10 - i * 3)))

    ack_samples = [
        {"command_id": "s1796114854", "result": "accepted", "reason": "", "led_mode": "AUTO", "led": "OFF", "buzzer": "ON", "alert": "", "uptime_s": 10},
        {"command_id": "s1796114712", "result": "accepted", "reason": "", "led_mode": "AUTO", "led": "ON", "buzzer": "OFF", "alert": "HUMID HIGH", "uptime_s": 278},
        {"command_id": "s1796114889", "result": "rejected", "reason": "unauthorized", "led_mode": "AUTO", "led": "OFF", "buzzer": "OFF", "alert": "", "uptime_s": 45},
        {"command_id": "s1796115293", "result": "rejected", "reason": "local_lock", "led_mode": "AUTO", "led": "OFF", "buzzer": "OFF", "alert": "", "uptime_s": 450},
    ]
    last_commanded["indicator"] = "ON"
    last_commanded["buzzer"] = "ON"
    for i, a in enumerate(ack_samples):
        points.append(validate_and_build_ack(a, now - timedelta(minutes=8 - i * 2)))

    write_api.write(bucket=INFLUX_BUCKET, org=INFLUX_ORG, record=points)
    print(f"Successfully wrote {len(points)} records into InfluxDB bucket '{INFLUX_BUCKET}'!")


if __name__ == "__main__":
    log_path = sys.argv[1] if len(sys.argv) > 1 else "../evidence/19_run30_telemetry_32min_394msgs.txt"
    replay_file(log_path)