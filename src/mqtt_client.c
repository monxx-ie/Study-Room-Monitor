#include "mqtt_client.h"
#include <errno.h>
#include <string.h>

#ifdef HOST_TEST
/* Build on a PC with plain BSD sockets (tests/host). */
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#define lwip_socket       socket
#define lwip_close        close
#define lwip_connect      connect
#define lwip_send         send
#define lwip_recv         recv
#define lwip_setsockopt   setsockopt
#define lwip_getsockopt   getsockopt
#define lwip_getaddrinfo  getaddrinfo
#define lwip_freeaddrinfo freeaddrinfo
#define lwip_select       select
#define lwip_ioctl        ioctl
static uint32_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000u);
}
#else
#include "FreeRTOS.h"
#include "task.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}
#endif

#define HDR_ROOM 5                   /* fixed header (1) + remaining length (up to 4) */

static int      sock = -1;
static uint8_t  tx[512];
static uint8_t  rx[384];
static uint16_t pid;
static uint16_t keepalive;
static uint32_t last_tx, last_rx;

static int is_timeout(void)
{
    return errno == EWOULDBLOCK || errno == EAGAIN || errno == ETIMEDOUT;
}

static void set_timeout(uint32_t ms)
{
    struct timeval tv;
    tv.tv_sec = (long)(ms / 1000u);
    tv.tv_usec = (long)((ms % 1000u) * 1000u);
    lwip_setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
}

/* The packet body is already in tx + HDR_ROOM; the header is written just in
 * front of it and everything goes out in one send. */
static int send_packet(uint8_t b0, uint32_t rl)
{
    uint8_t h[HDR_ROOM];
    int hn = 0;
    h[hn++] = b0;
    uint32_t x = rl;
    do {
        uint8_t d = (uint8_t)(x % 128u);
        x /= 128u;
        if (x) {
            d |= 0x80;
        }
        h[hn++] = d;
    } while (x);
    memcpy(tx + HDR_ROOM - hn, h, (size_t)hn);
    int total = hn + (int)rl;
    if (sock < 0 || lwip_send(sock, tx + HDR_ROOM - hn, (size_t)total, 0) != total) {
        return -1;
    }
    last_tx = now_ms();
    return 0;
}

static int put_str(uint8_t *p, const char *s)
{
    size_t l = strlen(s);
    p[0] = (uint8_t)(l >> 8);
    p[1] = (uint8_t)l;
    memcpy(p + 2, s, l);
    return (int)(2 + l);
}

/* Reads exactly len bytes; gives up after 3 timeouts in a row. */
static int read_full(uint8_t *buf, size_t len)
{
    size_t got = 0;
    int idle = 0;
    while (got < len) {
        int n = lwip_recv(sock, buf + got, len - got, 0);
        if (n > 0) {
            got += (size_t)n;
            idle = 0;
        } else if (n < 0 && is_timeout() && ++idle < 3) {
            continue;
        } else {
            return -1;                           /* closed, error, or stalled */
        }
    }
    return 0;
}

void mqtt_close(void)
{
    if (sock >= 0) {
        uint8_t bye[2] = { 0xE0, 0x00 };          /* DISCONNECT, best effort */
        lwip_send(sock, bye, 2, 0);
        lwip_close(sock);
        sock = -1;
    }
}

int mqtt_open(const char *host, int port, const char *client_id, const char *user, const char *pass,
              const char *will_topic, const char *will_msg, uint16_t keepalive_s)
{
    mqtt_close();
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    char ps[8];
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    {
        int v = port, i = 0;
        char t[8];
        do {
            t[i++] = (char)('0' + v % 10);
            v /= 10;
        } while (v > 0 && i < 6);
        for (int k = 0; k < i; k++) {
            ps[k] = t[i - 1 - k];
        }
        ps[i] = '\0';
    }
    if (lwip_getaddrinfo(host, ps, &hints, &res) != 0 || res == NULL) {
        return -1;
    }
    sock = lwip_socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        lwip_freeaddrinfo(res);
        return -2;
    }
    set_timeout(5000);
    struct timeval st = { 5, 0 };
    lwip_setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &st, sizeof(st));

    /* connect with a 5 s limit: a plain connect keeps retrying for minutes when the network is gone */
    int connected = 0;
    unsigned long nb = 1;
    lwip_ioctl(sock, FIONBIO, &nb);
    if (lwip_connect(sock, res->ai_addr, res->ai_addrlen) == 0) {
        connected = 1;
    } else if (errno == EINPROGRESS) {
        fd_set wset;
        FD_ZERO(&wset);
        FD_SET(sock, &wset);
        struct timeval ct = { 5, 0 };
        if (lwip_select(sock + 1, NULL, &wset, NULL, &ct) > 0) {
            int err = 0;
            socklen_t el = sizeof(err);
            if (lwip_getsockopt(sock, SOL_SOCKET, SO_ERROR, &err, &el) == 0 && err == 0) {
                connected = 1;
            }
        }
    }
    nb = 0;
    lwip_ioctl(sock, FIONBIO, &nb);
    lwip_freeaddrinfo(res);
    if (!connected) {
        lwip_close(sock);
        sock = -1;
        return -3;
    }

    /* CONNECT packet */
    int have_user = (user != NULL && user[0] != '\0');
    int have_pass = (have_user && pass != NULL && pass[0] != '\0');
    int have_will = (will_topic != NULL && will_msg != NULL);
    size_t need = 2 + 4 + 1 + 1 + 2 + 2 + strlen(client_id);
    if (have_will) {
        need += 2 + strlen(will_topic) + 2 + strlen(will_msg);
    }
    if (have_user) {
        need += 2 + strlen(user);
    }
    if (have_pass) {
        need += 2 + strlen(pass);
    }
    if (need > sizeof(tx) - HDR_ROOM) {
        lwip_close(sock);
        sock = -1;
        return -4;
    }
    uint8_t *p = tx + HDR_ROOM;
    p += put_str(p, "MQTT");
    *p++ = 4;                                      /* protocol level 3.1.1 */
    uint8_t flags = 0x02;                          /* clean session */
    if (have_will) {
        flags |= 0x04 | 0x20;                      /* will, retained, QoS 0 */
    }
    if (have_user) {
        flags |= 0x80;
    }
    if (have_pass) {
        flags |= 0x40;
    }
    *p++ = flags;
    *p++ = (uint8_t)(keepalive_s >> 8);
    *p++ = (uint8_t)keepalive_s;
    p += put_str(p, client_id);
    if (have_will) {
        p += put_str(p, will_topic);
        p += put_str(p, will_msg);
    }
    if (have_user) {
        p += put_str(p, user);
    }
    if (have_pass) {
        p += put_str(p, pass);
    }
    keepalive = keepalive_s;
    if (send_packet(0x10, (uint32_t)(p - (tx + HDR_ROOM))) != 0) {
        lwip_close(sock);
        sock = -1;
        return -4;
    }

    uint8_t ack[4];
    if (read_full(ack, 4) != 0 || ack[0] != 0x20 || ack[1] != 0x02) {
        lwip_close(sock);
        sock = -1;
        return -5;
    }
    if (ack[3] != 0) {
        lwip_close(sock);
        sock = -1;
        return -6;
    }
    last_rx = now_ms();
    pid = 0;
    return 0;
}

int mqtt_subscribe(const char *topic)
{
    size_t tl = strlen(topic);
    if (2 + 2 + tl + 1 > sizeof(tx) - HDR_ROOM) {
        return -1;
    }
    uint8_t *p = tx + HDR_ROOM;
    pid++;
    *p++ = (uint8_t)(pid >> 8);
    *p++ = (uint8_t)pid;
    p += put_str(p, topic);
    *p++ = 0;                                      /* requested QoS 0 */
    return send_packet(0x82, (uint32_t)(p - (tx + HDR_ROOM)));
}

int mqtt_publish(const char *topic, const char *payload, size_t len, int retain)
{
    size_t tl = strlen(topic);
    if (2 + tl + len > sizeof(tx) - HDR_ROOM) {
        return -1;
    }
    uint8_t *p = tx + HDR_ROOM;
    p += put_str(p, topic);
    memcpy(p, payload, len);
    p += len;
    return send_packet((uint8_t)(0x30 | (retain ? 1 : 0)), (uint32_t)(p - (tx + HDR_ROOM)));
}

int mqtt_keepalive(void)
{
    uint32_t now = now_ms();
    if (keepalive == 0 || sock < 0) {
        return 0;
    }
    if ((uint32_t)(now - last_rx) > (uint32_t)keepalive * 1500u) {
        return -1;                                 /* broker silent too long */
    }
    if ((uint32_t)(now - last_tx) >= (uint32_t)keepalive * 500u) {
        uint8_t ping[2] = { 0xC0, 0x00 };
        if (lwip_send(sock, ping, 2, 0) != 2) {
            return -1;
        }
        last_tx = now;
    }
    return 0;
}

int mqtt_poll(uint32_t wait_ms, mqtt_msg_cb cb)
{
    if (sock < 0) {
        return -1;
    }
    set_timeout(wait_ms > 0 ? wait_ms : 1);
    uint8_t b0;
    int n = lwip_recv(sock, &b0, 1, 0);
    if (n == 0) {
        return -1;                                 /* broker closed the connection */
    }
    if (n < 0) {
        return is_timeout() ? 0 : -1;
    }
    set_timeout(1000);                             /* the rest of the packet follows quickly */
    last_rx = now_ms();

    uint32_t rl = 0, mul = 1;
    for (int i = 0; i < 4; i++) {
        uint8_t d;
        if (read_full(&d, 1) != 0) {
            return -1;
        }
        rl += (uint32_t)(d & 0x7F) * mul;
        mul *= 128u;
        if (!(d & 0x80)) {
            break;
        }
        if (i == 3) {
            return -1;                             /* malformed length */
        }
    }

    int keep = ((b0 >> 4) == 3) && rl < sizeof(rx);   /* PUBLISH that fits the buffer */
    uint32_t left = rl;
    uint32_t got = 0;
    while (left > 0) {                             /* read it all; discard what we do not need */
        uint8_t tmp[64];
        uint32_t chunk = left < sizeof(tmp) ? left : (uint32_t)sizeof(tmp);
        if (keep) {
            if (read_full(rx + got, chunk) != 0) {
                return -1;
            }
        } else if (read_full(tmp, chunk) != 0) {
            return -1;
        }
        got += chunk;
        left -= chunk;
    }
    if (!keep) {
        return 0;                                  /* CONNACK/SUBACK/PINGRESP, or a message too big */
    }

    if (rl < 2) {
        return 0;
    }
    uint32_t tl = ((uint32_t)rx[0] << 8) | rx[1];
    uint32_t pos = 2 + tl;
    int qos = (b0 >> 1) & 3;
    if (qos > 0) {
        pos += 2;                                  /* packet id (we only subscribe with QoS 0) */
    }
    if (pos > rl || tl >= 96) {
        return 0;
    }
    char topic[96];
    memcpy(topic, rx + 2, tl);
    topic[tl] = '\0';
    rx[rl] = '\0';                                 /* rx is one byte larger than any kept packet */
    if (cb != NULL) {
        cb(topic, (const char *)(rx + pos), (size_t)(rl - pos));
    }
    return 0;
}
