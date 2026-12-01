#include "rw007.h"
#include "log.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "queue.h"
#include <string.h>
#include "stm32f4xx_hal.h"

/* SPI protocol of the RW007 (from the vendor package, see rw007.h) */
#define SPI_MAX_DATA_LEN   1520
#define MASTER_MAGIC1      0x67452301u
#define MASTER_MAGIC2      0xEFCDAB89u
#define SLAVE_MAGIC1       0x98BADCFEu
#define SLAVE_MAGIC2       0x10325476u
#define MASTER_FLAG_MRDY   0x01
#define SLAVE_FLAG_SRDY    0x01

enum { PH_MASTER_CMD = 1, PH_MASTER_DATA, PH_SLAVE_CMD, PH_SLAVE_DATA };
enum { DT_STA_ETH = 1, DT_AP_ETH, DT_PROMISC, DT_CMD, DT_RESP, DT_CB, DT_BLE };

typedef struct {
    uint8_t  reserve1;
    uint8_t  flag : 4;
    uint8_t  type : 4;
    uint16_t reserve2;
    uint16_t seq;
    uint16_t m2s_len;
    uint32_t magic1;
    uint32_t magic2;
} master_req_t;

typedef struct {
    uint8_t  reserve1;
    uint8_t  flag : 4;
    uint8_t  type : 4;
    uint8_t  slave_rx_buf : 4;
    uint8_t  slave_tx_buf : 4;
    uint8_t  reserve2;
    uint16_t seq;
    uint16_t s2m_len;
    uint32_t magic1;
    uint32_t magic2;
} slave_resp_t;

typedef struct {
    uint32_t data_len;
    uint32_t data_type;
    uint8_t  buffer[SPI_MAX_DATA_LEN];
} spi_packet_t;

#define PKT_HDR  8u
#define MAX_PKT  (PKT_HDR + SPI_MAX_DATA_LEN)

/* pins */
#define CS_PORT   GPIOF
#define CS_PIN    GPIO_PIN_10   /* PF10 (schematic net GPIO_SPI2_CS1, pin 22) */
#define RST_PORT  GPIOG
#define RST_PIN   GPIO_PIN_15
#define INT_PORT  GPIOG
#define INT_PIN   GPIO_PIN_11

static SPI_HandleTypeDef hspi;
static SemaphoreHandle_t int_sem;
static SemaphoreHandle_t lock;          /* one user of the module at a time */
static uint16_t seq_no;
static uint32_t dbg_s1_fail, dbg_s2_fail, dbg_ok;
static uint8_t  dbg_last[16], dbg_first[16];
static int      dbg_first_stage;
static int      dbg_stage, dbg_rc;
static uint32_t dbg_int_imm, dbg_int_wait, dbg_int_tmo;
static uint8_t  tx_sent;               /* set when the last transfer really sent tx */

static spi_packet_t tx_pkt;             /* static: keeps the task stack small */
static spi_packet_t rx_pkt;

/* network hooks and the Ethernet transmit pool */
#define TX_SLOTS 4
static rw007_eth_rx_fn  eth_rx_hook;
static rw007_event_fn   event_hook;
static spi_packet_t     tx_pool[TX_SLOTS];
static volatile uint8_t tx_used[TX_SLOTS];
static QueueHandle_t    tx_q;
static SemaphoreHandle_t wake_sem;       /* given by the INT interrupt and by senders */
static uint8_t          cur_slot = 0xFF;

/* last command response */
static uint8_t  resp_buf[SPI_MAX_DATA_LEN];
static uint32_t resp_len;
static int32_t  resp_result;
static uint32_t resp_cmd = 0xFFFFFFFFu;
static uint8_t  resp_ready;

/* ---------- interrupt: module pulls INT/BUSY low when it wants a transfer ---------- */
void EXTI15_10_IRQHandler(void)
{
    HAL_GPIO_EXTI_IRQHandler(INT_PIN);
}

void HAL_GPIO_EXTI_Callback(uint16_t pin)
{
    if (pin == INT_PIN && int_sem != NULL) {
        BaseType_t woken = pdFALSE;
        BaseType_t woken2 = pdFALSE;
        xSemaphoreGiveFromISR(int_sem, &woken);
        if (wake_sem != NULL) {
            xSemaphoreGiveFromISR(wake_sem, &woken2);
        }
        portYIELD_FROM_ISR(woken || woken2);
    }
}

/* ---------- low level SPI ---------- */
static inline void cs_low(void)  { CS_PORT->BSRR = (uint32_t)CS_PIN << 16; }
static inline void cs_high(void) { CS_PORT->BSRR = CS_PIN; }

static int spi_xfer(const void *tx, void *rx, uint16_t len)
{
    static uint8_t dummy[4];
    if (len == 0) {
        return 0;
    }
    /* HAL needs both pointers; use the packet buffers or a scratch area */
    uint8_t *txp = (uint8_t *)tx;
    uint8_t *rxp = (uint8_t *)rx;
    if (txp == NULL) {                      /* send zeros */
        static uint8_t zeros[MAX_PKT + 4];
        memset(zeros, 0, len);
        txp = zeros;
    }
    if (rxp == NULL) {                      /* discard input */
        static uint8_t sink[MAX_PKT + 4];
        rxp = sink;
    }
    (void)dummy;
    return HAL_SPI_TransmitReceive(&hspi, txp, rxp, len, 200) == HAL_OK ? 0 : -1;
}

static void gpio_spi_init(void)
{
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();
    __HAL_RCC_GPIOG_CLK_ENABLE();
    __HAL_RCC_SPI2_CLK_ENABLE();

    GPIO_InitTypeDef g = {0};
    g.Mode = GPIO_MODE_AF_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    g.Alternate = GPIO_AF5_SPI2;
    g.Pin = GPIO_PIN_13;                    /* SCK  */
    HAL_GPIO_Init(GPIOB, &g);
    g.Pin = GPIO_PIN_2 | GPIO_PIN_3;        /* MISO, MOSI */
    HAL_GPIO_Init(GPIOC, &g);

    g.Mode = GPIO_MODE_OUTPUT_PP;           /* CS, RESET */
    g.Alternate = 0;
    g.Pin = CS_PIN;
    HAL_GPIO_Init(CS_PORT, &g);
    cs_high();
    g.Pin = RST_PIN;
    HAL_GPIO_Init(RST_PORT, &g);
    HAL_GPIO_WritePin(RST_PORT, RST_PIN, GPIO_PIN_RESET);

    g.Mode = GPIO_MODE_INPUT;               /* INT/BUSY */
    g.Pull = GPIO_PULLDOWN;
    g.Pin = INT_PIN;
    HAL_GPIO_Init(INT_PORT, &g);

    hspi.Instance = SPI2;
    hspi.Init.Mode = SPI_MODE_MASTER;
    hspi.Init.Direction = SPI_DIRECTION_2LINES;
    hspi.Init.DataSize = SPI_DATASIZE_8BIT;
    hspi.Init.CLKPolarity = SPI_POLARITY_LOW;       /* mode 0 */
    hspi.Init.CLKPhase = SPI_PHASE_1EDGE;
    hspi.Init.NSS = SPI_NSS_SOFT;
    hspi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_4;   /* APB1 42 MHz / 4 = 10.5 MHz */
    hspi.Init.FirstBit = SPI_FIRSTBIT_MSB;
    hspi.Init.TIMode = SPI_TIMODE_DISABLE;
    hspi.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
    HAL_SPI_Init(&hspi);
}

/* ---------- one transfer (two stages) ---------- */
/* returns 0 ok, 1 ok and the module has more data, negative on error.
 * tx may be NULL (nothing to send). The received packet (if any) lands in rx_pkt
 * with *got set to 1. */
static int transfer(const spi_packet_t *tx, int *got)
{
    master_req_t cmd;
    slave_resp_t resp;
    uint32_t max_len = 0;

    *got = 0;
    tx_sent = 0;
    seq_no = (uint16_t)(seq_no + 1);
    if (seq_no >= 65534) {
        seq_no = 1;
    }

    memset(&cmd, 0, sizeof(cmd));
    cmd.type = PH_MASTER_CMD;
    cmd.seq = seq_no;
    cmd.magic1 = MASTER_MAGIC1;
    cmd.magic2 = MASTER_MAGIC2;
    cmd.flag |= MASTER_FLAG_MRDY;           /* we can take a received packet */
    if (tx != NULL && tx->data_len > 0 && tx->data_len <= SPI_MAX_DATA_LEN) {
        cmd.m2s_len = (uint16_t)(tx->data_len + PKT_HDR);
    } else {
        tx = NULL;
    }

    /* stage 1: command phase */
    memset(&resp, 0, sizeof(resp));
    (void)xSemaphoreTake(int_sem, 0);       /* forget old INT edges, keep any that arrive from now on */
    cs_low();
    int rc = spi_xfer(&cmd, &resp, sizeof(resp));
    if (rc != 0 || resp.magic1 != SLAVE_MAGIC1 || resp.magic2 != SLAVE_MAGIC2 ||
        resp.type != PH_SLAVE_CMD) {
        dbg_s1_fail++; dbg_stage = 1; dbg_rc = rc; memcpy(dbg_last, &resp, 16);
        if (dbg_first_stage == 0) { dbg_first_stage = 1; memcpy(dbg_first, &resp, 16); }
        cs_high();
        vTaskDelay(1);
        return -1;
    }

    /* The vendor driver releases CS after stage 1 and takes it again for
     * stage 2. The module then signals INT when it is ready. */
    cs_high();
    /* the INT edge may already have happened */
    if (xSemaphoreTake(int_sem, 0) == pdTRUE) {
        dbg_int_imm++;
    } else if (xSemaphoreTake(int_sem, pdMS_TO_TICKS(100)) == pdTRUE) {
        dbg_int_wait++;
    } else {
        dbg_int_tmo++;
    }

    /* stage 2: data phase */
    cmd.type = PH_MASTER_DATA;
    memset(&resp, 0, sizeof(resp));
    cs_low();
    rc = spi_xfer(&cmd, &resp, sizeof(resp));
    if (rc != 0 || resp.magic1 != SLAVE_MAGIC1 || resp.magic2 != SLAVE_MAGIC2 ||
        resp.seq != seq_no || resp.type != PH_SLAVE_DATA) {
        dbg_s2_fail++; dbg_stage = 2; dbg_rc = rc; memcpy(dbg_last, &resp, 16);
        if (dbg_first_stage == 0) { dbg_first_stage = 2; memcpy(dbg_first, &resp, 16); }
        cs_high();
        vTaskDelay(1);
        return -1;
    }

    if (resp.flag & SLAVE_FLAG_SRDY) {
        max_len = cmd.m2s_len;
    }
    uint32_t s2m = resp.s2m_len;
    if (s2m > MAX_PKT) {
        s2m = 0;
    }
    if (s2m > max_len) {
        max_len = s2m;
    }

    if (max_len > 0) {
        uint32_t n = (max_len + 3u) & ~3u;              /* clock in whole words */
        if (n > MAX_PKT + 4u) {
            n = MAX_PKT + 4u;
        }
        rc = spi_xfer(tx, s2m ? (void *)&rx_pkt : NULL, (uint16_t)n);
        if (rc == 0 && tx != NULL && (resp.flag & SLAVE_FLAG_SRDY)) {
            tx_sent = 1;
        }
        if (rc == 0 && s2m > 0) {
            *got = 1;
        }
    }
    cs_high();
    dbg_ok++;
    (void)xSemaphoreTake(int_sem, pdMS_TO_TICKS(100));
    return (resp.slave_tx_buf > 0) ? 1 : 0;
}

/* RT-Thread WLAN structures as the module firmware expects them */
typedef struct {
    uint32_t security;
    uint32_t band;
    uint32_t datarate;
    int16_t  channel;
    int16_t  rssi;
    uint8_t  ssid_len;
    uint8_t  ssid[33];
    uint8_t  bssid[6];
    uint8_t  hidden;
} wlan_info_t;                              /* 60 bytes with padding */

typedef struct {
    wlan_info_t info;
    char        passwd[32];
} ap_info_value_t;                          /* 92 bytes */

_Static_assert(sizeof(wlan_info_t) == 60, "wlan_info_t layout");
_Static_assert(sizeof(ap_info_value_t) == 92, "ap_info_value_t layout");

#define WLAN_SEC_OPEN        0u
#define WLAN_BAND_2_4GHZ     1u
#define WLAN_MODE_STATION    1u
/* event numbers sent by the module */
#define EVT_CONNECT          1
#define EVT_CONNECT_FAIL     2
#define EVT_DISCONNECT       3
#define EVT_SCAN_REPORT      9
#define EVT_SCAN_DONE        10

static volatile uint32_t ev_flags;          /* bit n = event n seen */
static char        scan_target[33];
static wlan_info_t scan_hit;
static uint8_t     scan_found;
static uint8_t     scan_seen;               /* access points reported */

/* handle a packet the module sent us */
static void handle_rx(void)
{
    if (rx_pkt.data_type == DT_RESP) {
        uint32_t cmd, len;
        int32_t result;
        memcpy(&cmd, &rx_pkt.buffer[0], 4);
        memcpy(&len, &rx_pkt.buffer[4], 4);
        memcpy(&result, &rx_pkt.buffer[8], 4);
        if (len > sizeof(resp_buf)) {
            len = sizeof(resp_buf);
        }
        memcpy(resp_buf, &rx_pkt.buffer[12], len);
        resp_len = len;
        resp_result = result;
        resp_cmd = cmd;
        resp_ready = 1;
    } else if (rx_pkt.data_type == DT_CB) {
        uint32_t ev;
        memcpy(&ev, &rx_pkt.buffer[0], 4);
        if (ev == EVT_SCAN_REPORT) {
            wlan_info_t info;
            if (rx_pkt.data_len >= 12u + sizeof(info)) {
                memcpy(&info, &rx_pkt.buffer[12], sizeof(info));
                if (scan_seen < 250) {
                    scan_seen++;
                }
                size_t n = strlen(scan_target);
                if (!scan_found && n > 0 && info.ssid_len == n &&
                    memcmp(info.ssid, scan_target, n) == 0) {
                    scan_hit = info;
                    scan_found = 1;
                }
            }
        } else if (ev < 32) {
            if (event_hook != NULL) {
                event_hook(ev);
            }
            uint32_t elen = 0, eres = 0;
            memcpy(&elen, &rx_pkt.buffer[4], 4);
            memcpy(&eres, &rx_pkt.buffer[8], 4);
            log_printf("RW007 event %lu len %lu result %ld data_len %lu\r\n", (unsigned long)ev,
                       (unsigned long)elen, (long)eres, (unsigned long)rx_pkt.data_len);
            ev_flags |= (1u << ev);
        }
    }
    else if (rx_pkt.data_type == DT_STA_ETH) {
        if (eth_rx_hook != NULL && rx_pkt.data_len > 0 && rx_pkt.data_len <= SPI_MAX_DATA_LEN) {
            eth_rx_hook(rx_pkt.buffer, (uint16_t)rx_pkt.data_len);
        }
    }
}

int rw007_init(void)
{
    if (int_sem == NULL) {
        int_sem = xSemaphoreCreateBinary();
        lock = xSemaphoreCreateMutex();
        wake_sem = xSemaphoreCreateBinary();
        tx_q = xQueueCreate(TX_SLOTS, sizeof(uint8_t));
        if (int_sem == NULL || lock == NULL || wake_sem == NULL || tx_q == NULL) {
            return RW007_ERR_ARG;
        }
    }
    gpio_spi_init();

    /* reset pulse, then wait for BUSY (INT pin) to go high = ready */
    HAL_GPIO_WritePin(RST_PORT, RST_PIN, GPIO_PIN_RESET);
    vTaskDelay(pdMS_TO_TICKS(100));
    HAL_GPIO_WritePin(RST_PORT, RST_PIN, GPIO_PIN_SET);

    uint32_t waited = 0;
    while (HAL_GPIO_ReadPin(INT_PORT, INT_PIN) == GPIO_PIN_RESET) {
        vTaskDelay(pdMS_TO_TICKS(5));
        waited += 5;
        if (waited > 3000) {
            log_printf("RW007: no ready signal (INT pin stays low)\r\n");
            return RW007_ERR_TMO;
        }
    }
    vTaskDelay(pdMS_TO_TICKS(200));

    /* INT: falling edge interrupt */
    GPIO_InitTypeDef g = {0};
    g.Pin = INT_PIN;
    g.Mode = GPIO_MODE_IT_FALLING;
    g.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(INT_PORT, &g);
    __HAL_GPIO_EXTI_CLEAR_IT(INT_PIN);
    HAL_NVIC_SetPriority(EXTI15_10_IRQn, 6, 0);       /* 6 is numerically >= 5: allowed to use FromISR */
    HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);
    return RW007_OK;
}


int rw007_command(uint32_t cmd, const void *in, uint32_t len,
                  void *out, uint32_t out_max, uint32_t *out_len,
                  uint32_t timeout_ms)
{
    if (cmd >= RW007_CMD_MAX || len > SPI_MAX_DATA_LEN - 8u) {
        return RW007_ERR_ARG;
    }
    if (xSemaphoreTake(lock, pdMS_TO_TICKS(2000)) != pdTRUE) {
        log_printf("RW007 cmd %lu: module lock busy for 2 s\r\n", (unsigned long)cmd);
        xSemaphoreTake(lock, portMAX_DELAY);
    }

    /* build the command packet: [len][type=CMD][cmd][len][value...] */
    tx_pkt.data_type = DT_CMD;
    memcpy(&tx_pkt.buffer[0], &cmd, 4);
    memcpy(&tx_pkt.buffer[4], &len, 4);
    if (len > 0 && in != NULL) {
        memcpy(&tx_pkt.buffer[8], in, len);
    }
    tx_pkt.data_len = 8u + len;
    resp_ready = 0;

    int result = RW007_ERR_TMO;
    int pending_tx = 1;
    TickType_t start = xTaskGetTickCount();
    while ((xTaskGetTickCount() - start) < pdMS_TO_TICKS(timeout_ms)) {
        int got = 0;
        int st = transfer(pending_tx ? &tx_pkt : NULL, &got);
        if (st >= 0 && tx_sent) {
            pending_tx = 0;
        }
        if (got) {
            handle_rx();
        }
        if (resp_ready && resp_cmd == cmd) {
            if (out != NULL && out_max > 0) {
                uint32_t n = resp_len < out_max ? resp_len : out_max;
                memcpy(out, resp_buf, n);
                if (out_len != NULL) {
                    *out_len = n;
                }
            }
            result = resp_result;
            break;
        }
        if (st != 1 && !got) {
            vTaskDelay(pdMS_TO_TICKS(20));   /* nothing pending: wait, then poll again */
        }
    }
    if (result == RW007_ERR_TMO) {
        log_printf("RW007 dbg: ok %lu s1fail %lu s2fail %lu last stage %d spirc %d INT %d\r\n",
                   (unsigned long)dbg_ok, (unsigned long)dbg_s1_fail,
                   (unsigned long)dbg_s2_fail, dbg_stage, dbg_rc,
                   HAL_GPIO_ReadPin(INT_PORT, INT_PIN) == GPIO_PIN_SET);
        log_printf("RW007 int: already %lu, waited %lu, timeout %lu\r\n",
                   (unsigned long)dbg_int_imm, (unsigned long)dbg_int_wait, (unsigned long)dbg_int_tmo);
        log_printf("RW007 first fail stage %d: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X\r\n",
                   dbg_first_stage,
                   dbg_first[0], dbg_first[1], dbg_first[2], dbg_first[3], dbg_first[4], dbg_first[5],
                   dbg_first[6], dbg_first[7], dbg_first[8], dbg_first[9], dbg_first[10], dbg_first[11],
                   dbg_first[12], dbg_first[13], dbg_first[14], dbg_first[15]);
        log_printf("RW007 last resp: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X\r\n",
                   dbg_last[0], dbg_last[1], dbg_last[2], dbg_last[3], dbg_last[4], dbg_last[5],
                   dbg_last[6], dbg_last[7], dbg_last[8], dbg_last[9], dbg_last[10], dbg_last[11],
                   dbg_last[12], dbg_last[13], dbg_last[14], dbg_last[15]);
    }
    xSemaphoreGive(lock);
    return result;
}

/* Poll the module until one of the events in 'mask' arrives (returns the event
 * flags that were set) or the time runs out (returns 0). */
static uint32_t wait_events(uint32_t mask, uint32_t timeout_ms)
{
    TickType_t start = xTaskGetTickCount();
    uint32_t hit = 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    while ((xTaskGetTickCount() - start) < pdMS_TO_TICKS(timeout_ms)) {
        int got = 0;
        int st = transfer(NULL, &got);
        if (got) {
            handle_rx();
        }
        hit = ev_flags & mask;
        if (hit) {
            break;
        }
        if (st != 1 && !got) {
            (void)xSemaphoreTake(int_sem, pdMS_TO_TICKS(20));   /* wake on INT, else poll */
        }
    }
    xSemaphoreGive(lock);
    return hit;
}

int rw007_wifi_join(const char *ssid, const char *pass, uint32_t timeout_ms)
{
    size_t sl = strlen(ssid);
    size_t pl = strlen(pass);
    if (sl == 0 || sl > 32 || pl > 31) {
        return RW007_ERR_ARG;
    }

    uint32_t mode = WLAN_MODE_STATION;
    int rc = rw007_command(RW007_CMD_INIT, NULL, 0, NULL, 0, NULL, 5000);
    log_printf("RW007 init cmd rc %d\r\n", rc);
    rc = rw007_command(RW007_CMD_SET_MODE, &mode, sizeof(mode), NULL, 0, NULL, 5000);
    log_printf("RW007 station mode rc %d\r\n", rc);
    if (rc != 0) {
        return rc;
    }

    /* scan: the module reports each access point as an event */
    memset(scan_target, 0, sizeof(scan_target));
    memcpy(scan_target, ssid, sl);
    scan_found = 0;
    scan_seen = 0;
    ev_flags &= ~(1u << EVT_SCAN_DONE);
    rc = rw007_command(RW007_CMD_SCAN, NULL, 0, NULL, 0, NULL, 5000);
    if (rc != 0) {
        log_printf("RW007 scan cmd rc %d\r\n", rc);
        return rc;
    }
    (void)wait_events(1u << EVT_SCAN_DONE, 10000);
    log_printf("RW007 scan: %u access points, \"%s\" %s\r\n", (unsigned)scan_seen, ssid,
               scan_found ? "found" : "NOT found (2.4 GHz only)");
    if (!scan_found) {
        return RW007_ERR_NOAP;
    }
    log_printf("RW007 AP channel %d rssi %d security 0x%lX\r\n", scan_hit.channel, scan_hit.rssi,
               (unsigned long)scan_hit.security);

    /* join using the data the scan found */
    ap_info_value_t v;
    memset(&v, 0, sizeof(v));
    v.info = scan_hit;
    v.info.band = WLAN_BAND_2_4GHZ;
    v.info.datarate = 0;
    v.info.rssi = 0;
    v.info.hidden = 0;
    memcpy(v.passwd, pass, pl);
    uint32_t ev = 0;
    for (int attempt = 1; attempt <= 3; attempt++) {
        vTaskDelay(pdMS_TO_TICKS(500));
        ev_flags &= ~((1u << EVT_CONNECT) | (1u << EVT_CONNECT_FAIL));
        rc = rw007_command(RW007_CMD_JOIN, &v, sizeof(v), NULL, 0, NULL, 10000);
        log_printf("RW007 join attempt %d cmd rc %d\r\n", attempt, rc);
        ev = wait_events((1u << EVT_CONNECT) | (1u << EVT_CONNECT_FAIL), timeout_ms);
        if (ev & (1u << EVT_CONNECT)) {
            return RW007_OK;
        }
        (void)rw007_command(RW007_CMD_DISCONNECT, NULL, 0, NULL, 0, NULL, 3000);
    }
    return (ev & (1u << EVT_CONNECT_FAIL)) ? RW007_ERR_JOIN : RW007_ERR_TMO;
}

/* ---------- Ethernet frames to and from the network stack ---------- */
void rw007_set_hooks(rw007_eth_rx_fn rx, rw007_event_fn ev)
{
    eth_rx_hook = rx;
    event_hook = ev;
}

/* Queue one Ethernet frame for sending. Returns 0, or a negative value when
 * the transmit pool is full or the frame is too big. Safe from any task. */
int rw007_send_eth(const void *frame, uint16_t len)
{
    if (len == 0 || len > 1514 || tx_q == NULL) {
        return RW007_ERR_ARG;
    }
    int slot = -1;
    taskENTER_CRITICAL();
    for (int i = 0; i < TX_SLOTS; i++) {
        if (!tx_used[i]) {
            tx_used[i] = 1;
            slot = i;
            break;
        }
    }
    taskEXIT_CRITICAL();
    if (slot < 0) {
        return RW007_ERR_TMO;
    }
    tx_pool[slot].data_type = DT_STA_ETH;
    tx_pool[slot].data_len = len;
    memcpy(tx_pool[slot].buffer, frame, len);
    uint8_t idx = (uint8_t)slot;
    if (xQueueSend(tx_q, &idx, 0) != pdTRUE) {
        tx_used[slot] = 0;
        return RW007_ERR_TMO;
    }
    xSemaphoreGive(wake_sem);
    return RW007_OK;
}

/* The service task: whenever the module raises INT or a frame is queued, run
 * transfers until nothing is left. */
static void pump_task(void *arg)
{
    (void)arg;
    for (;;) {
        (void)xSemaphoreTake(wake_sem, pdMS_TO_TICKS(2000));   /* also a slow safety poll */
        xSemaphoreTake(lock, portMAX_DELAY);
        for (int loops = 0; loops < 8; loops++) {
            spi_packet_t *tx = NULL;
            if (cur_slot == 0xFF) {
                uint8_t idx;
                if (xQueueReceive(tx_q, &idx, 0) == pdTRUE) {
                    cur_slot = idx;
                }
            }
            if (cur_slot != 0xFF) {
                tx = &tx_pool[cur_slot];
            }
            int got = 0;
            int st = transfer(tx, &got);
            if (st >= 0 && tx != NULL && tx_sent) {
                tx_used[cur_slot] = 0;
                cur_slot = 0xFF;
            }
            if (got) {
                handle_rx();
            }
            if (st < 0) {
                break;                      /* error: try again at the next wake-up */
            }
            if (!(st == 1 || got || cur_slot != 0xFF || uxQueueMessagesWaiting(tx_q) > 0)) {
                break;
            }
        }
        xSemaphoreGive(lock);
        /* Let lower-priority tasks (the connection manager sending a command)
         * take the lock. Without this pause this task can give the lock back
         * and re-take it before they ever get the CPU, so they wait forever. */
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

int rw007_service_start(void)
{
    return xTaskCreate(pump_task, "rw007", 640, NULL, 3, NULL) == pdPASS ? RW007_OK : RW007_ERR_ARG;
}
