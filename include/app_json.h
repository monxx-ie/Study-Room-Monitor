#ifndef APP_JSON_H
#define APP_JSON_H

#include <stddef.h>
#include <stdint.h>
#include "status.h"
#include "ctrl.h"

/* JSON building and command handling. No FreeRTOS or hardware calls here
 * (only through ctrl.h and app_delay_ms), so it is also tested on a PC
 * (tests/host). */

typedef enum { CMD_NONE = 0, CMD_INDICATOR = 1, CMD_BUZZER = 2 } cmd_kind_t;

typedef struct {
    char       id[24];   /* command_id, filled whenever it could be read */
    cmd_kind_t kind;
    int        value;    /* indicator: ctrl_led_mode_t; buzzer: 1 = on, 0 = off */
} cmd_t;

/* Reads the string or bare-token value of "key" from a flat JSON object.
 * Returns 0 and fills out, or -1 (missing, too long, or unsafe characters). */
int json_get_str(const char *js, const char *key, char *out, size_t n);

/* Validates one command payload. Returns NULL when valid, otherwise a short
 * reason: "malformed", "unauthorized", "bad_value". key_required may be NULL
 * (no key check). */
const char *cmd_parse(cmd_kind_t kind, const char *payload, const char *key_required, cmd_t *out);

/* Validates, applies and builds the acknowledgment JSON for one command.
 * The ack reports the actual output state read back after a short delay.
 * Returns the ack length (>0) or -1 when it did not fit. */
int app_handle_command(cmd_kind_t kind, const char *payload, const char *key_required,
                       char *ack, size_t ack_n, uint32_t uptime_s);

/* Supplied by the caller: vTaskDelay on the board, usleep on a PC. */
void app_delay_ms(uint32_t ms);

/* All builders return the JSON length (>0) or -1 when the buffer is too small.
 * A sensor that failed its last read has NO value in the message (nothing is
 * invented); its *_ok flag is false instead. */
int build_telemetry(char *out, size_t n, const char *device_id, uint32_t seq, uint32_t uptime_s,
                    const status_t *st);
int build_status(char *out, size_t n, const char *device_id, uint32_t uptime_s,
                 const status_t *st, const ctrl_state_t *c);
int build_will(char *out, size_t n, const char *device_id);
int build_ack(char *out, size_t n, const char *cmd_id, const char *reason, uint32_t uptime_s,
              const ctrl_state_t *c);

const char *led_mode_name(int mode);

#endif
