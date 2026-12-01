#ifndef AUDIO_H
#define AUDIO_H

#include <stdint.h>

/* Microphone capture: ES8388 codec + I2S3 (master clocks) + I2S3ext (data in,
 * slave) + DMA. 16 kHz, 16-bit; the codec delivers stereo, the left channel
 * is used.
 *
 * audio_init() must be called from the task that owns I2C bus A (the sensor
 * task). It starts the I2S clocks, configures the codec, starts the DMA and
 * creates a small task that measures the sound level and logs it once a
 * second. Returns 0 or a negative error. */
int audio_init(void);

typedef struct {
    uint16_t rms;          /* RMS of the last 32 ms block, 0..32767 */
    uint16_t peak;         /* peak of the last 32 ms block, 0..32767 */
    int16_t  db_x10;       /* RMS level in dB relative to full scale, times 10 (e.g. -523 = -52.3 dBFS) */
    uint32_t blocks;       /* number of 32 ms blocks processed since start */
    uint32_t overruns;     /* blocks lost because the analysis task was too slow */
    uint8_t  running;      /* 1 once audio is flowing */
} audio_level_t;

void audio_get_level(audio_level_t *out);

/* Ask for a 2 s recording (16 kHz, 16-bit mono). It is captured into CCM RAM and
 * then sent on the serial port as "AUD" lines; tools/record_wav.py saves a .wav. */
void audio_record_request(void);

/* Cry detection (cry.c: log-mel features + int8 CNN from ml/). Every second of audio is
 * classified; the state is 1 when 2 of the last 3 windows were "cry". At the moment it turns
 * on, the alert "BABY CRY" is raised. Windows are skipped while any alert is sounding (the
 * buzzer would be heard as a cry) and for 30 s after the alert is acknowledged. */
int audio_cry_state(void);

#endif
