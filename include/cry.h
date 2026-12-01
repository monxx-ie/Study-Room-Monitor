#ifndef CRY_H
#define CRY_H

#include <stdint.h>

/* Baby-cry classifier: log-mel features + tiny int8 CNN (from ml/output/baby_cry_int8.tflite).
 * Portable C, no RTOS calls, so it can also be tested on a PC (tools/cry/host_test.c).
 *
 * Input: 1 second of audio, 16 kHz, 16-bit mono (16000 samples), placed at the START of a
 * scratch area of CRY_ARENA_BYTES (4-byte aligned). The audio is overwritten. */

#define CRY_WINDOW_SAMPLES 16000
#define CRY_ARENA_BYTES    (40 * 1024)

/* Set to 1 if the training used a librosa version that pads with reflection (before 0.10). */
#ifndef CRY_PAD_REFLECT
#define CRY_PAD_REFLECT 0
#endif

typedef struct {
    int8_t q_logit;     /* raw int8 output of the last layer */
    float  logit;       /* before the sigmoid */
    float  prob;        /* probability of "cry", 0..1 */
} cry_result_t;

/* Steps (cry_classify runs both): 1) features -> int8 input at the start of the arena,
 * 2) network. Returns 0 on success. */
int cry_extract(void *arena);
int cry_infer(void *arena, cry_result_t *out);
int cry_classify(void *arena, cry_result_t *out);

/* logit threshold for a probability threshold p (0.5 -> 0) */
float cry_logit_threshold(float p);

#endif
