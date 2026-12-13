# BCA182 PROJECT 2  
## Board and MQTT Verification Report

**Group:** Wolves  
**Board:** RT-Spark  
**MQTT Broker:** Mosquitto running on a laptop  
**Broker Port:** 1883  

---

## 1. Overview

This project evaluated the operation, reliability, command handling, sensor response, and MQTT communication of the RT-Spark embedded system developed by Group Wolves. The board communicated with a Mosquitto MQTT broker running on a laptop through port 1883.

Verification focused on periodic telemetry transmission, local sensor alerts, remote actuator commands, command authorization, local-versus-remote control behavior, MQTT and Wi-Fi reconnection, malformed command handling, retained status and Last Will behavior, sensor responses, and long-duration operation.

A total of thirteen major verification tests were performed. All thirteen tests produced the expected functional behavior and were marked as passed. A known hardware issue was observed with the humidity sensor, which continuously reported approximately 99.99% RH during the long-duration test.

---

## 2. Test Environment

The verification was performed using the following setup:

| Component | Configuration |
|---|---|
| Embedded board | RT-Spark |
| Group | Wolves |
| MQTT broker | Mosquitto |
| Broker location | Laptop |
| MQTT port | 1883 |
| Telemetry interval | Approximately 5 seconds |
| Communication | Wi-Fi and MQTT |
| Test duration | Up to 32.75 minutes |
| Tested outputs | Indicator LED and buzzer |
| Tested sensor responses | Humidity, temperature, light/proximity, tilt, and motion |
| Command format | MQTT commands using structured payloads |

The board published sensor telemetry through MQTT while also processing local events and remote commands.

---

## 3. Verification Procedure

The system was tested by observing the serial monitor, MQTT broker messages, command acknowledgements, actuator states, and sensor telemetry.

The main tests included the following:

1. Verify that telemetry was transmitted approximately every five seconds.
2. Trigger a humidity alert and verify that the local alert was raised.
3. Send repeated indicator ON and OFF commands and compare the requested state with the actual LED state returned in the acknowledgement.
4. Verify remote buzzer control.
5. Test rejection of commands containing an invalid authentication key.
6. Verify that a recent local button action prevented conflicting remote control.
7. Send a remote command while a local alert was active and verify that the acknowledgement represented the actual device state.
8. Stop and restart the MQTT broker and observe whether the board continued sensing and reconnected without resetting.
9. Maintain a broker outage for approximately three minutes and verify Wi-Fi rejoining followed by MQTT reconnection.
10. Test light, proximity, motion, tilt, shake, and temperature responses.
11. Test invalid values and malformed JSON.
12. Verify retained status and MQTT Last Will behavior.
13. Perform an extended continuous-operation test and inspect the message sequence for gaps.

---

## 4. Verification Matrix

| No. | Test | Expected Result | Actual Result | Result |
|---:|---|---|---|---|
| 1 | Telemetry over MQTT | Message approximately every 5 s | Messages arrived approximately every 5 s | Pass |
| 2 | Local alert using humidity 99.99% against 85% limit | Local alert raised | `ALERT raised: HUMID HIGH` | Pass |
| 3 | Indicator ON/OFF for 10 commands | All commands accepted and acknowledgement matches actual LED state | 10 of 10 matched | Pass |
| 4 | Buzzer ON | Command accepted and acknowledgement reports buzzer ON | Buzzer ON acknowledgement received; approximately 95 ms | Pass |
| 5 | Wrong authentication key | Reject command without changing device state | Rejected as `unauthorized`; approximately 15 ms | Pass |
| 6 | Button press followed by command within 5 s | Remote command rejected | Rejected as `local_lock`; approximately 17 ms | Pass |
| 7 | Command during local alert | Acknowledgement reports actual device state | Command processed while acknowledgement showed buzzer OFF and active `HUMID HIGH` alert | Pass |
| 8 | MQTT broker stopped and restarted | Sensors continue operating and MQTT reconnects without board reset | Connection lost at approximately 136 s and restored at approximately 172 s | Pass |
| 9 | Broker unavailable for approximately 3 min | Board rejoins Wi-Fi and reconnects to MQTT | Wi-Fi returned online followed by MQTT connection | Pass |
| 10 | Light, tilt/shake, and temperature response | Sensor values should change according to stimulus | 710 lux under flashlight; obstruction alert; motion became 1 during shake; temperature increased approximately 0.5°C | Pass |
| 11 | Unknown value and malformed JSON | Reject as `bad_value` and `malformed` | Both were rejected correctly at approximately 13 ms and 15 ms | Pass |
| 12 | MQTT Last Will and retained status | `online:false` following power loss and `online:true` following reconnect | Correct offline and online states observed | Pass |
| 13 | Extended operation | Approximately 360 messages over 30 minutes without gaps | 394 messages over 32.75 min, sequence 18–411, no sequence gaps | Pass |

All thirteen verification tests passed according to their expected functional behavior.

---

## 5. MQTT Telemetry Verification

The board was configured to send telemetry approximately once every five seconds. The MQTT logs showed sequential telemetry messages containing sensor and device information such as:

- sequence number;
- uptime;
- temperature;
- humidity;
- light level;
- proximity and infrared readings;
- acceleration;
- gyroscope measurements;
- motion state; and
- individual sensor status values.

During the extended run, 394 messages were recorded over approximately 32.75 minutes. Message sequence numbers progressed from 18 through 411 without gaps.

The telemetry timing was therefore consistent with the intended five-second publishing interval.

---

## 6. Local Alert Verification

The humidity alert threshold was set to 85%. The humidity sensor reported 99.99% RH, which exceeded the configured threshold.

The system correctly generated:

`ALERT raised: HUMID HIGH`

This demonstrated that the local alert logic was able to compare the measured sensor value with its configured limit and activate the corresponding alert condition.

However, because the humidity sensor remained at approximately 99.99% RH throughout testing, the alert only verifies the threshold-processing logic and should not be interpreted as proof that the humidity measurement itself was accurate.

---

## 7. Command-Response Testing

Ten indicator ON/OFF command trials were performed to evaluate command processing, acknowledgement accuracy, and response time.

| Trial | Command | Response Time (ms) | LED State in Acknowledgement | Result |
|---:|---|---:|---|---|
| 1 | Indicator ON | 95.41 | ON | Pass |
| 2 | Indicator OFF | 92.12 | OFF | Pass |
| 3 | Indicator ON | 94.66 | ON | Pass |
| 4 | Indicator OFF | 95.71 | OFF | Pass |
| 5 | Indicator ON | 94.88 | ON | Pass |
| 6 | Indicator OFF | 93.81 | OFF | Pass |
| 7 | Indicator ON | 94.22 | ON | Pass |
| 8 | Indicator OFF | 95.91 | OFF | Pass |
| 9 | Indicator ON | 98.16 | ON | Pass |
| 10 | Indicator OFF | 89.41 | OFF | Pass |

The summarized command-response results were:

- **Minimum response time:** approximately 89 ms
- **Median response time:** approximately 95 ms
- **Maximum response time:** approximately 98 ms
- **Successful trials:** 10/10
- **Success rate:** 100%

Every acknowledgement matched the actual requested indicator state. No incorrect LED acknowledgement was observed during the ten trials.

---

## 8. Command Authorization and Validation

The system was also tested against invalid and unauthorized commands.

When a command containing an incorrect key was transmitted, the board rejected it with an `unauthorized` response in approximately 15 ms. The actuator state remained unchanged.

A command containing an unsupported value was rejected using `bad_value`, while malformed JSON was rejected as `malformed`. The responses were observed at approximately 13 ms and 15 ms, respectively.

These results show that the command-processing mechanism performed input and authorization checks before allowing the requested action.

---

## 9. Local and Remote Control Priority

Local actions were tested against remote MQTT commands.

Following a physical button press, a remote command sent within the five-second local-control period was rejected with:

`local_lock`

The rejection occurred in approximately 17 ms.

This behavior demonstrated that a recent local operation could temporarily take priority over remote control.

The system was also tested while the humidity alert was active. The acknowledgement reflected the actual system state rather than simply reporting the requested remote state. In the recorded test, the acknowledgement indicated that the buzzer was OFF while the `HUMID HIGH` alert remained active.

This behavior is important because command acknowledgements should represent the real device state after command processing.

---

## 10. MQTT Broker Failure and Recovery

The Mosquitto broker was deliberately stopped to determine how the embedded system behaved during a communication failure.

The MQTT connection was observed to be lost at approximately 136 seconds. The board continued performing sensor-related operations instead of resetting.

After the broker was restarted, MQTT communication was restored at approximately 172 seconds.

The result demonstrated that a temporary broker outage did not require a complete board reset and that the board could recover its MQTT connection after the broker became available again.

---

## 11. Wi-Fi Reconnection Test

A longer broker/network interruption of approximately three minutes was also performed.

During testing, a Wi-Fi rejoin issue was initially identified. Evidence collected before the fix showed that the board scanned for networks while it was still connected and incorrectly reported that its own network was not found, preventing proper rejoining.

After correcting the network handling, the board successfully returned online through Wi-Fi and subsequently restored its MQTT connection.

A network ping performed following the correction showed communication with the board without packet loss in the recorded test.

The final verification therefore passed because the board was able to recover Wi-Fi communication and then restore MQTT connectivity.

---

## 12. Sensor Response Verification

Several physical sensor tests were conducted.

### 12.1 Light and Proximity

When a flashlight was directed at the light sensor, the reported light level reached approximately **710 lux**, demonstrating a clear sensor response.

Covering or obstructing the sensor also triggered the expected obstruction-related behavior.

### 12.2 Motion, Tilt, and Shake

The board was physically moved and shaken. During the test, the motion state changed to:

`motion = 1`

This verified that the inertial sensing logic detected significant physical movement.

### 12.3 Temperature

A temperature stimulus produced an observed increase of approximately **0.5°C**, showing that the temperature reading responded to environmental change.

During related testing, a button acknowledgement was also observed as expected.

---

## 13. Retained Status and MQTT Last Will

The MQTT online status mechanism was verified using retained messages and Last Will behavior.

During normal operation, the retained status showed:

`online:true`

After the board was powered off unexpectedly, the MQTT Last Will mechanism produced:

`online:false`

When the board reconnected, the retained status returned to:

`online:true`

This demonstrates that MQTT clients monitoring the system can determine whether the device is currently online or has disconnected unexpectedly.

---

## 14. Extended Reliability Test

The board was operated continuously for approximately **32.75 minutes**.

During the run:

- 394 MQTT telemetry messages were recorded;
- the sequence numbers progressed from 18 to 411;
- no sequence gaps were identified;
- sensor data continued to be transmitted; and
- no system reset was observed as part of the continuous run.

At an approximately five-second telemetry interval, the observed message count was consistent with the expected publishing behavior.

The result supports the short-term operational stability of the telemetry and MQTT communication functions under the conditions of the test.

---

## 15. Problems Encountered and Corrective Actions

Several issues were identified during verification.

The main communication issue involved Wi-Fi rejoining. Before the correction, the board attempted network scanning while still connected and could report that the expected network could not be found. Following the network-handling correction, Wi-Fi rejoining and MQTT reconnection were successfully demonstrated.

During the shake test, the USB connection was also physically disturbed. The serial monitor temporarily disconnected and later reconnected. The available evidence indicated that this event was caused by the USB cable movement rather than a board firmware crash.

These observations were retained as supporting evidence because they document problems encountered during testing and the difference between communication or physical connection issues and actual embedded-system failure.

---

## 16. Known Issue: Humidity Sensor

The primary unresolved issue is the humidity measurement.

The AHT10 humidity sensor reported approximately:

`99.99 %RH`

throughout all 394 telemetry messages in the extended test. An earlier session reportedly showed values near 98% RH.

Although the system continued to report `aht10_ok:true`, the nearly constant extreme humidity value suggests that the sensor may be saturated, faulty, improperly exposed, or otherwise unable to provide reliable humidity measurements in the current setup.

Because of this issue, the humidity value should not currently be considered a reliable environmental measurement.

However, the abnormal reading provided a usable condition for verifying that the alert-processing logic correctly detected a value above the configured 85% threshold.

The humidity sensor should be inspected, compared against a known reference sensor, and replaced if necessary before relying on humidity measurements in actual operation.

---

## 17. Discussion

The verification results demonstrate that the RT-Spark system successfully performed the major board and MQTT functions evaluated in the project.

MQTT telemetry was transmitted at approximately five-second intervals, command acknowledgements accurately represented actuator states, and all ten indicator command trials passed. Command response time remained below 100 ms in all ten indicator trials, ranging from approximately 89 ms to 98 ms.

The system also handled unauthorized, malformed, and invalid commands correctly. Local input priority was enforced through the `local_lock` response, while acknowledgements generated during an active alert reflected the real device state.

Communication recovery was successfully demonstrated through MQTT broker restart and longer Wi-Fi/MQTT reconnection testing. The board continued sensing during MQTT interruption and restored connectivity without requiring a reset during the verified test.

The sensor tests demonstrated responses to light, obstruction, movement, shaking, and temperature change. MQTT retained messages and Last Will behavior also correctly communicated online and offline states.

The extended run produced 394 sequential telemetry messages without sequence gaps. This provided additional evidence of stable short-duration operation.

The primary limitation observed was the abnormal humidity reading. Therefore, while the humidity alert logic was successfully tested, the humidity sensing hardware requires further investigation.

---

## 18. Conclusion

The BCA182 Project 2 board and MQTT verification successfully demonstrated the required functional behavior of the Group Wolves RT-Spark system. All thirteen items in the verification matrix passed based on the recorded evidence.

The board successfully transmitted MQTT telemetry, processed authenticated commands, controlled the indicator and buzzer, rejected invalid commands, prioritized local control when necessary, recovered from broker and Wi-Fi interruptions, detected physical sensor changes, maintained MQTT status information, and operated continuously during the extended test.

The ten indicator command-response trials achieved a 100% pass rate, with response times ranging from approximately 89 ms to 98 ms and a median of approximately 95 ms. The extended telemetry test recorded 394 sequential messages over approximately 32.75 minutes without sequence gaps.

The main unresolved issue is the AHT10 humidity sensor, which remained at approximately 99.99% RH during the extended run and is suspected to be saturated or faulty. This hardware issue should be investigated before humidity measurements are considered reliable.

Overall, the verification results show that the board, MQTT communication, command-processing logic, reconnection mechanisms, actuator control, and tested sensor-response functions operated according to the expected behavior under the conditions of this project.

---

## 19. Evidence Appendix

The following evidence files were collected during verification:

- **Figure 1.** Mosquitto telemetry log showing approximately five-second transmissions.
- **Figure 2.** Serial output showing `HUMID HIGH` alert.
- **Figure 3.** Ten command-response trials showing minimum, median, and maximum response times.
- **Figure 4.** Buzzer ON command and acknowledgement.
- **Figure 5.** Wrong-key command rejected as `unauthorized`.
- **Figure 6.** Remote command rejected as `local_lock` after button input.
- **Figure 7.** Command acknowledgement during active humidity alert.
- **Figures 8A–8C.** MQTT broker loss and successful reconnection.
- **Figures 9A–9C.** Wi-Fi rejoin issue observed before correction.
- **Figure 10.** Successful board ping following network correction.
- **Figures 11A–11F.** Extended broker outage, Wi-Fi recovery, and MQTT reconnection.
- **Figure 12A.** Light sensor reaching approximately 710 lux under flashlight.
- **Figure 12B.** Obstruction sensor response.
- **Figure 13.** Motion detection during tilt/shake test.
- **Figure 14.** Serial monitor reconnection following USB cable disturbance.
- **Figure 15.** Temperature increase and button acknowledgement.
- **Figure 16.** Unsupported command value rejected as `bad_value`.
- **Figure 17.** Malformed JSON rejected as `malformed`.
- **Figure 18A.** Retained MQTT status showing `online:true`.
- **Figure 18B.** MQTT Last Will showing `online:false` followed by `online:true`.
- **Figure 19.** Extended-run MQTT log containing 394 sequential telemetry messages.
