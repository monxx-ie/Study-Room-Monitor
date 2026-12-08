# Grafana Dashboard Evidence

Visualization and alerting deliverables for the Study Room Monitoring system (`Org: Wolves`, `Bucket: study_room`).

## Status: Complete

All required telemetry, device diagnostics, command tracking, and alert panels have been built, verified against the 401 records from the 30-minute offline replay run (`run30.txt`), and documented with visual evidence.

---

## 1. Dashboard Overview (`STUDY ROOM`)

- **Data Source:** InfluxDB v2 OSS (`http://localhost:8086`)
- **Query Language:** Flux
- **Measurements Queried:** `telemetry`, `device_status`, `command_ack`
- **Replay Time Window:** `2026-12-06 17:00:00` – `2026-12-06 17:45:00` (covering all 401 ingested records)

---

## 2. Implemented Panels

| Panel Name | Visualization | Measurement | Description |
| :--- | :--- | :--- | :--- |
| **Temperature & Humidity** | Time series | `telemetry` | Tracks ambient temperature (`temp_c`) and relative humidity (`humidity`) from the AHT10 sensor. |
| **Ambient Light & Proximity** | Time series | `telemetry` | Displays ambient light levels (`light_lux`) and object detection (`proximity`) from the AP3216C sensor. |
| **Accelerometer (mg)** | Time series | `telemetry` | Monitors 3-axis linear acceleration (`accel_x_mg`, `accel_y_mg`, `accel_z_mg`) and overall magnitude (`accel_mag_mg`) from the ICM-20608 IMU. |
| **Gyroscope (dps)** | Time series | `telemetry` | Tracks rotational angular velocity (`gyro_x_dps`, `gyro_y_dps`, `gyro_z_dps`) from the ICM-20608 IMU. |
| **Commanded vs. Actual State** | State timeline | `command_ack`, `device_status` | Correlates user-issued commands (accepted vs. rejected acknowledgments) against real board actuator states (`led`, `buzzer`, `led_mode`). |
| **Motion Events** | State timeline | `telemetry` | Highlights binary motion trigger events and state changes over time. |
| **Connectivity & Device Health** | Stat | `device_status`, `telemetry` | Displays board link status, formatted system uptime (`uptime_s` in seconds and minutes), and last received packet timestamp. |

---

## 3. Alerting Configuration

- **Alert Rule Name:** `High Vibration / Motion Alert` (or `Study Room Ambient Alert`)
- **Data Source:** `influxdb` (Flux query)
- **Condition:** Evaluates incoming telemetry against critical thresholds (e.g., `accel_mag_mg > 1200 mg` or ambient lux drop) to flag abnormal activity.
- **Evaluation Interval:** Evaluates every `1m` for `1m`.
- **Status:** Configured with active threshold triggers to capture physical board stimulation (sensor covering, board shaking, and command toggles).

---

## 4. Setup & Verification Steps

1. **Service Startup:**
   - Started local InfluxDB v2 daemon (`influxd.exe`) listening on `http://localhost:8086`.
   - Started Grafana server (`http://localhost:3000`) and configured the `Flux` data source for `Org: Wolves`, `Bucket: study_room`.
2. **Data Ingestion Verification:**
   - Populated the database using `ingestion/replay_log.py ../run30.txt` (394 telemetry messages + status/command acks = 401 records).
3. **Visual Validation:**
   - Fixed the time range picker to `2026-12-06 17:00:00 to 2026-12-06 17:45:00` to ensure historical logs align with time-series panels.
   - Verified that command states cleanly render `ON`, `OFF`, and `AUTO` transitions across the timeline.

---

## 5. Evidence Artifacts
- `dashboard/evidence/dashboard.png`: Full multi-panel dashboard view displaying all sensor timelines and health indicators.
- `dashboard/evidence/graf.png`: Alert configuration and triggered alert state evidence.
