/* mbedTLS can print diagnostics and exit() when its memory pool is corrupted.
 * On the board there is no console behind stdio, so these do nothing. */
#include <stdarg.h>
#include <stddef.h>

int tls_noprintf(const char *fmt, ...)
{
    (void)fmt;
    return 0;
}

int tls_nofprintf(void *stream, const char *fmt, ...)
{
    (void)stream;
    (void)fmt;
    return 0;
}

void tls_noexit(int status)
{
    (void)status;
    for (;;) {
    }                                             /* the watchdog resets the board */
}
