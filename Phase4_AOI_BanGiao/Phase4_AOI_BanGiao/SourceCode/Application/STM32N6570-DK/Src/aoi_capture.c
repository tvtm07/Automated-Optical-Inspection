/**
  ******************************************************************************
  * @file    aoi_capture.c
  * @brief   See aoi_capture.h.
  ******************************************************************************
  */
#include <string.h>
#include <math.h>

#include "aoi_capture.h"
#include "stm32_lcd.h"

static int roi_center_y = USB_HIRES_H / 2;

int AOI_Capture_RoiCenterY(void)
{
  return roi_center_y;
}

int AOI_Capture_MapRect(float x1, float y1, float x2, float y2,
                       uint32_t vx, uint32_t vy, uint32_t vw, uint32_t vh,
                       uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h)
{
  if (!isfinite(x1) || !isfinite(y1) || !isfinite(x2) || !isfinite(y2)) return 0;
  if (x1 < 0) x1 = 0;
  if (y1 < 0) y1 = 0;
  if (x2 > AOI_STRIP_W) x2 = AOI_STRIP_W;
  if (y2 > AOI_STRIP_H) y2 = AOI_STRIP_H;
  if (x2 <= x1 || y2 <= y1 || vw == 0 || vh == 0) return 0;
  const int rx = AOI_ROI_CX - AOI_STRIP_W / 2;
  const int ry = AOI_ROI_CY - AOI_STRIP_H / 2;
  const float kx = (float)vw / USB_HIRES_W, ky = (float)vh / USB_HIRES_H;
  *x = vx + (uint32_t)((x1 + rx) * kx + 0.5f);
  *y = vy + (uint32_t)((y1 + ry) * ky + 0.5f);
  uint32_t xend = vx + (uint32_t)((x2 + rx) * kx + 0.5f);
  uint32_t yend = vy + (uint32_t)((y2 + ry) * ky + 0.5f);
  if (xend <= *x || yend <= *y) return 0;
  *w = xend - *x;
  *h = yend - *y;
  return 1;
}

int AOI_Capture_SelectRoi(const uint8_t *rgb)
{
  /* At 1/4 sampling a pad is a bright run 24..96 frame pixels wide.
   * Thin bond wires and isolated text cannot sustain many such runs over
   * a 96-pixel band. No allocation or changes to the received RGB frame. */
  uint16_t counts[USB_HIRES_H / 4];
  const int rows = USB_HIRES_H / 4, window = 24;
  const int x0 = AOI_ROI_CX - AOI_STRIP_W / 2;
  roi_center_y = USB_HIRES_H / 2;
  if (rgb == NULL) return 0;
  for (int y = 0; y < rows; ++y)
  {
    int run = 0, count = 0;
    for (int x = 0; x <= AOI_STRIP_W; x += 4)
    {
      unsigned luma = 0;
      if (x < AOI_STRIP_W)
      {
        const uint8_t *p = rgb + ((uint32_t)(y * 4) * USB_HIRES_W + x0 + x) * 3U;
        luma = (77U * p[0] + 150U * p[1] + 29U * p[2] + 128U) >> 8;
      }
      if (luma >= 128U) ++run;
      else
      {
        if (run >= 6 && run <= 24) ++count;
        run = 0;
      }
    }
    counts[y] = (uint16_t)count;
  }
  int sum = 0, best = 0, start = 0;
  for (int y = 0; y < rows; ++y)
  {
    sum += counts[y];
    if (y >= window) sum -= counts[y - window];
    if (y >= window - 1 && sum > best)
    {
      best = sum;
      start = y - window + 1;
    }
  }
  if (best < window * 8) return 0;
  int threshold = best * 3 / (window * 4);
  int top = start + window / 2, bottom = top;
  while (top > 0 && counts[top - 1] >= threshold) --top;
  while (bottom + 1 < rows && counts[bottom + 1] >= threshold) ++bottom;
  roi_center_y = (top + bottom + 1) * 2;
  if (roi_center_y < AOI_STRIP_H / 2) roi_center_y = AOI_STRIP_H / 2;
  if (roi_center_y > USB_HIRES_H - AOI_STRIP_H / 2)
    roi_center_y = USB_HIRES_H - AOI_STRIP_H / 2;
  return 1;
}

void AOI_Capture_DrawGuideBox(uint32_t disp_x0, uint32_t disp_y0,
                              uint32_t disp_w, uint32_t disp_h)
{
  /* The live preview shows the whole 1920x1080 FOV scaled into the
   * disp_w x disp_h window; the strip ROI is the centred 1732x256 of that
   * FOV, so the guide box is that same fraction of the window, centred. */
  uint32_t box_w = (uint32_t) AOI_STRIP_W * disp_w / USB_HIRES_W;
  uint32_t box_h = (uint32_t) AOI_STRIP_H * disp_h / USB_HIRES_H;
  uint32_t box_x = disp_x0 + (disp_w - box_w) / 2;
  uint32_t box_y = disp_y0 + (uint32_t)(AOI_ROI_CY - AOI_STRIP_H / 2) * disp_h / USB_HIRES_H;

  UTIL_LCD_DrawRect(box_x, box_y, box_w, box_h, UTIL_LCD_COLOR_YELLOW);
}

void AOI_Capture_CropStrip(const uint8_t *hires_rgb, uint8_t *strip_gray)
{
  const int x0 = AOI_ROI_CX - AOI_STRIP_W / 2;
  const int y0 = AOI_ROI_CY - AOI_STRIP_H / 2;

  for (int y = 0; y < AOI_STRIP_H; y++)
  {
    const uint8_t *src_row = hires_rgb + (uint32_t)(y0 + y) * USB_HIRES_W * 3 + (uint32_t)x0 * 3;
    uint8_t *dst_row = strip_gray + (uint32_t)y * AOI_STRIP_W;

    for (int x = 0; x < AOI_STRIP_W; x++)
    {
      uint8_t r = src_row[x * 3 + 0];
      uint8_t g = src_row[x * 3 + 1];
      uint8_t b = src_row[x * 3 + 2];
      /* ITU-R BT.601 luma, integer-rounded. */
      dst_row[x] = (uint8_t)((77u * r + 150u * g + 29u * b + 128u) >> 8);
    }
  }
}

void AOI_Capture_ExtractTile(const uint8_t *strip_gray, int tile_idx, uint8_t *tile_chw)
{
  const int x_off = aoi_tile_x[tile_idx];
  const uint32_t plane = (uint32_t)AOI_TILE_W * (uint32_t)AOI_STRIP_H;  /* 640*256 */

  /* Model 1's compiled input is CHANNEL_FIRST (CHW): plane 0 = R, plane 1 =
   * G, plane 2 = B, each AOI_TILE_W x AOI_STRIP_H, row-major. Grayscale ->
   * all three planes are the same luma. Writing HWC (interleaved) here is
   * what made every capture return 0 detections.
   * All three planes in one pass, a word at a time: the strip is read from
   * PSRAM once instead of once per plane, and no memcpy - newlib-nano's is a
   * byte loop. Tile rows start at x = 0 / 546 / 1092 of a 1732-wide strip,
   * so the source is only 2-byte aligned: gather it with byte loads. */
  uint8_t *p0 = tile_chw;
  uint8_t *p1 = tile_chw + plane;
  uint8_t *p2 = tile_chw + 2u * plane;

  for (int y = 0; y < AOI_STRIP_H; y++)
  {
    const uint8_t *src_row = strip_gray + (uint32_t)y * AOI_STRIP_W + (uint32_t)x_off;
    uint32_t *d0 = (uint32_t *)(void *)(p0 + (uint32_t)y * AOI_TILE_W);
    uint32_t *d1 = (uint32_t *)(void *)(p1 + (uint32_t)y * AOI_TILE_W);
    uint32_t *d2 = (uint32_t *)(void *)(p2 + (uint32_t)y * AOI_TILE_W);

    for (int x = 0; x < AOI_TILE_W; x += 4)
    {
      const uint8_t *s = src_row + x;
      uint32_t w = (uint32_t)s[0] | ((uint32_t)s[1] << 8) |
                   ((uint32_t)s[2] << 16) | ((uint32_t)s[3] << 24);
      *d0++ = w;
      *d1++ = w;
      *d2++ = w;
    }
  }
}
