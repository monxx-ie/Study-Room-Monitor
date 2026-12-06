# Grafana Dashboard Evidence

Visualization and alerting deliverables for the Study Room Monitoring system (`Org: Wolves`, `Bucket: study_room`).

## What's Included
- **Dashboard Panels (`STUDY ROOM`):** Time-series visualizations queried via Flux from InfluxDB v2 (`measurement == "telemetry"`), covering the 30-minute board replay run (`run30.txt`, 401 total records):
  - **Gyroscope (dps):** Tracks `gyro_x_dps`, `gyro_y_dps`, and `gyro_z_dps`.
  - **Accelerometer (mg):** Tracks `accel_x_mg`, `accel_y_mg`, `accel_z_mg`, and `accel_mag_mg`.
  - **Environmental & Other Sensors:** Tracks remaining room telemetry metrics.
- **Alert Rule (`High Vibration Alert`):** Configured in Grafana Alerting against the `influxdb` data source (`alert1 / ALERT`) to monitor `accel_mag_mg` thresholds.

## Setup Summary
1. Connected Grafana (`http://localhost:3000`) to local InfluxDB v2 (`http://localhost:8086`) using **Flux** query language and API token authentication.
2. Verified data ingestion from `ingestion/replay_log.py` across the `2026-12-06 17:00` – `17:45` window.
3. Configured and verified the active threshold alert rule.
