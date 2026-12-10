# Grafana Dashboard Evidence

Visualization and alerting deliverables for the Study Room Monitoring system (`Org: Wolves`, `Bucket: study_room`).

## Replay Time Range
- **Window:** `2026-12-06 17:00:00` to `2026-12-06 17:45:00`
- **Dataset:** 30-minute board replay run (`run30.txt`, 401 total records) with re-assigned timestamps for verification.

## Implemented Panels (`STUDY ROOM`)
1. **Temperature & Humidity:** Tracks room environmental readings (`temperature_c` and `humidity_pct`).
2. **Ambient Light & Proximity:** Tracks `light_lux` and `proximity` from the AP3216C sensor.
3. **Accelerometer (mg):** Tracks `accel_x_mg`, `accel_y_mg`, `accel_z_mg`, and `accel_mag_mg`.
4. **Gyroscope (dps):** Tracks `gyro_x_dps`, `gyro_y_dps`, and `gyro_z_dps`.
5. **Commanded vs Actual State:** Displays `commanded_led_mode` versus actual `led_mode` transitions.
6. **Motion Events:** Tracks `motion_int` (0 = "No motion" [Green], 1 = "Motion" [Red]).
7. **Connectivity:** Displays board link state (`online_int`: 1 = Online, 0 = Offline) and the latest data received timestamp (`_time`).

## Alert Rule
- **Rule:** `High Vibration Alert` (`accel_mag_mg > 1200`).
- **Status / Outcome:** The alert has **not fired** during this evaluation window because the 30-minute recorded run was conducted with the board at rest (recorded values: 953–992 mg, below the 1200 mg threshold).

## Evidence Artifacts
- `alert.png`: Screenshot of the configured alert rule.
- `graf1.png`: First half of the dashboard panels.
- `graf2.png`: Second half of the dashboard panels.
