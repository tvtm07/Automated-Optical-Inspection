/* Model 2 RGB crop preprocessing and GOOD/NG postprocessing.
 * Matches the 2026-11-01 per-crop-normalized MobileNetV2 training contract. */
#include "aoi_model2.h"

#include <math.h>

#define IN_SCALE   AOI_M2_INPUT_SCALE
#define IN_ZP      AOI_M2_INPUT_ZERO_POINT
#define OUT_SCALE  AOI_M2_OUTPUT_SCALE
#define OUT_ZP     AOI_M2_OUTPUT_ZERO_POINT

static int8_t clamp_i8(int v)
{
    if (v < -128) return -128;
    if (v > 127) return 127;
    return (int8_t)v;
}

/* Resample the (rx,ry,rw,rh) rect of `rgb` (which lives in slow PSRAM) into a
 * small internal-SRAM HWC uint8 buffer ONCE. The old code re-read PSRAM
 * strided 3x per pixel (mean, std, write) = ~150k slow reads per pad; this
 * makes it ~49k mostly-sequential reads. */
static uint8_t s_crop[AOI_M2_W * AOI_M2_H * AOI_M2_C];   /* 49 KiB, .bss */

void aoi_m2_preprocess(const uint8_t *rgb, int W,
                       int rx, int ry, int rw, int rh, int8_t *nn_in)
{
    const int NPIX = AOI_M2_W * AOI_M2_H;

    /* An empty rect (a box clamped entirely off the frame) would index column
     * or row -1 below. Feed the network the zero-point instead - a flat crop,
     * which normalises to all-zero, rather than reading outside the frame. */
    if (rw < 1 || rh < 1) {
        for (int i = 0; i < AOI_M2_IN_BYTES; ++i) nn_in[i] = (int8_t)IN_ZP;
        return;
    }

    /* Bilinear, the sampling cv2.resize(INTER_LINEAR) did when the training
     * crops were made (scripts/infer.py::_prep_crop and the Colab notebook).
     * This used to be nearest-neighbour, which throws away most of a ~69x179
     * crop; measured on one board capture (FOV 2) the same pad's P(NG) moved
     * 0.43 -> 0.89, 0.47 -> 0.68, 0.18 -> 0.38 between the two samplings -
     * enough to flip the verdict, and the bilinear column is the one that
     * agreed with the operator on the pads he disputed. */
    for (int y = 0; y < AOI_M2_H; ++y) {
        float fy = ((y + 0.5f) * (float)rh / AOI_M2_H) - 0.5f;
        if (fy < 0.0f) fy = 0.0f;
        int   y0 = (int)fy;
        if (y0 > rh - 1) y0 = rh - 1;
        int   y1 = (y0 + 1 < rh) ? y0 + 1 : y0;
        float wy = fy - (float)y0;
        const uint8_t *row0 = rgb + (uint32_t)(ry + y0) * W * 3;
        const uint8_t *row1 = rgb + (uint32_t)(ry + y1) * W * 3;
        uint8_t *drow = s_crop + (uint32_t)y * AOI_M2_W * 3;

        for (int x = 0; x < AOI_M2_W; ++x) {
            float fx = ((x + 0.5f) * (float)rw / AOI_M2_W) - 0.5f;
            if (fx < 0.0f) fx = 0.0f;
            int   x0 = (int)fx;
            if (x0 > rw - 1) x0 = rw - 1;
            int   x1 = (x0 + 1 < rw) ? x0 + 1 : x0;
            float wx = fx - (float)x0;
            const uint8_t *p00 = row0 + (uint32_t)(rx + x0) * 3;
            const uint8_t *p01 = row0 + (uint32_t)(rx + x1) * 3;
            const uint8_t *p10 = row1 + (uint32_t)(rx + x0) * 3;
            const uint8_t *p11 = row1 + (uint32_t)(rx + x1) * 3;
            uint8_t *dp = drow + x * 3;

            for (int c = 0; c < 3; ++c) {
                float top = (float)p00[c] + wx * ((float)p01[c] - (float)p00[c]);
                float bot = (float)p10[c] + wx * ((float)p11[c] - (float)p10[c]);
                dp[c] = (uint8_t)(top + wy * (bot - top) + 0.5f);
            }
        }
    }

  const float inv_scale = 1.0f / IN_SCALE;
  float mean[AOI_M2_C], inv_std[AOI_M2_C];

  for (int c = 0; c < AOI_M2_C; ++c) {
    /* Exact byte sums avoid mean/std drift from 16,384 float additions.
     * Max sumsq = 16384 * 255^2 < UINT32_MAX. Only the final variance
     * calculation uses double; it runs three times per pad, not per pixel.
     * Byte-domain std floor 0.255 equals the training floor 0.001 after /255.
     */
    uint32_t sum = 0U, sumsq = 0U;
    for (int i = 0; i < NPIX; ++i) {
      uint32_t v = s_crop[i * AOI_M2_C + c];
      sum += v;
      sumsq += v * v;
    }
    mean[c] = (float)sum / (float)NPIX;
    double variance = ((double)sumsq - (double)sum * (double)sum / NPIX) / NPIX;
    float sd = sqrtf((float)(variance > 0.0 ? variance : 0.0));
    inv_std[c] = 1.0f / (sd < 0.255f ? 0.255f : sd);
  }

    /* CHW int8: all of channel 0, then 1, then 2 (STAI_FLAG_CHANNEL_FIRST) */
    int8_t *p = nn_in;
    for (int c = 0; c < AOI_M2_C; ++c) {
        float m = mean[c], is = inv_std[c];
        for (int i = 0; i < NPIX; ++i) {
            float n = ((float)s_crop[i * 3 + c] - m) * is * inv_scale;
            *p++ = clamp_i8((int)(n + (n >= 0.0f ? 0.5f : -0.5f)) + IN_ZP);
        }
    }
}

float aoi_m2_p_ng(const int8_t nn_out[2])
{
    float l0 = ((int)nn_out[0] - OUT_ZP) * OUT_SCALE;
    float l1 = ((int)nn_out[1] - OUT_ZP) * OUT_SCALE;
    float m = l0 > l1 ? l0 : l1;
    float e0 = expf(l0 - m), e1 = expf(l1 - m);
    return e1 / (e0 + e1);
}

#define AOI_M2_MARGIN_FRAC 0.15f

void aoi_m2_frame_rect(float bx1, float by1, float bx2, float by2,
                       int roi_x0, int roi_y0, int frame_w, int frame_h,
                       int *x, int *y, int *w, int *h)
{
    float bw = bx2 - bx1, bh = by2 - by1;
    int x1 = roi_x0 + (int)(bx1 - AOI_M2_MARGIN_FRAC * bw);
    int y1 = roi_y0 + (int)(by1 - AOI_M2_MARGIN_FRAC * bh);
    int x2 = roi_x0 + (int)(bx2 + AOI_M2_MARGIN_FRAC * bw);
    int y2 = roi_y0 + (int)(by2 + AOI_M2_MARGIN_FRAC * bh);
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 > frame_w) x2 = frame_w;
    if (y2 > frame_h) y2 = frame_h;
    *x = x1; *y = y1; *w = x2 - x1; *h = y2 - y1;
}
