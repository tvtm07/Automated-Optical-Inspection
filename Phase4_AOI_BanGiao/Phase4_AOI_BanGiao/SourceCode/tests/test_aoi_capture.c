#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "aoi_capture.h"

const int aoi_tile_x[3] = {0, 546, 1092};
static uint8_t frame[1920 * 1080 * 3];
static uint8_t strip[AOI_STRIP_W * AOI_STRIP_H];
static uint8_t tile[AOI_TILE_W * AOI_STRIP_H * 3];
static uint32_t guide_y;
void UTIL_LCD_DrawRect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t c)
{ (void)x; (void)w; (void)h; (void)c; guide_y = y; }

static void pads(int cy, int count)
{
  memset(frame, 16, sizeof frame);
  for (int i = 0; i < count; ++i)
    for (int y = cy - 64; y < cy + 64; ++y)
      for (int x = 210 + i * 66; x < 258 + i * 66; ++x)
        memset(frame + ((size_t)y * 1920 + x) * 3, 220, 3);
}

int main(void)
{
  const int centers[] = {64, 200, 420, 780, 1016};
  for (unsigned i = 0; i < sizeof centers / sizeof centers[0]; ++i)
  {
    pads(centers[i], 21);
    assert(AOI_Capture_SelectRoi(frame));
    int cy = AOI_Capture_RoiCenterY();
    int expected = centers[i];
    if (expected < 128) expected = 128;
    if (expected > 952) expected = 952;
    assert(cy >= expected - 8 && cy <= expected + 8);
    AOI_Capture_CropStrip(frame, strip);
    int px = 230 - (1920 - AOI_STRIP_W) / 2;
    assert(strip[(centers[i] - cy + 128) * AOI_STRIP_W + px] == 220);
    AOI_Capture_DrawGuideBox(0, 15, 800, 450);
    assert(guide_y == 15U + (uint32_t)(cy - 128) * 450U / 1080U);
  }
  pads(420, 3);
  assert(!AOI_Capture_SelectRoi(frame));
  assert(AOI_Capture_RoiCenterY() == 540);
  assert(!AOI_Capture_SelectRoi(NULL));
  memset(frame, 255, sizeof frame);
  assert(!AOI_Capture_SelectRoi(frame)); /* Plain brightness is not a pad row. */
  pads(420, 21);
  assert(AOI_Capture_SelectRoi(frame));
  uint32_t x, y, w, h;
  int origin_y = AOI_Capture_RoiCenterY() - 128;
  assert(AOI_Capture_MapRect(116, 356 - origin_y, 164, 484 - origin_y,
                             0, 15, 800, 450, &x, &y, &w, &h));
  assert(x == 88 && y == 163 && w == 20 && h == 54);
  assert(!AOI_Capture_MapRect(NAN, 0, 20, 20, 0, 15, 800, 450, &x, &y, &w, &h));
  assert(!AOI_Capture_MapRect(50, 0, 20, 20, 0, 15, 800, 450, &x, &y, &w, &h));
  memset(strip, 73, sizeof strip);
  AOI_Capture_ExtractTile(strip, 1, tile);
  for (unsigned i = 0; i < sizeof tile; ++i) assert(tile[i] == 73);
  puts("ROI localization, crop, guide and CHW regression tests passed");
  return 0;
}
