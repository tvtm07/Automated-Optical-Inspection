/* aoi_model2.h - Model 2 (GOOD/NG classifier) pre/post-processing for the STM32N6.
 *
 * network_cls (ST Edge AI) takes an int8 [1,3,128,128] CHW tensor and returns two
 * int8 logits. This file does everything around that call: resample the pad region
 * bilinearly (as cv2.resize did for the training crops) into a 49 KB internal-RAM
 * buffer, per-crop channel normalization (as in training), quantize to int8, then
 * dequantize + softmax the output into P(NG).
 *
 * The NPU run stays in your app (it owns the stai_network_cls context).
 *
 * Quantization, weights fingerprint and validation threshold are recorded
 * in Model/cls/aoi_model2_config.h (MobileNetV2 retrained 2026-11-01).
 */
#ifndef AOI_MODEL2_H
#define AOI_MODEL2_H

#include <stdint.h>
#include "aoi_model2_config.h"

#define AOI_M2_W        128
#define AOI_M2_H        128
#define AOI_M2_C        3
#define AOI_M2_IN_BYTES (AOI_M2_W * AOI_M2_H * AOI_M2_C)   /* 49152, int8 CHW */

/* Build the int8 network input from a rectangle (rx,ry,rw,rh) of an RGB image
 * (`rgb`, W px wide, row-major, 3 bytes/px). Writes AOI_M2_IN_BYTES into `nn_in`
 * (must be 32-byte aligned and NPU-visible). */
void aoi_m2_preprocess(const uint8_t *rgb, int W,
                       int rx, int ry, int rw, int rh, int8_t *nn_in);

/* P(NG) from the two int8 output logits [GOOD, NG]. */
float aoi_m2_p_ng(const int8_t nn_out[2]);

/* A slot's box (aoi_geometry strip pixels: bx1,by1,bx2,by2) + 15% margin -> a
 * clamped rect in the full frame. `roi_x0/roi_y0` = top-left of the strip ROI
 * inside the frame (e.g. AOI_ROI_CX - AOI_STRIP_W/2, AOI_ROI_CY - AOI_STRIP_H/2). */
void aoi_m2_frame_rect(float bx1, float by1, float bx2, float by2,
                       int roi_x0, int roi_y0, int frame_w, int frame_h,
                       int *x, int *y, int *w, int *h);

#endif /* AOI_MODEL2_H */
