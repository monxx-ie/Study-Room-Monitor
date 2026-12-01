#ifndef LWIP_ARCH_CC_H
#define LWIP_ARCH_CC_H

/* lwIP architecture settings for the STM32F407 (Cortex-M4, little endian). */
#include <stdint.h>
#include <stdlib.h>
#include <errno.h>
#include <sys/time.h>

#ifndef LITTLE_ENDIAN
#define LITTLE_ENDIAN 1234
#endif
#ifndef BIG_ENDIAN
#define BIG_ENDIAN 4321
#endif
#ifndef BYTE_ORDER
#define BYTE_ORDER LITTLE_ENDIAN
#endif

void log_printf(const char *fmt, ...);

#define LWIP_PLATFORM_DIAG(x)   do { log_printf x; } while (0)
/* a failed assertion stops this task; the watchdog resets the board */
#define LWIP_PLATFORM_ASSERT(x) do { log_printf("lwIP assert: %s\r\n", x); for (;;) { } } while (0)

uint32_t lwip_port_rand(void);
#define LWIP_RAND() lwip_port_rand()

#endif
