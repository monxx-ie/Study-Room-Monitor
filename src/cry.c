#include "cry.h"
#include <math.h>
#include <string.h>
#include "cry_model_data.h"
#include "cry_feat_tables.h"

#define N_FFT    512
#define WIN      400
#define HOP      160
#define N_MELS   20
#define N_BINS   257
#define N_FRAMES 101                      /* 1 + 16000 / 160 */
#define DB_SCALE 128.0f                   /* dB values are kept as int16 with 1/128 dB steps */

/* ---------- arena layout (bytes) ---------- */
#define OFF_AUDIO   0                     /* int16[16000]; later the int8 network input [20][101] */
#define OFF_CONV1   2048                  /* int8 [20][101][8]  = 16160 */
#define OFF_POOL    20480                 /* int8 [10][50][8]   = 4000  */
#define OFF_CONV2   24576                 /* int8 [10][50][16]  = 8000  */
#define OFF_MEL     32000                 /* int16 [20][101]    = 4040, free after quantizing */
#define OFF_FFT     36048                 /* float re[512], im[512] = 4096 -> ends at 40144 */

/* ---------- FFT: 512-point complex, radix-2 ---------- */
static void fft512(float *re, float *im)
{
    for (unsigned i = 1, j = 0; i < N_FFT; i++) {          /* bit reversal */
        unsigned bit = N_FFT >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (unsigned len = 2; len <= N_FFT; len <<= 1) {
        unsigned half = len >> 1, step = N_FFT / len;
        for (unsigned i = 0; i < N_FFT; i += len) {
            for (unsigned k = 0; k < half; k++) {
                float wr = CRY_COS[k * step], wi = CRY_SIN[k * step];
                unsigned a = i + k, b = a + half;
                float tr = re[b] * wr - im[b] * wi;
                float ti = re[b] * wi + im[b] * wr;
                re[b] = re[a] - tr; im[b] = im[a] - ti;
                re[a] += tr;        im[a] += ti;
            }
        }
    }
}

static inline int clamp_i(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* ---------- features ---------- */
int cry_extract(void *arena)
{
    uint8_t *base = (uint8_t *)arena;
    int16_t *audio = (int16_t *)(base + OFF_AUDIO);
    int16_t *mel = (int16_t *)(base + OFF_MEL);
    float *re = (float *)(base + OFF_FFT);
    float *im = re + N_FFT;
    int16_t maxq = -32768;

    for (int f = 0; f < N_FRAMES; f++) {
        memset(re, 0, sizeof(float) * N_FFT);
        memset(im, 0, sizeof(float) * N_FFT);
        int start = f * HOP - WIN / 2;                      /* first sample of the 400-sample window */
        for (int k = 0; k < WIN; k++) {
            int a = start + k;
            if (a < 0 || a >= CRY_WINDOW_SAMPLES) {
#if CRY_PAD_REFLECT
                a = a < 0 ? -a : 2 * (CRY_WINDOW_SAMPLES - 1) - a;
#else
                continue;                                    /* zero padding */
#endif
            }
            re[(N_FFT - WIN) / 2 + k] = (float)audio[a] * (1.0f / 32768.0f) * CRY_HANN[k];
        }
        fft512(re, im);
        for (int k = 0; k < N_BINS; k++) {
            re[k] = re[k] * re[k] + im[k] * im[k];           /* power; re[k] is not needed again */
        }
        for (int m = 0; m < N_MELS; m++) {
            const float *w = CRY_MEL_W + m * N_BINS;
            float s = 0.0f;
            for (int k = 0; k < N_BINS; k++) {
                s += w[k] * re[k];
            }
            if (s < 1e-10f) {
                s = 1e-10f;
            }
            float db = 10.0f * log10f(s);
            int q = (int)lrintf(db * DB_SCALE);
            mel[m * N_FRAMES + f] = (int16_t)clamp_i(q, -32000, 32000);
            if (q > maxq) {
                maxq = (int16_t)clamp_i(q, -32000, 32000);
            }
        }
    }
    /* power_to_db(ref=max): subtract the largest value, floor at -80 dB, normalize, quantize */
    int8_t *in = (int8_t *)(base + OFF_AUDIO);
    const float inv = 1.0f / (CRY_FEAT_STD * CRY_IN_SCALE);
    for (int i = 0; i < N_MELS * N_FRAMES; i++) {
        float rel = (float)(mel[i] - maxq) * (1.0f / DB_SCALE);
        if (rel < -80.0f) {
            rel = -80.0f;
        }
        int q = (int)lrintf((rel - CRY_FEAT_MEAN) * inv) + CRY_IN_ZP;
        in[i] = (int8_t)clamp_i(q, -128, 127);
    }
    return 0;
}

/* ---------- int8 network (TFLite integer arithmetic) ---------- */
static int32_t srdhm(int32_t a, int32_t b)
{
    if (a == INT32_MIN && b == INT32_MIN) {
        return INT32_MAX;
    }
    int64_t ab = (int64_t)a * b;
    int64_t nudge = ab >= 0 ? (1 << 30) : (1 - (1 << 30));
    return (int32_t)((ab + nudge) / ((int64_t)1 << 31));
}

static int32_t rdpot(int32_t x, int e)
{
    if (e == 0) {
        return x;
    }
    int32_t mask = (int32_t)((1U << e) - 1U);
    int32_t rem = x & mask;
    int32_t thr = (mask >> 1) + (x < 0 ? 1 : 0);
    return (x >> e) + (rem > thr ? 1 : 0);
}

static inline int32_t mqm(int32_t x, int32_t mult, int shift)
{
    int left = shift > 0 ? shift : 0;
    int right = shift > 0 ? 0 : -shift;
    return rdpot(srdhm(x * (1 << left), mult), right);
}

/* 3x3 convolution, stride 1, SAME padding, per-channel quantization, fused ReLU */
static void conv3x3(const int8_t *in, int H, int W, int Cin, int8_t *out, int Cout,
                    const int8_t *w, const int32_t *bias, const int32_t *mult, const int8_t *shift,
                    int in_zp, int out_zp)
{
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            for (int o = 0; o < Cout; o++) {
                int32_t acc = bias[o];
                const int8_t *wo = w + o * 9 * Cin;
                for (int ky = 0; ky < 3; ky++) {
                    int iy = y + ky - 1;
                    if (iy < 0 || iy >= H) {
                        continue;
                    }
                    for (int kx = 0; kx < 3; kx++) {
                        int ix = x + kx - 1;
                        if (ix < 0 || ix >= W) {
                            continue;
                        }
                        const int8_t *ip = in + (iy * W + ix) * Cin;
                        const int8_t *wp = wo + (ky * 3 + kx) * Cin;
                        for (int c = 0; c < Cin; c++) {
                            acc += (int32_t)wp[c] * ((int32_t)ip[c] - in_zp);
                        }
                    }
                }
                acc = mqm(acc, mult[o], shift[o]) + out_zp;
                out[(y * W + x) * Cout + o] = (int8_t)clamp_i(acc, -128, 127);   /* ReLU: floor is the zero point */
            }
        }
    }
}

static void maxpool2(const int8_t *in, int H, int W, int C, int8_t *out)
{
    for (int y = 0; y < H / 2; y++) {
        for (int x = 0; x < W / 2; x++) {
            for (int c = 0; c < C; c++) {
                int8_t m = in[((2 * y) * W + 2 * x) * C + c];
                int8_t v;
                v = in[((2 * y) * W + 2 * x + 1) * C + c]; if (v > m) m = v;
                v = in[((2 * y + 1) * W + 2 * x) * C + c]; if (v > m) m = v;
                v = in[((2 * y + 1) * W + 2 * x + 1) * C + c]; if (v > m) m = v;
                out[(y * (W / 2) + x) * C + c] = m;
            }
        }
    }
}

static void fully(const int8_t *in, int nin, int8_t *out, int nout, const int8_t *w, const int32_t *bias,
                  const int32_t *mult, const int8_t *shift, int in_zp, int out_zp)
{
    for (int o = 0; o < nout; o++) {
        int32_t acc = bias[o];
        for (int i = 0; i < nin; i++) {
            acc += (int32_t)w[o * nin + i] * ((int32_t)in[i] - in_zp);
        }
        acc = mqm(acc, mult[o], shift[o]) + out_zp;
        out[o] = (int8_t)clamp_i(acc, -128, 127);
    }
}

int cry_infer(void *arena, cry_result_t *res)
{
    uint8_t *base = (uint8_t *)arena;
    int8_t *in = (int8_t *)(base + OFF_AUDIO);
    int8_t *c1 = (int8_t *)(base + OFF_CONV1);
    int8_t *pl = (int8_t *)(base + OFF_POOL);
    int8_t *c2 = (int8_t *)(base + OFF_CONV2);

    conv3x3(in, 20, 101, 1, c1, 8, CONV1_W, CONV1_B, CONV1_MULT, CONV1_SHIFT, CONV1_IN_ZP, CONV1_OUT_ZP);
    maxpool2(c1, 20, 101, 8, pl);                              /* -> 10 x 50 x 8 */
    conv3x3(pl, 10, 50, 8, c2, 16, CONV2_W, CONV2_B, CONV2_MULT, CONV2_SHIFT, CONV2_IN_ZP, CONV2_OUT_ZP);

    int8_t gap[16], h[8], y[1];
    for (int c = 0; c < 16; c++) {                              /* global average over 10 x 50 */
        int32_t sum = 0;
        for (int i = 0; i < 500; i++) {
            sum += (int32_t)c2[i * 16 + c] - CRY_MEAN_IN_ZP;
        }
        int v = (int)floorf((float)sum * (CRY_MEAN_RATIO / 500.0f) + 0.5f) + CRY_MEAN_OUT_ZP;
        gap[c] = (int8_t)clamp_i(v, -128, 127);
    }
    fully(gap, 16, h, 8, FC1_W, FC1_B, FC1_MULT, FC1_SHIFT, FC1_IN_ZP, FC1_OUT_ZP);
    fully(h, 8, y, 1, FC2_W, FC2_B, FC2_MULT, FC2_SHIFT, FC2_IN_ZP, FC2_OUT_ZP);

    res->q_logit = y[0];
    res->logit = (float)(y[0] - CRY_LOGIT_ZP) * CRY_LOGIT_SCALE;
    res->prob = 1.0f / (1.0f + expf(-res->logit));
    return 0;
}

int cry_classify(void *arena, cry_result_t *out)
{
    int rc = cry_extract(arena);
    return rc != 0 ? rc : cry_infer(arena, out);
}

float cry_logit_threshold(float p)
{
    return logf(p / (1.0f - p));
}
