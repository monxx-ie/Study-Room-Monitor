#ifndef SECRETS_H
#define SECRETS_H

/* Copy this file to include/secrets.h and fill in your own values.
 * secrets.h is git-ignored. Never commit real credentials. */

#define WIFI_SSID       "PLDTHOMEFIBRE_24G"
#define WIFI_PASSWORD   "$IsaganIMendozA13!$"

/* MQTT broker (the computer or server running Mosquitto). Must be reachable
 * from the Wi-Fi network the board joins. */
#define BROKER_HOST     "192.168.0.153"
#define BROKER_PORT     1883
#define BROKER_USER     "studyroom"          /* leave "" if the broker has no login */
#define BROKER_PASS     "1234578"

/* Names that keep topics unique between student groups:
 * topics are bca182/<GROUP_ID>/telemetry, status, ack, cmd/indicator, cmd/buzzer */
#define GROUP_ID        "Wolves"
#define DEVICE_ID       "Nasty Wolves"

/* Shared key every remote command must carry as "key". Commands without it
 * are rejected as "unauthorized". Remove this line to disable the check. */
#define CMD_KEY         "put-a-command-key-here"

#endif
