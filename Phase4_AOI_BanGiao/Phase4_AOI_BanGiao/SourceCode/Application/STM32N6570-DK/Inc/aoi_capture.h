/**
  ******************************************************************************
  * @file    aoi_capture.h
  * @brief   Stage-1 AOI capture helpers: pad-band ROI crop (grayscale,
  *          replicated to 3ch to match Model 1's training input) and the
  *          live-view alignment guide box. The Model 1 x3 inference calls
  *          and aoi_geometry.c integration stay in main.c (they need the
  *          STAI/postprocess types that are only resolved there via
  *          app_config.h's POSTPROCESS_TYPE selection).
  *
  *          UART still images may place pads away from the camera's centered
  *          setpoint. SelectRoi finds a repeated bright pad band vertically;
  *          crop, classifier and LCD all use that same selected origin.
  ******************************************************************************
  */
#ifndef __AOI_CAPTURE_H__
#define __AOI_CAPTURE_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "aoi_geometry.h"
#include "usb_frame_rx.h"

/* Horizontal origin and strip size stay fixed. Vertical origin is selected
 * once per received image, constrained to keep the entire crop in bounds.
 * If no repeated bright band is found it returns to the centered setpoint;
 * detection/geometry must still validate the scene before classification. */
#define AOI_ROI_CX (USB_HIRES_W / 2)
#define AOI_ROI_CY (AOI_Capture_RoiCenterY())

/* Locate the repeated bright pad band in a received frame. Returns 1 when
 * a stable band is found; otherwise resets to the centered ROI and returns 0.
 * Call once per frame, before crop/display/classification. */
int AOI_Capture_SelectRoi(const uint8_t *hires_rgb);
int AOI_Capture_RoiCenterY(void);
/* Map a strip-local detection into a full-frame, aspect-preserved viewport.
 * Returns 0 for an empty/nonfinite box; output sizes use exclusive ends. */
int AOI_Capture_MapRect(float x1, float y1, float x2, float y2,
                       uint32_t vx, uint32_t vy, uint32_t vw, uint32_t vh,
                       uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h);

/* Draw the fixed alignment guide box on the LCD foreground layer (current
 * UTIL_LCD layer/font, set by the caller) at the position matching where
 * AOI_Capture_CropStrip() crops from, mapped into the live-preview's
 * on-screen area (live_x0,live_y0 = lcd_bg_area.X0/Y0). The box persists on
 * its own layer once drawn - call again only when re-entering live mode
 * (e.g. after RESUME); the caller is responsible for the cache-clean +
 * HAL_LTDC_ReloadLayer afterward, same as its other LCD draws. */
void AOI_Capture_DrawGuideBox(uint32_t disp_x0, uint32_t disp_y0,
                              uint32_t disp_w, uint32_t disp_h);

/* Crop the fixed AOI_STRIP_W x AOI_STRIP_H ROI (centered at AOI_ROI_CX/CY)
 * out of a hires USB_HIRES_W x USB_HIRES_H x 3 RGB888 frame and convert it
 * to grayscale (ITU-R BT.601 luma). Writes AOI_STRIP_W*AOI_STRIP_H bytes,
 * row-major, to `strip_gray`. */
void AOI_Capture_CropStrip(const uint8_t *hires_rgb, uint8_t *strip_gray);

/* Extract tile `tile_idx` (0..AOI_N_TILES-1, x offset = aoi_tile_x[tile_idx])
 * from a grayscale strip and replicate it to 3 channels (R=G=B=luma) -
 * matches how Model 1 was trained on grayscale-replicated-to-3ch tiles.
 * Writes AOI_TILE_W*AOI_STRIP_H*3 bytes to `tile_rgb` (same layout/size as
 * nn_in - safe to pass nn_in directly as the destination). */
void AOI_Capture_ExtractTile(const uint8_t *strip_gray, int tile_idx, uint8_t *tile_rgb);

#ifdef __cplusplus
}
#endif
#endif /* __AOI_CAPTURE_H__ */
