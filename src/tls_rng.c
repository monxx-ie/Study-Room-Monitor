#include "stm32f4xx.h"
#include <stddef.h>
#include <stdint.h>

/* mbedTLS entropy source: the STM32F4 true random number generator.
 * Its clock is the 48 MHz PLL output (PLLQ = 7 in main.c). */
int mbedtls_hardware_poll(void *data, unsigned char *output, size_t len, size_t *olen)
{
    (void)data;
    static uint32_t last;
    RCC->AHB2ENR |= RCC_AHB2ENR_RNGEN;
    RNG->CR |= RNG_CR_RNGEN;
    size_t got = 0;
    while (got < len) {
        uint32_t t = 2000000;
        while (!(RNG->SR & RNG_SR_DRDY)) {
            if ((RNG->SR & (RNG_SR_SECS | RNG_SR_CECS)) || --t == 0) {
                *olen = got;
                return got > 0 ? 0 : -1;
            }
        }
        uint32_t v = RNG->DR;
        if (v == last) {                          /* the datasheet asks to drop a repeated word */
            continue;
        }
        last = v;
        for (int i = 0; i < 4 && got < len; i++) {
            output[got++] = (unsigned char)(v >> (8 * i));
        }
    }
    *olen = got;
    return 0;
}
