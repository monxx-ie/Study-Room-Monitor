# Study Room Monitor – InfluxDB Ingestion Service

This service (`ingestion/ingest.py`) connects to the Mosquitto MQTT broker, subscribes to all group `Wolves` topics (`bca182/Wolves/#`), validates incoming JSON payloads, attaches UTC arrival timestamps, checks for sequence gaps, and persists the time-series records into InfluxDB v2.

---

## 1. Prerequisites & Configuration

1. **InfluxDB v2 (Localhost):**
   - Start the local InfluxDB server (`influxd.exe`) listening on `http://localhost:8086`.
   - Create Organization: **`Wolves`**
   - Create Bucket: **`study_room`**
   - Generate an **API Token** with read/write access to `study_room`.

2. **Python Environment:**
   Install the required packages from the repository root:
   ```bash
   pip install -r ingestion/requirements.txt
   ```

3. **Credentials (`.env`):**
   Copy `ingestion/.env.example` to `ingestion/.env` and fill in your local credentials (`ingestion/.env` is git-ignored so secrets are never committed):
   ```env
   MQTT_HOST=192.168.0.153
   MQTT_PORT=1883
   MQTT_USER=studyroom
   MQTT_PASSWORD=<broker_password>
   MQTT_GROUP=Wolves

   INFLUX_URL=http://localhost:8086
   INFLUX_TOKEN=<your_influxdb_api_token>
   INFLUX_ORG=Wolves
   INFLUX_BUCKET=study_room
   ```

---

## 2. How to Start the Ingestion Service

### A. Live MQTT Ingestion (Used for Live Runs & Demo)
```bash
cd ingestion
python ingest.py
```
The service connects to `MQTT_HOST:MQTT_PORT`, subscribes to `bca182/Wolves/telemetry`, `bca182/Wolves/status`, `bca182/Wolves/ack`, and the command topics `bca182/Wolves/cmd/indicator` and `bca182/Wolves/cmd/buzzer`, and writes live validated points to InfluxDB in real time.

### B. Offline Replay / Schema Verification Only (`replay_log.py`)
> **Note (Not Live Readings):** `replay_log.py` is strictly an offline verification tool. It re-stamps the archived 30-minute board log (`run30.txt`, 394 messages) to the current time and inserts sample `device_status` and `command_ack` records to test the InfluxDB schema and Grafana queries without the physical board connected. **Do not present replayed records as live readings**—always use `ingest.py` for live data collection and the final demonstration.

```bash
cd ingestion
python replay_log.py ../run30.txt
```

---

## 3. Timestamp Generation, Validation, and Fault Handling

- **Timestamp Generation:** Because the STM32F407 board sends monotonic `uptime_s` and `seq` counters rather than wall-clock time, the ingestion service stamps each incoming message with the server's UTC arrival time (`datetime.now(timezone.utc)`) at millisecond precision (`WritePrecision.MS`).
- **Payload Validation:** Every message is checked for valid JSON structure, required identifiers (`device_id`, `seq`, `uptime_s`), boolean health flags (`aht10_ok`, `ap3216c_ok`, `icm20608_ok`), and physical sensor ranges (`temperature_c` in `[-40, 125]`, `humidity_pct` in `[0, 100]`, `proximity` in `[0, 1023]`, `light_lux >= 0`). Malformed payloads are rejected and logged without crashing the service.
- **Partial Readings on Sensor Faults:** If a sensor fails its read on the board, its `*_ok` flag is `false` and its numeric value fields are omitted. The ingestion script records the `false` health flag without fabricating values.
- **Sequence Gap Detection:** The service tracks the last seen `seq` per `device_id` and calculates `seq_gap` (`0` when continuous, `> 0` if samples were missed during a network drop).
- **Network Failure Recovery:** Paho MQTT is configured with automatic exponential backoff (`reconnect_delay_set(1, 30)`) wrapped in a connection retry loop. **MQTT outages recover automatically; writes made while InfluxDB is down are lost** (failed InfluxDB writes are caught and logged as errors without crashing the process, rather than buffered locally).

---

## 4. InfluxDB Schema

- **Organization:** `Wolves`
- **Bucket:** `study_room`

### Measurement 1: `telemetry`
- **Source Topic:** `bca182/Wolves/telemetry` (sampled every 5 s)
- **Tags:** `device_id` (`"Nasty Wolves"`), `group` (`"Wolves"`)

| Field | Type | Unit | Description |
|---|---|---|---|
| `temperature_c` | float | °C | AHT10 ambient temperature |
| `humidity_pct` | float | %RH | AHT10 relative humidity |
| `light_lux` | float | lux | AP3216C ambient light level |
| `proximity` | int | count (0–1023) | AP3216C proximity count |
| `ir` | int | count | AP3216C infrared reading |
| `accel_x_mg`, `accel_y_mg`, `accel_z_mg` | int | mg | ICM20608 3-axis acceleration |
| `accel_mag_mg` | int | mg | ICM20608 acceleration vector magnitude |
| `gyro_x_dps`, `gyro_y_dps`, `gyro_z_dps` | float | dps | ICM20608 3-axis angular velocity |
| `motion` | bool | bool | Motion/shake detected flag |
| `motion_int` | int | 0 or 1 | Numeric motion flag (`1` = motion detected) for Grafana plotting |
| `aht10_ok`, `ap3216c_ok`, `icm20608_ok` | bool | bool | Sensor health flags |
| `seq` | int | count | Monotonic packet sequence counter |
| `seq_gap` | int | count | Missed packets since previous message (`0` = no loss) |
| `uptime_s` | int | s | Board uptime in seconds |

### Measurement 2: `device_status`
- **Source Topic:** `bca182/Wolves/status` (published on state change, every 30 s, and via Last Will)
- **Tags:** `device_id` (`"Nasty Wolves"`), `group` (`"Wolves"`)

| Field | Type | Description |
|---|---|---|
| `online` / `online_int` | bool / int (1 or 0) | Device connectivity (`false`/`0` on Last Will disconnect) |
| `led_mode` | string | Active LED control mode (`"AUTO"`, `"ON"`, `"OFF"`) |
| `led` / `led_int` | string / int (1 or 0) | Actual physical LED pin state (`"ON"`/`1` or `"OFF"`/`0`) |
| `buzzer` / `buzzer_int` | string / int (1 or 0) | Actual physical buzzer state (`"ON"`/`1` or `"OFF"`/`0`) |
| `alert` / `alert_active` | string / int (1 or 0) | Active local alert string (`"NONE"`, `"HUMID HIGH"`, `"OBSTRUCTION"`, etc.) |
| `commanded_led_mode` | string | Most recent MQTT-commanded LED mode |
| `commanded_buzzer` | string | Most recent MQTT-commanded buzzer state |
| `uptime_s` | int | Board uptime in seconds |

### Measurement 3: `command_ack`
- **Source Topic:** `bca182/Wolves/ack` (published after every remote command)
- **Tags:** `group` (`"Wolves"`), `result` (`"accepted"` or `"rejected"`)

| Field | Type | Description |
|---|---|---|
| `command_id` | string | Unique ID of the command being acknowledged |
| `result_str` / `accepted_int` | string / int (1 or 0) | `"accepted"` (`1`) or `"rejected"` (`0`) |
| `reason` | string | Rejection reason (`"none"`, `"unauthorized"`, `"local_lock"`, `"bad_value"`, `"malformed"`) |
| `led_mode`, `led`, `buzzer`, `alert` | string | Actual resulting hardware state after command evaluation |
| `commanded_led_mode`, `commanded_buzzer` | string | Requested state vs. actual state comparison |
| `uptime_s` | int | Board uptime when command was processed |

---

## 5. Verification Evidence (Offline Replay Check)
Screenshots from the offline `replay_log.py` schema verification run are stored in `ingestion/evidence/`:
- `01_influxdb_telemetry_graph.png` – InfluxDB Data Explorer time-series plot of replayed `temperature_c`, `light_lux`, and `proximity`.
- `02_influxdb_telemetry_raw_records.png` – Raw timestamped `telemetry` records in InfluxDB (`device_id="Nasty Wolves"`).
- `03_influxdb_status_and_ack_records.png` – Stored `device_status` and `command_ack` records.
- `04_ingestion_terminal_output.png` – Terminal execution log confirming 401 replay records written to `study_room`.