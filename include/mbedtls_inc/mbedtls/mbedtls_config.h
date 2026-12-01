/* Minimal mbedTLS 3.6 configuration for the baby monitor board:
 * TLS 1.2 client only, ECDHE-RSA-AES128-GCM-SHA256 or ECDHE-RSA-AES128-CBC-SHA (uvicorn's default cipher list has no GCM), server certificate is
 * pinned (compared byte for byte), so no CA store, no clock and no file
 * system are needed. Memory comes from a fixed arena (see tls_client.c). */
#ifndef MBEDTLS_CFG_H
#define MBEDTLS_CFG_H

#define MBEDTLS_PLATFORM_C
#define MBEDTLS_PLATFORM_MEMORY
/* no console behind stdio on the board: print and exit do nothing (src/tls_stubs.c) */
int tls_noprintf(const char *fmt, ...);
int tls_nofprintf(void *stream, const char *fmt, ...);
void tls_noexit(int status);
#define MBEDTLS_PLATFORM_PRINTF_MACRO  tls_noprintf
#define MBEDTLS_PLATFORM_FPRINTF_MACRO tls_nofprintf
#define MBEDTLS_PLATFORM_EXIT_MACRO    tls_noexit
#define MBEDTLS_MEMORY_BUFFER_ALLOC_C
#define MBEDTLS_MEMORY_DEBUG

/* entropy from the STM32 hardware random number generator */
#define MBEDTLS_NO_PLATFORM_ENTROPY
#define MBEDTLS_ENTROPY_HARDWARE_ALT
#define MBEDTLS_ENTROPY_C
#define MBEDTLS_ENTROPY_FORCE_SHA256
#define MBEDTLS_CTR_DRBG_C

/* crypto */
#define MBEDTLS_AES_C
#define MBEDTLS_AES_ROM_TABLES
#define MBEDTLS_AES_FEWER_TABLES
#define MBEDTLS_GCM_C
#define MBEDTLS_CIPHER_MODE_CBC
#define MBEDTLS_SHA1_C
#define MBEDTLS_CIPHER_C
#define MBEDTLS_MD_C
#define MBEDTLS_SHA256_C
#define MBEDTLS_BIGNUM_C
#define MBEDTLS_ECP_C
#define MBEDTLS_ECP_DP_SECP256R1_ENABLED
#define MBEDTLS_ECP_NIST_OPTIM
#define MBEDTLS_ECP_FIXED_POINT_OPTIM 0
#define MBEDTLS_ECP_WINDOW_SIZE 2
#define MBEDTLS_MPI_WINDOW_SIZE 2
#define MBEDTLS_ECDH_C
#define MBEDTLS_RSA_C
#define MBEDTLS_PKCS1_V15
#define MBEDTLS_OID_C
#define MBEDTLS_ASN1_PARSE_C
#define MBEDTLS_ASN1_WRITE_C
#define MBEDTLS_PK_C
#define MBEDTLS_PK_PARSE_C

/* certificate parsing (the peer certificate is parsed, then compared with the pinned copy) */
#define MBEDTLS_X509_USE_C
#define MBEDTLS_X509_CRT_PARSE_C

/* TLS */
#define MBEDTLS_SSL_TLS_C
#define MBEDTLS_SSL_CLI_C
#define MBEDTLS_SSL_PROTO_TLS1_2
#define MBEDTLS_KEY_EXCHANGE_ECDHE_RSA_ENABLED
#define MBEDTLS_SSL_KEEP_PEER_CERTIFICATE
#define MBEDTLS_SSL_EXTENDED_MASTER_SECRET
#define MBEDTLS_SSL_IN_CONTENT_LEN   4096
#define MBEDTLS_SSL_OUT_CONTENT_LEN  1024

#endif
