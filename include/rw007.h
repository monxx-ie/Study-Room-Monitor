#ifndef RW007_H
#define RW007_H

#include <stdint.h>

/* Driver for the onboard RW007 Wi-Fi module (SPI2).
 *
 * The RW007 does the 802.11 part (scan, join) from simple commands and passes
 * Ethernet frames over SPI. The SPI protocol (phases, magic words, packet
 * layout) and the command numbers come from RT-Thread's open-source RW007
 * package (Apache-2.0, https://github.com/RT-Thread-packages/rw007). The code
 * here is rewritten for STM32 HAL and FreeRTOS.
 *
 * Pins (Spark-1 schematic): SCK PB13, MISO PC2, MOSI PC3, CS PF10,
 * INT/BUSY PG11 (falling edge = module wants a transfer), RESET PG15. */

#define RW007_OK        0
#define RW007_ERR_TMO  (-1)
#define RW007_ERR_SPI  (-2)
#define RW007_ERR_ARG  (-3)
#define RW007_ERR_NOAP (-4)   /* network name not found in the scan */
#define RW007_ERR_JOIN (-5)   /* module reported a failed connection (wrong password?) */

/* Command numbers (same order as the vendor package) */
#define RW007_CMD_INIT        0x00
#define RW007_CMD_SET_MODE    0x01
#define RW007_CMD_MAC_GET     0x02
#define RW007_CMD_GET_SN      0x04
#define RW007_CMD_GET_VSR     0x05
#define RW007_CMD_SCAN        0x06
#define RW007_CMD_JOIN        0x07
#define RW007_CMD_DISCONNECT  0x09
#define RW007_CMD_GET_RSSI    0x0D
#define RW007_CMD_MAX         0x1A

/* Call from a FreeRTOS task. Resets the module and waits until it is ready.
 * Returns 0 or a negative error. */
int rw007_init(void);

/* Send one command and wait for its response. 'in' (len bytes) is the command
 * parameter, may be NULL. The response payload is copied to 'out' (max
 * out_max bytes); *out_len gets its length. Returns the module's result code
 * (0 = ok) or a negative RW007_ERR_*. */
int rw007_command(uint32_t cmd, const void *in, uint32_t len,
                  void *out, uint32_t out_max, uint32_t *out_len,
                  uint32_t timeout_ms);

/* Scan for 'ssid', then join it with 'pass' (station mode). Waits up to
 * timeout_ms for the connection. Returns 0 when connected. */
int rw007_wifi_join(const char *ssid, const char *pass, uint32_t timeout_ms);

/* Events from the module (event numbers of the vendor protocol) */
#define RW007_EVT_CONNECT     1
#define RW007_EVT_CONNECT_FAIL 2
#define RW007_EVT_DISCONNECT  3

/* Network stack hooks. rx: called with every Ethernet frame received. ev:
 * called for module events. Both run in the service task: keep them short. */
typedef void (*rw007_eth_rx_fn)(const uint8_t *frame, uint16_t len);
typedef void (*rw007_event_fn)(uint32_t event);
void rw007_set_hooks(rw007_eth_rx_fn rx, rw007_event_fn ev);

/* Queue an Ethernet frame (max 1514 bytes). 0 = queued. */
int rw007_send_eth(const void *frame, uint16_t len);

/* Start the service task that moves frames and events (after a successful join). */
int rw007_service_start(void);

#endif
