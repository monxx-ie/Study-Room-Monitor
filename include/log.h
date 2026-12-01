#ifndef LOG_H
#define LOG_H

/* printf-style logging to the serial port (USART1). One line per call,
 * max 128 bytes. Safe to call from several tasks. */
void log_printf(const char *fmt, ...);

#endif
