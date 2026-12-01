#ifndef LWIPOPTS_H
#define LWIPOPTS_H

/* lwIP configuration for the baby monitor: IPv4 only, FreeRTOS, sockets API,
 * DHCP + DNS, TCP. Sized for the 128 KB main RAM of the STM32F407. */

#define NO_SYS                    0
#define SYS_LIGHTWEIGHT_PROT      1
#define LWIP_TCPIP_CORE_LOCKING   0
#define LWIP_COMPAT_MUTEX         0
#define LWIP_FREERTOS_THREAD_STACKSIZE_IS_STACKWORDS 0

#define LWIP_IPV4                 1
#define LWIP_IPV6                 0
#define LWIP_ARP                  1
#define LWIP_ETHERNET             1
#define LWIP_ICMP                 1
#define LWIP_RAW                  0
#define LWIP_UDP                  1
#define LWIP_TCP                  1
#define LWIP_DHCP                 1
#define LWIP_ACD                  0
#define LWIP_DHCP_DOES_ACD_CHECK  0
#define LWIP_AUTOIP               0
#define LWIP_DNS                  1
#define DNS_TABLE_SIZE            2
#define LWIP_IGMP                 0
#define LWIP_STATS                0

#define LWIP_NETCONN              1
#define LWIP_SOCKET               1
#define LWIP_COMPAT_SOCKETS       0      /* use lwip_socket(), lwip_connect() ... */
#define LWIP_POSIX_SOCKETS_IO_NAMES 0
#define LWIP_SO_RCVTIMEO          1
#define LWIP_SO_SNDTIMEO          1
#define LWIP_NETIF_API            1
#define LWIP_NETIF_HOSTNAME       1
#define LWIP_NETIF_STATUS_CALLBACK 0
#define LWIP_NETIF_LINK_CALLBACK  0

/* C library interaction (newlib provides struct timeval and errno) */
#define LWIP_TIMEVAL_PRIVATE      0
#define LWIP_PROVIDE_ERRNO        0
#define LWIP_ERRNO_STDINCLUDE     1

/* memory */
#define MEM_ALIGNMENT             4
#define MEM_SIZE                  (12 * 1024)
#define MEMP_NUM_PBUF             8
#define PBUF_POOL_SIZE            10
#define PBUF_POOL_BUFSIZE         512
#define MEMP_NUM_UDP_PCB          3
#define MEMP_NUM_TCP_PCB          3
#define MEMP_NUM_TCP_PCB_LISTEN   1
#define MEMP_NUM_TCP_SEG          12
#define MEMP_NUM_NETCONN          4
#define MEMP_NUM_NETBUF           4
#define MEMP_NUM_SYS_TIMEOUT      12

/* TCP */
#define TCP_MSS                   1200
#define TCP_WND                   (2 * TCP_MSS)
#define TCP_SND_BUF               (2 * TCP_MSS)
#define TCP_SND_QUEUELEN          ((4 * TCP_SND_BUF + (TCP_MSS - 1)) / TCP_MSS)

/* threads and mailboxes */
#define TCPIP_THREAD_NAME         "tcpip"
#define TCPIP_THREAD_STACKSIZE    4096   /* bytes */
#define TCPIP_THREAD_PRIO         3
#define TCPIP_MBOX_SIZE           16
#define DEFAULT_TCP_RECVMBOX_SIZE 6
#define DEFAULT_UDP_RECVMBOX_SIZE 4
#define DEFAULT_ACCEPTMBOX_SIZE   2
#define DEFAULT_RAW_RECVMBOX_SIZE 2

#endif
