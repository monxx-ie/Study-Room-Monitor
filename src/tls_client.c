#define MBEDTLS_ALLOW_PRIVATE_ACCESS
#include "tls_client.h"
#include <string.h>
#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/memory_buffer_alloc.h"
#include "mbedtls/x509_crt.h"

static mbedtls_ssl_context ssl;
static mbedtls_ssl_config conf;
static mbedtls_entropy_context entropy;
static mbedtls_ctr_drbg_context drbg;
static int active;
static size_t stat_peak, stat_cur;
static int fail_state;

static const int suites[] = { MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
                              MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA, 0 };
static const uint16_t groups[] = { MBEDTLS_SSL_IANA_TLS_GROUP_SECP256R1, MBEDTLS_SSL_IANA_TLS_GROUP_NONE };

void tls_close(void)
{
    if (!active) {
        return;
    }
    mbedtls_ssl_close_notify(&ssl);               /* best effort */
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    mbedtls_ctr_drbg_free(&drbg);
    mbedtls_entropy_free(&entropy);
    size_t blocks;
    mbedtls_memory_buffer_alloc_max_get(&stat_peak, &blocks);
    stat_cur = 0;
    mbedtls_memory_buffer_alloc_free();
    active = 0;
}

int tls_open(void *arena, size_t arena_len, void *io_ctx, tls_send_fn send, tls_recv_fn recv,
             const unsigned char *pin_der, size_t pin_len)
{
    if (active) {
        tls_close();
    }
    mbedtls_memory_buffer_alloc_init(arena, arena_len);
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&drbg);
    active = 1;

    int rc = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy, NULL, 0);
    if (rc != 0) {
        goto fail;
    }
    rc = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                     MBEDTLS_SSL_PRESET_DEFAULT);
    if (rc != 0) {
        goto fail;
    }
    mbedtls_ssl_conf_min_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_max_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_ciphersuites(&conf, suites);
    mbedtls_ssl_conf_groups(&conf, groups);
    /* No CA store: trust comes from the pinned certificate, compared below.
     * The handshake still checks that the server owns that certificate's key. */
    mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_NONE);
    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
    rc = mbedtls_ssl_setup(&ssl, &conf);
    if (rc != 0) {
        goto fail;
    }
    mbedtls_ssl_set_bio(&ssl, io_ctx, send, recv, NULL);

    do {
        rc = mbedtls_ssl_handshake(&ssl);
    } while (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE);
    if (rc != 0) {
        goto fail;
    }
    const mbedtls_x509_crt *peer = mbedtls_ssl_get_peer_cert(&ssl);
    if (peer == NULL || peer->raw.len != pin_len || memcmp(peer->raw.p, pin_der, pin_len) != 0) {
        rc = TLS_ERR_PIN;
        goto fail;
    }
    return 0;

fail:
    fail_state = ssl.MBEDTLS_PRIVATE(state);
    tls_close();
    return rc;
}

int tls_write(const unsigned char *buf, size_t len)
{
    size_t done = 0;
    while (done < len) {
        int n = mbedtls_ssl_write(&ssl, buf + done, len - done);
        if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) {
            continue;
        }
        if (n < 0) {
            return n;
        }
        done += (size_t)n;
    }
    return 0;
}

int tls_read(unsigned char *buf, size_t len)
{
    for (;;) {
        int n = mbedtls_ssl_read(&ssl, buf, len);
        if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) {
            continue;
        }
        if (n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
            return 0;
        }
        return n;
    }
}

void tls_arena_stats(size_t *peak, size_t *cur)
{
    *peak = stat_peak;
    *cur = stat_cur;
}

int tls_fail_state(void)
{
    return fail_state;
}
