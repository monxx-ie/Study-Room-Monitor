#include "i2c_soft.h"

#define HALF_PERIOD_US  5    /* about 100 kHz */

static void delay_us(uint32_t us)
{
    uint32_t ticks = us * (SystemCoreClock / 1000000U);
    uint32_t start = DWT->CYCCNT;
    while ((DWT->CYCCNT - start) < ticks) { }
}

static inline void scl_high(const i2c_bus_t *b) { b->port->BSRR = b->scl; }
static inline void scl_low(const i2c_bus_t *b)  { b->port->BSRR = ((uint32_t)b->scl) << 16; }
static inline void sda_high(const i2c_bus_t *b) { b->port->BSRR = b->sda; }
static inline void sda_low(const i2c_bus_t *b)  { b->port->BSRR = ((uint32_t)b->sda) << 16; }
static inline int  sda_read(const i2c_bus_t *b) { return (b->port->IDR & b->sda) != 0; }

static void start_cond(const i2c_bus_t *b)
{
    sda_high(b); scl_high(b); delay_us(HALF_PERIOD_US);
    sda_low(b);  delay_us(HALF_PERIOD_US);
    scl_low(b);  delay_us(HALF_PERIOD_US);
}

static void stop_cond(const i2c_bus_t *b)
{
    sda_low(b);  delay_us(HALF_PERIOD_US);
    scl_high(b); delay_us(HALF_PERIOD_US);
    sda_high(b); delay_us(HALF_PERIOD_US);
}

/* returns 1 if the slave ACKed */
static int write_byte(const i2c_bus_t *b, uint8_t v)
{
    for (int i = 7; i >= 0; i--) {
        if (v & (1U << i)) { sda_high(b); } else { sda_low(b); }
        delay_us(HALF_PERIOD_US);
        scl_high(b); delay_us(HALF_PERIOD_US);
        scl_low(b);
    }
    sda_high(b);                      /* release SDA for the ACK bit */
    delay_us(HALF_PERIOD_US);
    scl_high(b); delay_us(HALF_PERIOD_US);
    int ack = !sda_read(b);
    scl_low(b);
    delay_us(HALF_PERIOD_US);
    return ack;
}

static uint8_t read_byte(const i2c_bus_t *b, int send_ack)
{
    uint8_t v = 0;
    sda_high(b);
    for (int i = 0; i < 8; i++) {
        delay_us(HALF_PERIOD_US);
        scl_high(b); delay_us(HALF_PERIOD_US);
        v = (uint8_t)((v << 1) | (sda_read(b) ? 1 : 0));
        scl_low(b);
    }
    if (send_ack) { sda_low(b); } else { sda_high(b); }
    delay_us(HALF_PERIOD_US);
    scl_high(b); delay_us(HALF_PERIOD_US);
    scl_low(b);
    sda_high(b);
    return v;
}

void i2c_soft_init(const i2c_bus_t *bus)
{
    /* microsecond timer: DWT cycle counter (safe to enable more than once) */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    __HAL_RCC_GPIOE_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();

    GPIO_InitTypeDef g = {0};
    g.Pin   = bus->scl | bus->sda;
    g.Mode  = GPIO_MODE_OUTPUT_OD;    /* open-drain: high = released */
    g.Pull  = GPIO_PULLUP;
    g.Speed = GPIO_SPEED_FREQ_MEDIUM;
    HAL_GPIO_Init(bus->port, &g);
    sda_high(bus);
    scl_high(bus);
}

int i2c_soft_write(const i2c_bus_t *bus, uint8_t addr7, const uint8_t *data, int len)
{
    start_cond(bus);
    if (!write_byte(bus, (uint8_t)(addr7 << 1))) { stop_cond(bus); return I2C_SOFT_ERR_ADDR; }
    for (int i = 0; i < len; i++) {
        if (!write_byte(bus, data[i])) { stop_cond(bus); return I2C_SOFT_ERR_DATA; }
    }
    stop_cond(bus);
    return 0;
}

int i2c_soft_read(const i2c_bus_t *bus, uint8_t addr7, uint8_t *buf, int len)
{
    start_cond(bus);
    if (!write_byte(bus, (uint8_t)((addr7 << 1) | 1))) { stop_cond(bus); return I2C_SOFT_ERR_ADDR; }
    for (int i = 0; i < len; i++) {
        buf[i] = read_byte(bus, i < len - 1);
    }
    stop_cond(bus);
    return 0;
}

int i2c_soft_mem_read(const i2c_bus_t *bus, uint8_t addr7, uint8_t reg, uint8_t *buf, int len)
{
    start_cond(bus);
    if (!write_byte(bus, (uint8_t)(addr7 << 1))) { stop_cond(bus); return I2C_SOFT_ERR_ADDR; }
    if (!write_byte(bus, reg))                   { stop_cond(bus); return I2C_SOFT_ERR_DATA; }
    start_cond(bus);                             /* repeated start */
    if (!write_byte(bus, (uint8_t)((addr7 << 1) | 1))) { stop_cond(bus); return I2C_SOFT_ERR_ADDR; }
    for (int i = 0; i < len; i++) {
        buf[i] = read_byte(bus, i < len - 1);
    }
    stop_cond(bus);
    return 0;
}

int i2c_soft_mem_write(const i2c_bus_t *bus, uint8_t addr7, uint8_t reg, const uint8_t *data, int len)
{
    start_cond(bus);
    if (!write_byte(bus, (uint8_t)(addr7 << 1))) { stop_cond(bus); return I2C_SOFT_ERR_ADDR; }
    if (!write_byte(bus, reg))                   { stop_cond(bus); return I2C_SOFT_ERR_DATA; }
    for (int i = 0; i < len; i++) {
        if (!write_byte(bus, data[i])) { stop_cond(bus); return I2C_SOFT_ERR_DATA; }
    }
    stop_cond(bus);
    return 0;
}
