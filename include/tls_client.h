#ifndef TLS_CLIENT_H
#define TLS_CLIENT_H

#include <stddef.h>
#include <stdint.h>

/* TLS 1.2 client (mbedTLS), one connection at a time.
 * Cipher suite: ECDHE-RSA-AES128-GCM-SHA256. The server is accepted only if it
 * presents exactly the pinned certificate (and proves it owns the key during the
 * handshake). All memory comes from the arena given to tls_open(). */

typedef int (*tls_send_fn)(void *ctx, const unsigned char *buf, size_t len);
typedef int (*tls_recv_fn)(void *ctx, unsigned char *buf, size_t len);

#define TLS_ERR_PIN   (-1000)   /* server certificate is not the pinned one */
#define TLS_ERR_SETUP (-1001)   /* local setup failed */

/* Handshake over an already connected transport. Returns 0 or a negative error
 * (mbedTLS error code, or one of the above). The send/recv functions must
 * return the byte count, or a negative value on error or timeout. */
int tls_open(void *arena, size_t arena_len, void *io_ctx, tls_send_fn send, tls_recv_fn recv,
             const unsigned char *pin_der, size_t pin_len);

/* Send everything. Returns 0 or a negative error. */
int tls_write(const unsigned char *buf, size_t len);

/* Returns bytes read (>0), 0 if the server closed, or a negative error. */
int tls_read(unsigned char *buf, size_t len);

/* Close notify, free everything. Safe to call after a failed tls_open(). */
void tls_close(void);

/* Peak and current arena use of the last connection, in bytes. */
void tls_arena_stats(size_t *peak, size_t *cur);

/* Handshake step reached when the last tls_open() failed (mbedTLS state number:
 * 1 client hello, 2 server hello, 3 certificate, 4 key exchange, 6 server hello done,
 * 8 client key exchange, 11 client finished, 12-13 server finished). */
int tls_fail_state(void);

#endif
