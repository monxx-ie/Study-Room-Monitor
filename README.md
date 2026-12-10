# BCA182 Project 2: Study Room Monitor

Logging, monitoring and controlling with the RT-Spark (Spark-1, STM32F407ZGT6).
STM32Cube HAL, FreeRTOS, PlatformIO. No Arduino.

The board watches a study room (temperature, humidity, light, proximity, motion), sends
the readings over MQTT, shows alerts on its LED, buzzer and LCD, and obeys remote commands.
A service on a computer saves the readings in InfluxDB and Grafana draws them.

```
RT-Spark --MQTT--> broker (Mosquitto) --> ingestion service --> InfluxDB --> Grafana
    ^                    |
    +---- commands ------+   (MQTT app or script publishes; the board answers on /ack)
```

## Status

| Part | State |
|---|---|
| Sensors, LCD, LEDs, buzzer, buttons, Wi-Fi (RW007 + lwIP), watchdog | Reused from Project 1, tested on the board there |
| MQTT client, telemetry, status, commands, acknowledgments | Built and verified on the board (`tests/host` + live Mosquitto tests) |
| Ingestion service and InfluxDB | Done (`ingestion/ingest.py`, `ingestion/replay_log.py`, schema & evidence in `ingestion/`) |
| Grafana dashboard and alerts | Done (replay data only, alert has not fired) |
| Verification matrix, 30-minute run, 10 response trials | Done on the board (394 messages in 32.75 min, min 89 / median 95 / max 98 ms) |

## Hardware (all onboard)

| Part | Pins / bus | Use |
|---|---|---|
| AHT10 | soft I2C bus B: SCL PE0, SDA PE1, 0x38 | temperature, humidity |
| AP3216C | soft I2C bus A: SCL PF1, SDA PF0, 0x1E | light (lux), proximity |
| ICM20608 | soft I2C bus A, 0x68 | acceleration, rotation, motion event |
| LCD ST7789 240x240 | FSMC bank 3 | live readings, alert, Wi-Fi state |
| Red LED PF12, green LED PF11, buzzer PB0 | GPIO | alerts and remote control |
| Buttons UP PC5, DOWN PC1, LEFT PC0, RIGHT PC4 | GPIO | local control |
| RW007 Wi-Fi | SPI2: CS PF10, INT PG11, RST PG15 | MQTT transport |
| USART1 over ST-Link | PA9, PA10, 115200 8N1 | diagnostics |

The full inventory (RTC, SPI flash, microSD, unused parts) is in the lab report.

## FreeRTOS tasks

| Task | Priority | Stack (words) | Job |
|---|---|---|---|
| rw007 | 3 | 640 | Wi-Fi module SPI pump |
| wdg | 3 | 384 | watchdog supervisor (resets if a task stops checking in) |
| sensor | 2 | 512 | reads the three sensors every 2 s, runs the alert rules, writes `status` |
| ui | 2 | 384 | buttons (20 ms), buzzer and LED output, remote overrides |
| net | 2 | 3072 | Wi-Fi join and recovery, lwIP, MQTT connection, telemetry, commands |
| lcd | 1 | 640 | display every 500 ms |
| log, blink | 1 | 512, 256 | serial status line, heartbeat |

Shared data: the latest readings live in `status.c` (copied inside a critical section);
the serial port is protected by a mutex; the output state is a few `volatile` flags written by
`ui` and the net task. A network fault only blocks the `net` task. Sensing, buttons and the
LCD keep running while Wi-Fi or the broker is down.

## MQTT

Topics are `bca182/<GROUP_ID>/...` (set `GROUP_ID` in `secrets.h` so groups do not collide).

| Direction | Topic | Content |
|---|---|---|
| board publishes | `bca182/<group>/telemetry` | every 5 s, see below |
| board publishes (retained) | `bca182/<group>/status` | output state, alert, sensor flags; on change and every 30 s. Last will: `{"device_id":"...","online":false}` |
| board publishes | `bca182/<group>/ack` | one per command |
| board subscribes | `bca182/<group>/cmd/indicator` | `{"command_id":"c1","mode":"ON","key":"..."}`, mode `AUTO`, `ON`, `OFF` |
| board subscribes | `bca182/<group>/cmd/buzzer` | `{"command_id":"c2","state":"ON","key":"..."}`, state `ON` (sounds 5 s, then stops) or `OFF` |

Telemetry example:

```json
{"device_id":"studyroom1","seq":17,"uptime_s":85,"temperature_c":29.41,"humidity_pct":68.20,
 "light_lux":123.45,"proximity":12,"ir":3,"accel_x_mg":-12,"accel_y_mg":30,"accel_z_mg":998,
 "accel_mag_mg":999,"gyro_x_dps":-1.5,"gyro_y_dps":0.7,"gyro_z_dps":0.0,"motion":false,
 "aht10_ok":true,"ap3216c_ok":true,"icm20608_ok":true}
```

- **Timestamps:** the board has no calendar time. It sends `uptime_s` and a `seq` counter that
  increases every 5 s period (also while offline), so **a gap in `seq` means lost samples**.
  The ingestion service stamps each message with its arrival time.
- A sensor that failed its last read has **no value fields** in the message and its `*_ok` flag is `false`.
  Nothing is invented.
- InfluxDB fields: every numeric field above, plus `motion` and the three `*_ok` flags;
  tag: `device_id`.

Acknowledgment example (reports the **actual** pin state, not the requested one):

```json
{"command_id":"c1","result":"accepted","reason":"","led_mode":"ON","led":"ON","buzzer":"OFF","alert":"","uptime_s":90}
```

Rejections: `"result":"rejected"` with `reason` = `malformed` (not JSON, missing `command_id` or
value), `bad_value` (unknown mode/state), `unauthorized` (missing or wrong `key`), `local_lock`
(a button was pressed in the last 5 s). Rejected commands change nothing.

## Who wins (priority rules)

1. **Local buttons.** Any press blocks remote commands for 5 s.
   DOWN acknowledges the alert and clears remote overrides (LED `AUTO`, buzzer off).
   LEFT cycles the LED mode AUTO, ON, OFF. RIGHT cancels a remote buzzer request. UP raises a test alert.
2. **Local sensor alert** (temperature, humidity, sensor fault, obstruction; thresholds in
   `include/monitor.h`). While it is active it drives the buzzer and light. A remote command is
   still accepted but shows only after the alert ends. The ack shows the real state.
3. **Remote command.**

## InfluxDB Schema (`ingestion/`)

The Python ingestion service (`ingestion/ingest.py`) subscribes to `bca182/<GROUP_ID>/#`, validates payloads and value ranges, attaches UTC arrival timestamps (`WritePrecision.MS`), checks for `seq` gaps, and writes to InfluxDB v2 (Organization: `Wolves`, Bucket: `study_room`).

| Measurement | Tags | Fields |
|---|---|---|
| `telemetry` | `device_id`, `group` | `temperature_c` (°C), `humidity_pct` (%RH), `light_lux` (lux), `proximity` (0–1023), `ir`, `accel_x_mg`, `accel_y_mg`, `accel_z_mg`, `accel_mag_mg` (mg), `gyro_x_dps`, `gyro_y_dps`, `gyro_z_dps` (dps), `motion` (bool), `motion_int` (0/1), `aht10_ok`, `ap3216c_ok`, `icm20608_ok` (bool), `seq`, `seq_gap`, `uptime_s` (s) |
| `device_status` | `device_id`, `group` | `online` (bool), `online_int` (0/1), `led_mode` (str), `led` (str), `led_int` (0/1), `buzzer` (str), `buzzer_int` (0/1), `alert` (str), `alert_active` (0/1), `commanded_led_mode` (str), `commanded_buzzer` (str), `uptime_s` (s) |
| `command_ack` | `group`, `result` | `command_id` (str), `result_str` (str), `accepted_int` (0/1), `reason` (str), `led_mode` (str), `led` (str), `led_int` (0/1), `buzzer` (str), `buzzer_int` (0/1), `alert` (str), `commanded_led_mode` (str), `commanded_buzzer` (str), `uptime_s` (s) |

Full ingestion documentation (including MQTT vs. InfluxDB outage behavior) and offline verification screenshots are in `ingestion/README.md` and `ingestion/evidence/`.

## Build and run

1. Install VS Code with PlatformIO. Connect the board to the **USB-DBG** port.
2. Copy `include/secrets.example.h` to `include/secrets.h` and fill in Wi-Fi, broker address
   and login, `GROUP_ID` and `CMD_KEY`. `secrets.h` is git-ignored. Never commit it.
3. `pio run`, then `pio run -t upload`, then `pio device monitor` (115200).
4. Expected log: `Wi-Fi join OK`, `IP ...`, `MQTT: connected, subscribed to ...`, then
   `MQTT: telemetry seq ... sent`.

### Broker (Mosquitto on the laptop, Windows)

```
mosquitto_passwd -c C:\mosquitto\passwd studyroom
```

`mosquitto.conf`:

```
listener 1883
allow_anonymous false
password_file C:\mosquitto\passwd
```

Allow port 1883 in the Windows firewall. The laptop and the board must be on the same network.
Use the laptop's IP as `BROKER_HOST`.

### Ingestion service and InfluxDB (Windows / Linux / macOS)

1. Start InfluxDB v2 (`influxd.exe`) on `http://localhost:8086` and create organization `Wolves`, bucket `study_room`, and an API token.
2. Install Python dependencies:
   ```bash
   pip install -r ingestion/requirements.txt
   ```
3. Copy `ingestion/.env.example` to `ingestion/.env` and fill in `MQTT_HOST`, `MQTT_PASSWORD`, and `INFLUX_TOKEN`. (`ingestion/.env` is git-ignored).
4. Start the live MQTT-to-InfluxDB ingestion service:
   ```bash
   cd ingestion
   python ingest.py
   ```
   *(Optional)* To replay the 30-minute board telemetry log (`394` messages) into InfluxDB for offline dashboard verification:
   ```bash
   cd ingestion
   python replay_log.py ../run30.txt
   ```

## Tests

- **PC tests (no board):** `python3 tests/host/run_host_tests.py` builds the real `mqtt_client.c` and
  `app_json.c` with gcc, runs them as a fake board against a test broker and checks telemetry, status,
  valid and rejected commands, the button lock, the last will and wrong broker passwords.
- **Response times:** `python tools/cmd_trials.py --host <broker> --user studyroom --password <pw> --group <GROUP_ID> --key <CMD_KEY> --trials 10 --csv trials.csv`
  prints min, median and max response time and saves a CSV.
- **Database replay test:** `python ingestion/replay_log.py run30.txt` validates and writes all 394 telemetry messages plus status and command acknowledgment records to InfluxDB.
- **By hand:** any MQTT app (MQTTX, MQTT Explorer) can publish the command payloads above.
- Board tests (sensors, concurrency, failure and recovery, 30-minute run) are recorded in the
  verification matrix in the report.

## Known limits

- Built from the Project 1 firmware. Unused Project 1 code is still in the tree (microphone and
  cry classifier, TLS/HTTP upload) but is not started. `audio_init()` is no longer called.
- The onboard AHT10 humidity sensor reads 99.99 %RH continuously during the 30-minute run (suspected saturated or faulty humidity element; temperature readings respond normally).
- MQTT is plain TCP (QoS 0, no TLS), so use it on a trusted network. The broker login and
  `CMD_KEY` keep strangers from controlling the board but are not encrypted.
- RTC, SPI flash and microSD are not used.

## Third-party code

| Part | Licence | Where |
|---|---|---|
| FreeRTOS kernel | MIT | `lib/FreeRTOS/` |
| lwIP 2.x (incl. contrib sys_arch) | BSD 3-clause | `src/lwip/`, `include/lwip_inc/` |
| mbedTLS 3.6.2 | Apache-2.0 | `src/mbedtls/` (from Project 1, not used here) |
| RT-Thread RW007 package | Apache-2.0 | reference for the module protocol; `src/rw007.c` is our own implementation |
| ESPHome es8388 component | MIT | register settings, `src/es8388.c` (Project 1, not used here) |
| msyennna/rt-spark-edge-ai-consumer-product | classmate's repository | AP3216C must be read register by register, `src/ap3216c.c` |
| RT-Thread RT-Spark BSP README and earlier lab projects | | pin and timing knowledge for LCD, I2C devices, buttons |
| Project 1 (smart-baby-monitor) firmware | our own | starting point for this project |
| paho-mqtt, influxdb-client, python-dotenv | EPL-2.0 / MIT / BSD-3-Clause | Python packages used by `ingestion/` (`ingestion/requirements.txt`) |
