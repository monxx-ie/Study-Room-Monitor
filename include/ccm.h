#ifndef CCM_H
#define CCM_H

#include <stddef.h>
#include <stdint.h>

/* The 64 KB core-coupled RAM (0x10000000) is split in two. The CPU can reach it, the
 * DMA cannot, so nothing that is sent through DMA may live in it.
 *   A, 40 KB: working memory of the cry detector. Used only by the audio task, no lock.
 *   B, 24 KB: memory of the TLS connection of the upload. Shared with the audio
 *             recording, which needs all 64 KB, through ccm_b_take()/ccm_b_give(). */
#define CCM_BASE   ((void *)0x10000000UL)
#define CCM_SIZE   (64U * 1024U)
#define CCM_A_SIZE (40U * 1024U)
#define CCM_B_SIZE (24U * 1024U)

void *ccm_a(void);                         /* start of region A */
void *ccm_b_take(uint32_t wait_ms);        /* region B (CCM_BASE + CCM_A_SIZE), NULL if busy */
void ccm_b_give(void);

#endif
