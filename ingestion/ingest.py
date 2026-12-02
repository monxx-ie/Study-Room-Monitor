import os
import sys
import json
import time
import logging
from datetime import datetime, timezone
from dotenv import load_dotenv
import paho.mqtt.client as mqtt
from influxdb_client import InfluxDBClient, Point, WritePrecision
from influxdb_client.client.write_api import SYNCHRONOUS

# Load environment variables from .env
load_dotenv()

MQTT_HOST = os.getenv("MQTT_HOST", "127.0.0.1")
MQTT_PORT = int(os.getenv("MQTT_PORT", "1883"))
MQTT_USER = os.getenv("MQTT_USER", "studyroom")
MQTT_PASSWORD = os.getenv("MQTT_PASSWORD", "")
MQTT_GROUP = os.getenv("MQTT_GROUP", "Wolves")

INFLUX_URL = os.getenv("INFLUX_URL", "http://localhost:8086")
INFLUX_TOKEN = os.getenv("INFLUX_TOKEN", "")
INFLUX_ORG = os.getenv("INFLUX_ORG", "Wolves")
INFLUX_BUCKET = os.getenv("INFLUX_BUCKET", "study_room")

TOPIC_TELEMETRY = f"bca182/{MQTT_GROUP}/telemetry"
TOPIC_STATUS = f"bca182/{MQTT_GROUP}/status"
TOPIC_ACK = f"bca182/{MQTT_GROUP}/ack"
TOPIC_CMD_IND = f"bca182/{MQTT_GROUP}/cmd/indicator"
TOPIC_CMD_BUZ = f"bca182/{MQTT_GROUP}/cmd/buzzer"

logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s [%(levelname)s] %(message)s",
    datefmt="%Y-%m-%d %H:%M:%S",
)
log = logging.getLogger("ingest")

# Track sequence number per device_id to detect missed samples
last_seq_by_device = {}
# Track last commanded states for "commanded vs actual output state" panel in Grafana
last_commanded = {"indicator": "AUTO", "buzzer": "OFF"}


def is_num(val):
    """Return True if val is an int or float (and not a bool)."""
    return isinstance(val, (int, float)) and not isinstance(val, bool)


def validate_and_build_telemetry(data: dict, ts: datetime):
    """
    Validate bca182/Wolves/telemetry payload and return an InfluxDB Point.
    Matches Person 1's firmware schema in README.md:
    If a sensor fails (*_ok == false), its value fields are omitted.
    """
    device_id = data.get("device_id")
    seq = data.get("seq")
    uptime_s = data.get("uptime_s")

    if not isinstance(device_id, str) or not device_id.strip():
        raise ValueError("Missing or invalid 'device_id'")
    if not isinstance(seq, int) or seq < 0:
        raise ValueError("Missing or invalid 'seq'")
    if not isinstance(uptime_s, int) or uptime_s < 0:
        raise ValueError("Missing or invalid 'uptime_s'")

    for flag in ("aht10_ok", "ap3216c_ok", "icm20608_ok"):
        if not isinstance(data.get(flag), bool):
            raise ValueError(f"Missing or non-boolean '{flag}'")

    # Calculate sequence gap
    prev_seq = last_seq_by_device.get(device_id)
    seq_gap = 0
    if prev_seq is not None and seq > prev_seq + 1:
        seq_gap = seq - prev_seq - 1
        log.warning(f"Sequence gap detected for '{device_id}': jumped from {prev_seq} to {seq} (lost {seq_gap})")
    last_seq_by_device[device_id] = seq

    point = (
        Point("telemetry")
        .tag("device_id", device_id)
        .tag("group", MQTT_GROUP)
        .field("seq", int(seq))
        .field("seq_gap", int(seq_gap))
        .field("uptime_s", int(uptime_s))
        .field("aht10_ok", bool(data["aht10_ok"]))
        .field("ap3216c_ok", bool(data["ap3216c_ok"]))
        .field("icm20608_ok", bool(data["icm20608_ok"]))
        .time(ts, WritePrecision.MS)
    )

    # AHT10 fields (present when aht10_ok is True)
    if "temperature_c" in data:
        tc = data["temperature_c"]
        if not is_num(tc) or not (-40.0 <= float(tc) <= 125.0):
            raise ValueError(f"Out-of-range temperature_c: {tc}")
        point.field("temperature_c", float(tc))

    if "humidity_pct" in data:
        rh = data["humidity_pct"]
        if not is_num(rh) or not (0.0 <= float(rh) <= 100.0):
            raise ValueError(f"Out-of-range humidity_pct: {rh}")
        point.field("humidity_pct", float(rh))

    # AP3216C fields (present when ap3216c_ok is True)
    if "light_lux" in data:
        lux = data["light_lux"]
        if not is_num(lux) or float(lux) < 0.0:
            raise ValueError(f"Invalid light_lux: {lux}")
        point.field("light_lux", float(lux))

    if "proximity" in data:
        prox = data["proximity"]
        if not isinstance(prox, int) or not (0 <= prox <= 1023):
            raise ValueError(f"Invalid proximity: {prox}")
        point.field("proximity", int(prox))

    if "ir" in data:
        ir = data["ir"]
        if not isinstance(ir, int) or ir < 0:
            raise ValueError(f"Invalid ir: {ir}")
        point.field("ir", int(ir))

    # ICM20608 fields (present when icm20608_ok is True)
    for int_field in ("accel_x_mg", "accel_y_mg", "accel_z_mg", "accel_mag_mg"):
        if int_field in data:
            val = data[int_field]
            if not is_num(val):
                raise ValueError(f"Invalid {int_field}: {val}")
            point.field(int_field, int(val))

    for float_field in ("gyro_x_dps", "gyro_y_dps", "gyro_z_dps"):
        if float_field in data:
            val = data[float_field]
            if not is_num(val):
                raise ValueError(f"Invalid {float_field}: {val}")
            point.field(float_field, float(val))

    if "motion" in data:
        mot = data["motion"]
        if not isinstance(mot, bool):
            raise ValueError(f"Invalid motion boolean: {mot}")
        point.field("motion", bool(mot))
        point.field("motion_int", 1 if mot else 0)  # Easy plotting in Grafana

    return point


def validate_and_build_status(data: dict, ts: datetime):
    """
    Validate bca182/Wolves/status payload (including Last Will offline payload).
    """
    device_id = data.get("device_id")
    online = data.get("online")

    if not isinstance(device_id, str) or not device_id.strip():
        raise ValueError("Missing or invalid 'device_id' in status")
    if not isinstance(online, bool):
        raise ValueError("Missing or non-boolean 'online' in status")

    point = (
        Point("device_status")
        .tag("device_id", device_id)
        .tag("group", MQTT_GROUP)
        .field("online", bool(online))
        .field("online_int", 1 if online else 0)
        .time(ts, WritePrecision.MS)
    )

    if "uptime_s" in data and isinstance(data["uptime_s"], int):
        point.field("uptime_s", int(data["uptime_s"]))
    if "led_mode" in data and isinstance(data["led_mode"], str):
        point.field("led_mode", data["led_mode"])
    if "led" in data and isinstance(data["led"], str):
        point.field("led", data["led"])
        point.field("led_int", 1 if data["led"] == "ON" else 0)
    if "buzzer" in data and isinstance(data["buzzer"], str):
        point.field("buzzer", data["buzzer"])
        point.field("buzzer_int", 1 if data["buzzer"] == "ON" else 0)
    if "alert" in data and isinstance(data["alert"], str):
        point.field("alert", data["alert"] if data["alert"] else "NONE")
        point.field("alert_active", 1 if data["alert"] else 0)

    for flag in ("aht10_ok", "ap3216c_ok", "icm20608_ok"):
        if flag in data and isinstance(data[flag], bool):
            point.field(flag, bool(data[flag]))

    # Include last commanded states so Grafana can easily compare Commanded vs Actual
    point.field("commanded_led_mode", last_commanded["indicator"])
    point.field("commanded_buzzer", last_commanded["buzzer"])

    return point


def validate_and_build_ack(data: dict, ts: datetime):
    """
    Validate bca182/Wolves/ack payload.
    Example: {"command_id":"s1796114854","result":"accepted","reason":"","led_mode":"AUTO","led":"OFF","buzzer":"ON","alert":"","uptime_s":10}
    """
    result = data.get("result")
    if result not in ("accepted", "rejected"):
        raise ValueError(f"Invalid ack 'result': {result}")

    cmd_id = str(data.get("command_id", ""))
    reason = str(data.get("reason", ""))
    led_mode = str(data.get("led_mode", ""))
    led = str(data.get("led", ""))
    buzzer = str(data.get("buzzer", ""))
    alert = str(data.get("alert", ""))
    uptime_s = int(data.get("uptime_s", 0)) if isinstance(data.get("uptime_s"), int) else 0

    point = (
        Point("command_ack")
        .tag("group", MQTT_GROUP)
        .tag("result", result)
        .field("command_id", cmd_id)
        .field("result_str", result)
        .field("accepted_int", 1 if result == "accepted" else 0)
        .field("reason", reason if reason else "none")
        .field("led_mode", led_mode)
        .field("led", led)
        .field("led_int", 1 if led == "ON" else 0)
        .field("buzzer", buzzer)
        .field("buzzer_int", 1 if buzzer == "ON" else 0)
        .field("alert", alert if alert else "NONE")
        .field("uptime_s", uptime_s)
        .field("commanded_led_mode", last_commanded["indicator"])
        .field("commanded_buzzer", last_commanded["buzzer"])
        .time(ts, WritePrecision.MS)
    )
    return point


class IngestionService:
    def __init__(self):
        if not INFLUX_TOKEN or "REPLACE" in INFLUX_TOKEN:
            log.error("INFLUX_TOKEN is missing! Please set it in ingestion/.env")
            sys.exit(1)

        self.influx_client = InfluxDBClient(
            url=INFLUX_URL, token=INFLUX_TOKEN, org=INFLUX_ORG, timeout=10_000
        )
        self.write_api = self.influx_client.write_api(write_options=SYNCHRONOUS)

        # Support both paho-mqtt v1.x and v2.x cleanly
        if hasattr(mqtt, "CallbackAPIVersion"):
            self.mqtt_client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
        else:
            self.mqtt_client = mqtt.Client()

        if MQTT_USER:
            self.mqtt_client.username_pw_set(MQTT_USER, MQTT_PASSWORD)

        self.mqtt_client.on_connect = self.on_connect
        self.mqtt_client.on_disconnect = self.on_disconnect
        self.mqtt_client.on_message = self.on_message
        self.mqtt_client.reconnect_delay_set(min_delay=1, max_delay=30)

    def write_point_with_retry(self, point: Point, desc: str):
        try:
            self.write_api.write(bucket=INFLUX_BUCKET, org=INFLUX_ORG, record=point)
            log.info(f"Wrote {desc} to InfluxDB bucket '{INFLUX_BUCKET}'")
        except Exception as e:
            log.error(f"InfluxDB write error for {desc}: {e}")

    def on_connect(self, client, userdata, flags, reason_code, properties=None):
        if reason_code == 0:
            log.info(f"Connected to MQTT broker at {MQTT_HOST}:{MQTT_PORT}")
            topics = [
                (TOPIC_TELEMETRY, 0),
                (TOPIC_STATUS, 0),
                (TOPIC_ACK, 0),
                (TOPIC_CMD_IND, 0),
                (TOPIC_CMD_BUZ, 0),
            ]
            client.subscribe(topics)
            log.info(f"Subscribed to: {[t[0] for t in topics]}")
        else:
            log.error(f"MQTT connect failed with code: {reason_code}")

    def on_disconnect(self, client, userdata, *args):
        log.warning("Disconnected from MQTT broker. Paho will automatically retry...")

    def on_message(self, client, userdata, msg):
        ts = datetime.now(timezone.utc)
        topic = msg.topic
        raw = msg.payload.decode("utf-8", errors="replace").strip()

        try:
            data = json.loads(raw)
            if not isinstance(data, dict):
                raise ValueError("JSON root must be an object")
        except Exception as e:
            log.warning(f"Rejected malformed JSON on {topic}: {raw!r} ({e})")
            return

        try:
            if topic == TOPIC_TELEMETRY:
                pt = validate_and_build_telemetry(data, ts)
                self.write_point_with_retry(
                    pt,
                    f"telemetry seq={data.get('seq')} temp={data.get('temperature_c')}C "
                    f"hum={data.get('humidity_pct')}% lux={data.get('light_lux')} "
                    f"prox={data.get('proximity')} motion={data.get('motion')}",
                )

            elif topic == TOPIC_STATUS:
                pt = validate_and_build_status(data, ts)
                self.write_point_with_retry(
                    pt,
                    f"status online={data.get('online')} led={data.get('led')} "
                    f"buzzer={data.get('buzzer')} alert={data.get('alert')!r}",
                )

            elif topic == TOPIC_ACK:
                pt = validate_and_build_ack(data, ts)
                self.write_point_with_retry(
                    pt,
                    f"ack id={data.get('command_id')} result={data.get('result')} "
                    f"reason={data.get('reason')!r} led={data.get('led')} buzzer={data.get('buzzer')}",
                )

            elif topic == TOPIC_CMD_IND:
                mode = data.get("mode")
                if isinstance(mode, str):
                    last_commanded["indicator"] = mode
                    log.info(f"Recorded requested indicator command: mode={mode}")

            elif topic == TOPIC_CMD_BUZ:
                state = data.get("state")
                if isinstance(state, str):
                    last_commanded["buzzer"] = state
                    log.info(f"Recorded requested buzzer command: state={state}")

        except ValueError as ve:
            log.warning(f"Validation failed on {topic}: {ve} | Payload: {raw}")
        except Exception as e:
            log.error(f"Unexpected error processing {topic}: {e}")

    def run(self):
        log.info(f"Starting Ingestion Service -> Broker {MQTT_HOST}:{MQTT_PORT} | InfluxDB {INFLUX_URL}")
        while True:
            try:
                self.mqtt_client.connect(MQTT_HOST, MQTT_PORT, keepalive=60)
                self.mqtt_client.loop_forever(retry_first_connection=True)
            except KeyboardInterrupt:
                log.info("Stopping Ingestion Service...")
                break
            except Exception as e:
                log.error(f"Broker connection error: {e}. Retrying in 5 seconds...")
                time.sleep(5)


if __name__ == "__main__":
    service = IngestionService()
    service.run()